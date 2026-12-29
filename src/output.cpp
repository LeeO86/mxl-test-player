#include "output.hpp"

#include "anc.hpp"
#include "audio.hpp"
#include "decode.hpp"
#include "overlay.hpp"
#include "pattern.hpp"
#include "motion.hpp"
#include "playlist.hpp"
#include "v210.hpp"

#include <mxl/time.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unistd.h>

namespace mtp {
namespace {

namespace fs = std::filesystem;

// A grain opened to be rendered in place. `direct` when its payload has the expected size;
// otherwise the frame is rendered into a buffer and copied in at commit, as before.
struct GrainTarget {
    MxlFlow* flow = nullptr;
    std::uint8_t* payload = nullptr;
    std::size_t size = 0;
    bool direct = false;

    void open(MxlFlow& f, std::uint64_t index, std::size_t expected) {
        payload = f.open_grain(index, size);
        if (!payload) return;
        flow = &f;
        direct = size == expected;
    }
    bool opened() const { return flow != nullptr; }
    // `a` then `b` are copied in unless they were rendered in place.
    bool commit(const std::uint8_t* a, std::size_t a_bytes, const std::uint8_t* b = nullptr, std::size_t b_bytes = 0) {
        if (!direct) {
            const std::size_t na = std::min(a_bytes, size);
            std::memcpy(payload, a, na);
            const std::size_t nb = b ? std::min(b_bytes, size - na) : 0;
            if (nb > 0) std::memcpy(payload + na, b, nb);
            if (na + nb < size) std::memset(payload + na + nb, 0, size - na - nb);
        }
        return flow->commit_grain();
    }
};

// What one plane of a grain slot holds under the overlay: the still source (by token; null when
// unknown or rendered) and the areas the overlay drew on it last.
struct PlaneState {
    std::shared_ptr<const void> token;
    std::vector<DrawnRect> rects;
};

// A grain slot of the ring, found by its payload address (stable while the flow is open).
struct SlotState {
    PlaneState fill;   // the v210 fill, or the key for key grains
    PlaneState alpha;  // the v210a alpha plane; the overlay draws on it where it draws on the fill
};

// Puts a still source under the overlay. A grain slot that holds it already gets back only the
// areas the last overlay drew on; anything else is copied whole. A frame rendered in place
// (src.data null) leaves the slot's content unknown.
void place_still(std::uint8_t* dst, std::size_t bytes, int width, int height, const StillFrame& src, PlaneState* state) {
    if (!src.data) {
        if (state) state->token.reset();
        return;
    }
    if (state && state->token && state->token == src.token) {
        for (const auto& r : state->rects) restore_v210_rect(dst, src.data, width, height, r.x, r.y, r.w, r.h);
        return;
    }
    std::memcpy(dst, src.data, bytes);
    if (state) state->token = src.token;
}

// The same for the v210a alpha plane (always a still source).
void place_alpha(std::uint8_t* dst, std::size_t bytes, int width, int height, const StillFrame& src, PlaneState* state) {
    if (state && state->token && state->token == src.token) {
        for (const auto& r : state->rects) restore_a10_rect(dst, src.data, width, height, r.x, r.y, r.w, r.h);
        return;
    }
    std::memcpy(dst, src.data, bytes);
    if (state) state->token = src.token;
}

std::string hostname() {
    const char* announced = std::getenv("NMOS_HOST_ADDRESS");
    if (announced && *announced) return announced;
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) != 0) return "player";
    return buf;
}

std::string clock_string(bool local) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    if (local) localtime_r(&now, &tm);
    else gmtime_r(&now, &tm);
    char b[32];
    std::strftime(b, sizeof(b), "%H:%M:%S", &tm);
    return b;
}

std::int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int parse_tc_frames(const std::string& tc, int fps) {
    // HH:MM:SS:FF or HH:MM:SS;FF
    if (tc.size() < 11) return 0;
    auto grab = [&](int i) { return (tc[i] - '0') * 10 + (tc[i + 1] - '0'); };
    Timecode t;
    t.hh = grab(0);
    t.mm = grab(3);
    t.ss = grab(6);
    t.ff = grab(9);
    t.fps = fps;
    t.drop = tc.size() > 8 && tc[8] == ';';
    return static_cast<int>(timecode_to_frames(t));
}

}  // namespace

SourceDesc source_from_json(const nlohmann::json& j) {
    SourceDesc s;
    s.type = j.value("type", "pattern");
    s.pattern = j.value("pattern", "smpte_rp219");
    s.pluge = j.value("pluge", false);
    s.audio = j.value("audio", "sine");
    s.frequency = j.value("frequency", 1000.0);
    s.level_dbfs = j.value("level_dbfs", -18.0);
    s.sync_beep = j.value("sync_beep", s.pattern == "av_sync");
    s.item_id = j.value("item_id", j.value("item", ""));
    s.playlist_id = j.value("playlist_id", j.value("playlist", ""));
    if (j.contains("entries")) {
        for (const auto& e : j.at("entries")) {
            PlaylistEntry pe;
            pe.item_id = e.value("item_id", "");
            pe.loops = e.value("loops", 1);
            pe.frames = e.value("frames", 1);
            s.entries.push_back(pe);
        }
    }
    return s;
}

nlohmann::json source_to_json(const SourceDesc& s) {
    // The entries too: the state file restores a playlist from them (it came back empty and black).
    nlohmann::json entries = nlohmann::json::array();
    for (const auto& e : s.entries) entries.push_back(nlohmann::json{{"item_id", e.item_id}, {"loops", e.loops}, {"frames", e.frames}});
    return nlohmann::json{{"type", s.type},
                          {"pattern", s.pattern},
                          {"pluge", s.pluge},
                          {"audio", s.audio},
                          {"frequency", s.frequency},
                          {"level_dbfs", s.level_dbfs},
                          {"sync_beep", s.sync_beep},
                          {"item_id", s.item_id},
                          {"playlist_id", s.playlist_id},
                          {"entries", entries}};
}

Output::Output(int index, OutputConfig cfg, VideoFormat platform, MxlSession& mxl, Library& library, Uuid node, std::string font_dir,
               double ram_max_s, int preroll_frames)
    : index_(index),
      mxl_(mxl),
      library_(library),
      node_(std::move(node)),
      font_dir_(std::move(font_dir)),
      platform_(std::move(platform)),
      ram_max_s_(ram_max_s),
      preroll_frames_(preroll_frames),
      cfg_(std::move(cfg)) {
    fmt_ = cfg_.format.empty() ? platform_ : *parse_format(cfg_.format);
    ids_ = derive_output_ids(node_, index_, fmt_, cfg_.audio_channels, cfg_.key_mode == KeyMode::V210a);
    loop_ = cfg_.loop;
    source_.pattern = "smpte_rp219";
    source_.audio = "sine";
}

Output::~Output() { join(); }

void Output::start() {
    stop_ = false;
    loader_ = std::thread([this] { loader_main(); });
    streamer_ = std::thread([this] { stream_main(); });
    thread_ = std::thread([this] { writer_main(); });
}

void Output::join() {
    stop_ = true;
    stream_cv_.notify_all();
    if (loader_.joinable()) loader_.join();
    if (streamer_.joinable()) streamer_.join();
    if (thread_.joinable()) thread_.join();
}

OutputIds Output::ids() const {
    std::lock_guard lock(mu_);
    return ids_;
}

Output::FlowDefs Output::flow_defs(const OutputIds& ids, const OutputConfig& cfg, const VideoFormat& fmt) {
    const std::string group = cfg.label;
    FlowDefs d;
    d.video = video_flow_json(ids.video_flow, cfg.label, group, "Video", fmt, cfg.key_mode == KeyMode::V210a, ids.video_source, ids.device);
    d.audio = audio_flow_json(ids.audio_flow, cfg.label + " audio", group, cfg.audio_channels, ids.audio_source, ids.device);
    if (cfg.anc) d.data = data_flow_json(ids.data_flow, cfg.label + " data", group, fmt, ids.data_source, ids.device);
    if (cfg.key_mode == KeyMode::FillKey) d.key = video_flow_json(ids.key_flow, cfg.label + " key", group, "Key", fmt, false, ids.key_source, ids.device);
    return d;
}

std::vector<std::string> Output::flow_definitions() const {
    std::lock_guard lock(mu_);
    const auto d = flow_defs(ids_, cfg_, fmt_);
    std::vector<std::string> out;
    for (const auto* s : {&d.video, &d.audio, &d.data, &d.key})
        if (!s->empty()) out.push_back(*s);
    return out;
}

VideoFormat Output::format() const {
    std::lock_guard lock(mu_);
    return fmt_;
}

AudioProgram Output::program_for(const SourceDesc& src, int channels) const {
    const auto sig = parse_audio_signal(src.audio);
    AudioProgram p;
    if (sig == AudioSignal::IdentFreq) p = make_ident_freq_program(channels, src.level_dbfs);
    else if (sig == AudioSignal::IdentBeeps) p = make_ident_beep_program(channels, src.level_dbfs);
    else if (sig == AudioSignal::IdentEbu) p = make_ebu_ident_program(channels, src.level_dbfs);
    else p = make_uniform_program(channels, sig, src.frequency, src.level_dbfs);
    p.sync_beep = src.sync_beep || src.pattern == "av_sync" || sig == AudioSignal::SyncBeep;
    return p;
}

Output::Media Output::load_media(const SourceDesc& src, const VideoFormat& fmt) const {
    Media media;
    if (src.type == "pattern") {
        PatternRequest req;
        req.format = fmt;
        req.pattern = parse_video_pattern(src.pattern);
        req.pluge = src.pluge;
        if (pattern_moves(req.pattern)) return media;
        media.pattern = src.pattern;
        media.pattern_pluge = src.pluge;
        media.format = fmt.name;
        const bool sync = src.sync_beep || src.pattern == "av_sync";
        req.frame_index = 1;  // not a sync frame: av_sync flashes on frame 0 of each second
        for (int flash = 0; flash < (sync ? 2 : 1); ++flash) {
            req.flash = flash == 1;
            media.pattern_v210[flash].assign(v210_size(fmt.width, fmt.height), 0);
            render_pattern(req, media.pattern_v210[flash].data());
        }
        return media;
    }
    if (src.type != "video" && src.type != "still") return media;
    if (src.item_id.empty() || !library_.exists(src.item_id)) return media;
    LibraryItem item;
    try {
        item = library_.get(src.item_id);
    } catch (...) {
        return media;
    }
    media.name = item.name;
    media.item_id = item.id;
    media.format = fmt.name;
    const auto dir = fs::path(library_.item_dir(item.id));
    if (item.type == ItemType::Still) {
        const auto conv = item.conversions.value(fmt.name, nlohmann::json::object());
        if (conv.value("status", "") != "ready") {
            library_.ensure_format(item.id, fmt);
            return media;
        }
        std::ifstream in(dir / ("frame-" + fmt.name + ".v210"), std::ios::binary);
        media.still_fill.assign(std::istreambuf_iterator<char>(in), {});
        std::ifstream kin(dir / ("key-" + fmt.name + ".v210"), std::ios::binary);
        media.still_key.assign(std::istreambuf_iterator<char>(kin), {});
        std::ifstream ain(dir / ("alpha-" + fmt.name + ".a10"), std::ios::binary);
        media.still_a10.assign(std::istreambuf_iterator<char>(ain), {});
        media.still = true;
        media.premultiplied = item.alpha_mode == "premultiplied";
        media.ready = !media.still_fill.empty();
        media.frames = 1;
        return media;
    }
    if (item.type == ItemType::Sprite) return load_animation(item, dir, fmt);
    if (item.type != ItemType::Video) return media;
    const auto conv = item.conversions.value(fmt.name, nlohmann::json::object());
    if (conv.value("status", "") != "ready") {
        library_.ensure_format(item.id, fmt);
        return media;
    }
    media.frames = conv.value("frames", 1);
    media.channels = conv.value("audio_channels", 0);
    if (media.channels <= 0) {
        std::lock_guard lock(mu_);
        media.channels = cfg_.audio_channels;
    }
    if (item.original.contains("timecode")) media.tc_start = item.original.value("timecode", "00:00:00:00");
    const double seconds = fmt.frame_rate.to_double() > 0 ? static_cast<double>(media.frames) / fmt.frame_rate.to_double() : 0;
    const auto mezz = dir / conv.value("mezz", "mezz-" + fmt.name + ".mov");
    const std::uint64_t bytes = static_cast<std::uint64_t>(media.frames) * v210_size(fmt.width, fmt.height);
    // In RAM when short and when it fits the process-wide budget (else it streams).
    auto hold = seconds <= ram_max_s_ ? library_.reserve_ram(bytes) : nullptr;
    if (hold) {
        std::string err;
        media.ram_hold = std::move(hold);
        if (load_mezzanine(mezz.string(), media.clip, err)) {
            media.ram = true;
            media.ready = true;
            media.frames = media.clip.frames;
            media.channels = media.clip.channels;
            return media;
        }
        log_warn("ram load failed: " + err);
        media.ram_hold.reset();
    }
    media.ready = fs::exists(mezz);
    media.ram = false;
    // The frames that are really in the file: at 59.94 and 29.97 the conversion may write one less than
    // calculated, and every loop then had a repeated frame without sound at its end.
    if (MezzanineReader file; media.ready) {
        std::string err;
        if (file.open(mezz.string(), err) && file.frame_count() > 0) media.frames = file.frame_count();
    }
    media.mezz = mezz.string();
    return media;
}

// An animated GIF or APNG played as a source: the frames converted for this format are read into
// RAM once (bounded by PLAYER_RAM_BUDGET_MB). One frame is a still with alpha.
Output::Media Output::load_animation(const LibraryItem& item, const fs::path& dir, const VideoFormat& fmt) const {
    Media media;
    media.name = item.name;
    media.item_id = item.id;
    media.format = fmt.name;
    const auto conv = item.conversions.value(fmt.name, nlohmann::json::object());
    if (conv.value("status", "") == "failed") {
        media.error = conv.value("error", "conversion failed");
        return media;
    }
    if (conv.value("status", "") != "ready" || !conv.contains("clip")) {
        library_.ensure_format(item.id, fmt);  // also converts a sprite from before 1.3.0 once more
        return media;
    }
    if (!conv.value("clip", false)) {
        media.error = conv.value("clip_error", "not converted as a clip");
        return media;
    }
    KeyMode key_mode;
    int key_min, key_max;
    {
        std::lock_guard lock(mu_);
        key_mode = cfg_.key_mode;
        key_min = cfg_.key_min;
        key_max = cfg_.key_max;
    }
    std::vector<double> durations;
    try {
        std::ifstream in(dir / "sprite.json");
        nlohmann::json meta;
        in >> meta;
        for (const auto& fr : meta.value("frames", nlohmann::json::array())) durations.push_back(fr.value("duration", 0.1));
    } catch (...) {
        media.error = "sprite.json unreadable";
        return media;
    }
    const std::size_t n = durations.size();
    const std::size_t full = v210_size(fmt.width, fmt.height);
    const std::size_t a10 = alpha10_size(fmt.width, fmt.height);
    const auto fill_path = dir / ("anim-" + fmt.name + ".v210");
    const auto a10_path = dir / ("anim-" + fmt.name + ".a10");
    std::error_code ec;
    const auto stamp = std::to_string(fs::last_write_time(fill_path, ec).time_since_epoch().count());
    if (n == 0 || ec) {
        media.error = "clip files missing; re-convert the item";
        return media;
    }
    auto read_all = [](const fs::path& p, std::vector<std::uint8_t>& out) {
        std::ifstream in(p, std::ios::binary);
        return in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size())) &&
               in.gcount() == static_cast<std::streamsize>(out.size());
    };
    // Shared by every output playing this item at this format: the fill, the v210a alpha, and the
    // fill_key key per key range (made from the alpha frame by frame, here and not per grain).
    const std::string base = item.id + "|" + fmt.name + "|" + stamp;
    std::string err;
    media.anim_fill = library_.shared_blob(base + "|fill", n * full, [&](std::vector<std::uint8_t>& out) { return read_all(fill_path, out); }, err);
    if (media.anim_fill && key_mode == KeyMode::V210a) {
        media.anim_alpha = library_.shared_blob(base + "|a10", n * a10, [&](std::vector<std::uint8_t>& out) { return read_all(a10_path, out); }, err);
    } else if (media.anim_fill && key_mode == KeyMode::FillKey) {
        const std::string k = base + "|key|" + std::to_string(key_min) + "|" + std::to_string(key_max);
        media.anim_alpha = library_.shared_blob(k, n * full, [&](std::vector<std::uint8_t>& key) {
            std::ifstream in(a10_path, std::ios::binary);
            std::vector<std::uint8_t> plane(a10);
            std::vector<std::uint16_t> a(static_cast<std::size_t>(fmt.width)), ky(static_cast<std::size_t>(fmt.width));
            std::vector<std::uint16_t> kc(static_cast<std::size_t>(fmt.width / 2), kCMid);
            const std::uint32_t stride = v210_line_stride(fmt.width), astride = alpha10_line_stride(fmt.width);
            for (std::size_t f = 0; f < n; ++f) {
                if (!in.read(reinterpret_cast<char*>(plane.data()), static_cast<std::streamsize>(a10))) return false;
                for (int row = 0; row < fmt.height; ++row) {
                    unpack_alpha10_line(plane.data() + static_cast<std::size_t>(row) * astride, fmt.width, a.data());
                    for (int x = 0; x < fmt.width; ++x) ky[x] = static_cast<std::uint16_t>(alpha_to_key(a[x] / 1023.0, key_min, key_max));
                    pack_v210_line(ky.data(), kc.data(), kc.data(), fmt.width, key.data() + f * full + static_cast<std::size_t>(row) * stride);
                }
            }
            return true;
        }, err);
    }
    if (!media.anim_fill || (key_mode != KeyMode::Off && !media.anim_alpha)) {
        media.anim_fill.reset();
        media.anim_alpha.reset();
        media.error = err;
        return media;
    }
    media.premultiplied = item.alpha_mode == "premultiplied";
    media.ready = true;
    if (n == 1) {
        media.still = true;
        media.frames = 1;
        media.still_fill = media.anim_fill->data;
        if (key_mode == KeyMode::V210a) media.still_a10 = media.anim_alpha->data;
        else if (key_mode == KeyMode::FillKey) media.still_key = media.anim_alpha->data;
        media.anim_fill.reset();
        media.anim_alpha.reset();
        return media;
    }
    media.anim = true;
    media.frames = conv.value("clip_frames", animation_loop_frames(conv.value("seconds", 0.0), fmt.frame_rate));
    media.anim_durations = std::move(durations);
    return media;
}

void Output::load_sprite(int box, const std::string& id) {
    auto sprite = std::make_shared<Sprite>();
    sprite->id = id;
    try {
        const auto dir = fs::path(library_.item_dir(id));
        std::ifstream in(dir / "sprite.json");
        nlohmann::json meta;
        in >> meta;
        sprite->w = meta.value("w", 0);
        sprite->h = meta.value("h", 0);
        for (const auto& fr : meta.value("frames", nlohmann::json::array())) {
            std::ifstream f(dir / "sprite" / fr.value("file", ""), std::ios::binary);
            std::vector<std::uint8_t> px(std::istreambuf_iterator<char>(f), {});
            // A frame of another size (a file cut short) is skipped, not read past.
            if (px.size() != static_cast<std::size_t>(sprite->w) * sprite->h * 4) continue;
            sprite->frames.push_back(std::move(px));
            sprite->durations.push_back(fr.value("duration", 0.1));
        }
    } catch (...) {
        sprite->frames.clear();
    }
    sprites_[box].store(std::move(sprite));
}

void Output::loader_main() {
    int seen = -1;
    std::vector<std::shared_ptr<const Media>> graveyard;  // freed here once nobody else holds them
    while (!stop_) {
        std::erase_if(graveyard, [](const std::shared_ptr<const Media>& m) { return m.use_count() == 1; });
        SourceDesc src;
        VideoFormat fmt;
        int ticket = 0;
        std::string boxes[2];
        {
            std::lock_guard lock(mu_);
            for (std::size_t i = 0; i < std::min<std::size_t>(2, cfg_.burnin.boxes.size()); ++i)
                if (const auto& box = cfg_.burnin.boxes[i]; box.enabled && box.content != "builtin") boxes[i] = box.content;
            src = load_override_ ? load_src_ : source_;
            fmt = fmt_;
            ticket = media_gen_;
        }
        for (int i = 0; i < 2; ++i) {
            const auto have = sprites_[i].load();
            if (!boxes[i].empty() && (!have || have->id != boxes[i])) load_sprite(i, boxes[i]);
        }
        if (ticket == seen) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        Media loaded = load_media(src, fmt);
        {
            std::lock_guard lock(mu_);
            if (media_gen_ == ticket) {
                auto pub = std::make_shared<const Media>(std::move(loaded));
                ram_bytes_ = 0;
                if (pub->ram) ram_bytes_ = pub->clip.v210.size() + pub->clip.audio.size() * sizeof(float);
                if (pub->anim) ram_bytes_ = pub->anim_fill->data.size() + (pub->anim_alpha ? pub->anim_alpha->data.size() : 0);
                // The replaced media goes to the graveyard: the writer may still hold it (and grain
                // slots its frames), and freeing hundreds of MB there would cost it a frame.
                if (auto old = published_.exchange(std::move(pub))) graveyard.push_back(std::move(old));
                seen = ticket;
            }
        }
    }
}

Output::FlowSet Output::wanted_flows(const OutputConfig& cfg) const {
    return {master_v_.load(), master_a_.load(), master_d_.load() && cfg.anc, master_k_.load() && cfg.key_mode == KeyMode::FillKey};
}

void Output::reopen(const OutputConfig& cfg, const VideoFormat& fmt, const FlowSet& on) {
    for (auto* task : {&video_task_, &audio_task_, &data_task_, &key_task_})
        if (task->running.valid()) task->running.get();
    if (flows_open_) {
        video_.close(mxl_);
        audio_.close(mxl_);
        data_.close(mxl_);
        key_.close(mxl_);
        flows_open_ = false;
    }
    ids_ = derive_output_ids(node_, index_, fmt, cfg.audio_channels, cfg.key_mode == KeyMode::V210a);
    update_flows(cfg, fmt, on, true, true);
    flows_open_ = true;
}

bool Output::flows_present(const FlowSet& on) const {
    return (!on.video || video_.present()) && (!on.audio || audio_.present()) && (!on.data || data_.present()) && (!on.key || key_.present());
}

bool Output::update_flows(const OutputConfig& cfg, const VideoFormat& fmt, const FlowSet& on, bool look, bool wait) {
    struct Entry {
        MxlFlow& flow;
        FlowTask& task;
        std::string FlowDefs::*def;
        bool on;
    };
    bool changed = false;
    bool busy = false;
    for (const auto& [flow, task, def, wanted] : {Entry{video_, video_task_, &FlowDefs::video, on.video}, Entry{audio_, audio_task_, &FlowDefs::audio, on.audio},
                                                  Entry{data_, data_task_, &FlowDefs::data, on.data}, Entry{key_, key_task_, &FlowDefs::key, on.key}}) {
        bool again = false;
        if (task.running.valid()) {
            if (task.running.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                busy = true;
                continue;
            }
            task.running.get();
            changed = true;
            again = task.on != wanted;  // switched back meanwhile
        }
        if (wanted ? (!look && !again) || flow.present() : !flow.active()) continue;
        changed = true;
        const auto ids = derive_output_ids(node_, index_, fmt, cfg.audio_channels, cfg.key_mode == KeyMode::V210a);
        // One audio block per grain: 960 samples at 50 per second, 800 or 801 at 59.94.
        const auto gr = fmt.grain_rate();
        const auto largest_grain = &flow == &audio_ ? static_cast<std::uint32_t>((48000 * static_cast<std::int64_t>(gr.den) + gr.num - 1) / gr.num) : 0;
        auto apply = [this, &flow = flow, &error = task.error, json = flow_defs(ids, cfg, fmt).*def, wanted = wanted, largest_grain] {
            apply_flow(flow, json, wanted, largest_grain, error);
        };
        if (wait) {
            apply();
        } else {
            task.on = wanted;
            task.running = std::async(std::launch::async, std::move(apply));
            busy = true;
        }
    }
    if (!busy && (look || changed)) flows_ready_ = flows_present(on);
    return changed;
}

void Output::apply_flow(MxlFlow& flow, const std::string& def, bool on, std::uint32_t max_commit, std::string& last_error) {
    if (!on) {
        log_info("flow " + flow.id() + " released: its sender is off");
        flow.close(mxl_);
        return;
    }
    if (flow.active()) log_warn("flow " + flow.id() + " was removed from outside: created again");
    std::string error;
    try {
        mxl_.restore_domain();
        flow.open(mxl_, def, max_commit);
    } catch (const std::exception& ex) {
        error = std::string("flow open failed: ") + ex.what();
    }
    if (!error.empty() && error != last_error) log_error(error);  // tried again, logged once
    last_error = error;
}

double Output::writer_stalled_s() const {
    const auto beat = writer_beat_ms_.load();
    return beat == 0 ? 0 : static_cast<double>(steady_ms() - beat) / 1000;
}

// The writer's side of the decode-ahead: frame `frame` of `media`, or null while it is not decoded
// yet (then `stream_shown_` holds the frame shown last). Frames before it are dropped; a frame the
// window does not hold restarts it there (a seek, a new item). The pointer stays valid until the
// next call (the stream thread only appends).
const Output::StreamFrame* Output::stream_take(const std::shared_ptr<const Media>& media, std::int64_t frame) {
    std::lock_guard lock(stream_mu_);
    if (stream_media_ != media) {
        stream_media_ = media;
        stream_last_ = -1;
        stream_drop(stream_.size());
        stream_shown_ = StreamFrame{};
        ++stream_gen_;
    }
    if (!media) return nullptr;
    stream_want_ = frame;
    const auto it = std::find_if(stream_.begin(), stream_.end(), [&](const StreamFrame& f) { return f.frame == frame; });
    const StreamFrame* found = nullptr;
    if (it != stream_.end()) {
        stream_drop(static_cast<std::size_t>(it - stream_.begin()));
        found = &stream_.front();
        stream_last_ = frame;
    } else if (!stream_.empty()) {
        stream_drop(stream_.size());
        ++stream_gen_;
    }
    stream_cv_.notify_one();
    return found;
}

// Drops the first `count` frames of the window (stream_mu_ held). The frame shown last moves to
// `stream_shown_`; the other buffers go to the pool, so neither is copied nor allocated again.
void Output::stream_drop(std::size_t count) {
    auto recycle = [&](std::vector<std::uint8_t>&& buf) {
        if (!buf.empty() && stream_pool_.size() < 4) stream_pool_.push_back(std::move(buf));
    };
    for (std::size_t i = 0; i < count; ++i) {
        StreamFrame& f = stream_.front();
        if (f.frame == stream_last_) {
            std::swap(stream_shown_, f);
            stream_last_ = -1;
        }
        recycle(std::move(f.v210));
        stream_.pop_front();
    }
}

// Decodes the streaming media's frames from the writer's frame on, up to PLAYER_PREROLL_FRAMES
// ahead (at least 2), in play order (after the last frame the first when the output loops).
void Output::stream_main() {
    MezzanineReader reader;
    std::string open_path;
    std::string last_error;
    StreamFrame next;
    while (!stop_) {
        bool loop = true;
        VideoFormat fmt;
        {
            std::lock_guard lock(mu_);
            loop = loop_;
            fmt = fmt_;
        }
        std::shared_ptr<const Media> media;
        std::int64_t k = 0;
        std::uint64_t gen = 0;
        {
            std::unique_lock lock(stream_mu_);
            ahead_ = static_cast<int>(stream_.size());
            const auto cap = static_cast<std::size_t>(std::max(2, preroll_frames_));
            if (stream_media_ && !stream_media_->mezz.empty() && stream_.size() < cap) {
                media = stream_media_;
                gen = stream_gen_;
                if (next.v210.empty() && !stream_pool_.empty()) {
                    next.v210 = std::move(stream_pool_.back());
                    stream_pool_.pop_back();
                }
                // An empty window starts one frame after the writer's (it shows that one by
                // the time the frame is decoded); a paused writer keeps asking for its frame.
                k = stream_.empty() ? stream_want_ : stream_.back().frame + 1;
                if (stream_.empty() && k > 0) ++k;
            } else {
                stream_cv_.wait_for(lock, std::chrono::milliseconds(5));
            }
        }
        if (!media) {
            if (!open_path.empty() && !stream_media_) {
                reader.close();
                open_path.clear();
            }
            continue;
        }
        if (k >= media->frames) {
            if (!loop) {
                std::unique_lock lock(stream_mu_);
                stream_cv_.wait_for(lock, std::chrono::milliseconds(5));
                continue;
            }
            k %= media->frames;
        }
        std::string err;
        if (open_path != media->mezz) {
            open_path.clear();
            if (!reader.open(media->mezz, err) || reader.width() != fmt.width || reader.height() != fmt.height) {
                if (err.empty()) err = "mezzanine size differs from the output format";
                if (err != last_error) log_error("output " + std::to_string(index_) + ": stream: " + err);
                last_error = err;
                reader.close();
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                continue;
            }
            open_path = media->mezz;
        }
        const std::uint64_t a0 = samples_until_grain(static_cast<std::uint64_t>(k), fmt.frame_rate);
        const int count = static_cast<int>(samples_in_grain(static_cast<std::uint64_t>(k), fmt.frame_rate));
        next.frame = k;
        next.channels = reader.channels();
        next.v210.resize(v210_size(fmt.width, fmt.height));
        next.audio.assign(static_cast<std::size_t>(count) * static_cast<std::size_t>(std::max(0, next.channels)), 0.f);
        if (!reader.read(k, next.v210.data(), next.channels > 0 ? next.audio.data() : nullptr, a0, count, err)) {
            if (err != last_error) log_error("output " + std::to_string(index_) + ": stream frame " + std::to_string(k) + ": " + err);
            last_error = err;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        last_error.clear();
        std::lock_guard lock(stream_mu_);
        if (gen == stream_gen_ && media == stream_media_) {
            stream_.push_back(std::move(next));
            next = StreamFrame{};
        }
    }
}

void Output::writer_main() {
    OverlayRenderer overlay(font_dir_);
    std::uint64_t last_index = 0;
    bool have_last = false;
    MezzanineReader reader;
    std::string reader_path;
    std::int64_t last_loop_index = 0;
    // Two frame buffers, reused: one may be the published thumbnail frame while
    // the other is rendered. A new 5.5 MB buffer per grain cost a zero fill each.
    std::shared_ptr<Frame> frames[2];
    // Black is packed once per format: packing every line per grain was a cost of its own.
    std::vector<std::uint8_t> black;
    std::shared_ptr<const void> black_token;
    int black_w = 0;
    int black_h = 0;
    auto black_frame = [&](int w, int h) -> StillFrame {
        if (w != black_w || h != black_h) {
            black.assign(v210_size(w, h), 0);
            fill_v210(black.data(), w, h, kYBlack, kCMid, kCMid);
            black_w = w;
            black_h = h;
            black_token = std::make_shared<int>(0);
        }
        return {black.data(), black_token};
    };
    std::vector<std::uint8_t> key_idle;  // the idle key frame
    std::shared_ptr<const void> key_idle_token;
    int key_idle_y = -1;
    // The v210a alpha plane of sources without alpha, as the idle key says (packed once).
    std::vector<std::uint8_t> a10_idle;
    std::shared_ptr<const void> a10_idle_token;
    int a10_idle_v = -1;
    // The transparent pattern's key (key_min) and alpha plane (0), packed on first use.
    std::vector<std::uint8_t> key_clear, a10_clear;
    std::shared_ptr<const void> key_clear_token, a10_clear_token;
    int key_clear_y = -1;
    std::vector<std::uint8_t> key_buf;   // the key, unless it is rendered into its grain
    std::vector<std::uint8_t> a10_buf;   // the v210a alpha plane, unless rendered into the grain
    // Grain slots of the video and key flows; forgotten whenever the flows are opened again.
    std::unordered_map<const std::uint8_t*, SlotState> fill_slots;
    std::unordered_map<const std::uint8_t*, SlotState> key_slots;
    std::vector<DrawnRect> drawn;
    ClipAudio clip_audio;
    bool stream_held = false;
    auto next_flow_check = std::chrono::steady_clock::now();
    FlowSet applied_on;
    while (!stop_) {
        writer_beat_ms_ = steady_ms();
        OutputConfig cfg;
        SourceDesc src;
        VideoFormat fmt;
        int gen = 0;
        std::string transport;
        bool loop = true;
        bool src_alpha = false;
        {
            std::lock_guard lock(mu_);
            cfg = cfg_;
            src = source_;
            src_alpha = load_override_ ? load_src_.alpha_item : source_.alpha_item;
            fmt = fmt_;
            gen = config_gen_;
            transport = transport_;
            loop = loop_;
        }
        const FlowSet on = wanted_flows(cfg);
        if (gen != applied_gen_) {
            reopen(cfg, fmt, on);
            fill_slots.clear();  // new writers, new grain mappings
            key_slots.clear();
            applied_gen_ = gen;
            have_last = false;
            {
                std::lock_guard lock(mu_);
                origin_valid_ = false;
                media_gen_++;
            }
            reader.close();
            reader_path.clear();
        } else {
            // A sender was switched, or files were removed from the domain while the writer still
            // holds them: every reader has lost the flow, and MXL reports nothing.
            const bool look = on != applied_on || std::chrono::steady_clock::now() >= next_flow_check;
            if (look) next_flow_check = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            if (update_flows(cfg, fmt, on, look, false)) {
                fill_slots.clear();  // the new files are new slots
                key_slots.clear();
            }
        }
        applied_on = on;
        auto media = published_.load();
        if (!media) media = std::make_shared<const Media>();
        // A video that streams from its mezzanine; else the stream thread lets go of the old one.
        const bool streaming = !media->mezz.empty() && media->ready && media->frames > 0 && !media->anim;
        if (!streaming && stream_held) stream_take(nullptr, 0);
        stream_held = streaming;
        const Rational gr = fmt.grain_rate();
        mxlRational rr{gr.num, gr.den};
        const std::uint64_t now = mxlGetCurrentIndex(&rr);
        if (have_last && now <= last_index) {
            const auto ns = mxlGetNsUntilIndex(last_index + 1, &rr);
            if (ns != MXL_UNDEFINED_INDEX && ns > 0) mxlSleepForNs(std::min<std::uint64_t>(ns, 20000000ull));
            continue;
        }
        if (have_last && now > last_index + 1) underruns_ += now - last_index - 1;
        const std::uint64_t idx = now;
        const bool inter = fmt.interlaced();
        const std::uint64_t abs_frame = inter ? idx / 2 : idx;
        std::int64_t media_frame = 0;
        const StreamFrame* streamed = nullptr;  // this grain's frame from the decode-ahead
        // field: the grain's field in time (0 first, 1 second); lines: the frame lines it carries
        // (0 top/even, 1 bottom/odd). bff writes the bottom field first.
        int field = inter ? static_cast<int>(idx & 1u) : -1;
        const int lines = inter ? fmt.field_lines(idx) : 0;
        std::int64_t loop_index = 0;
        bool idle = transport == "stop";
        {
            std::lock_guard lock(mu_);
            if (!origin_valid_) {
                origin_frame_index_ = static_cast<std::int64_t>(abs_frame);
                play_origin_grain_ = idx;
                origin_valid_ = true;
            }
            const std::int64_t delta = static_cast<std::int64_t>(abs_frame) - origin_frame_index_;
            if (transport == "pause") media_frame = hold_frame_;
            else if (transport == "stop") media_frame = 0;
            else media_frame = origin_media_ + std::max<std::int64_t>(0, delta);
        }
        // A video that is still loading has no length yet (it counted a loop per frame).
        const std::int64_t dur = ((src.type == "video" || media->anim) && media->ready && media->frames > 0) ? media->frames : 0;
        if (dur > 0 && transport == "play") {
            if (loop) {
                loop_index = media_frame / dur;
                media_frame = media_frame % dur;
            } else if (media_frame >= dur) {
                media_frame = dur - 1;
                idle = false;
            }
        }
        const std::int64_t playhead = media_frame;
        std::int64_t item_frames = dur;
        if (src.type == "playlist" && !src.entries.empty()) {
            const auto loc = locate_playlist(src.entries, std::max<std::int64_t>(0, media_frame));
            loop_index = loc.loop_index;
            media_frame = loc.frame_in_item;
            const auto& entry = src.entries[static_cast<std::size_t>(loc.entry)];
            item_frames = std::max<std::int64_t>(1, entry.frames);
            if (media->item_id != entry.item_id) {
                std::lock_guard lock(mu_);
                if (load_src_.item_id != entry.item_id) {
                    load_src_ = src;
                    load_src_.item_id = entry.item_id;
                    load_src_.type = "video";
                    load_src_.alpha_item = entry.alpha;
                    load_override_ = true;
                    media_gen_++;
                }
            }
            src.type = media->still ? "still" : (media->ready ? "video" : src.type);
            src.item_id = entry.item_id;
        }
        playhead_ = playhead;
        position_ = item_frames > 0 ? media_frame : 0;
        length_ = item_frames;
        if (loop_index != last_loop_index) {
            if (loop_index > last_loop_index) loops_ += static_cast<std::uint64_t>(loop_index - last_loop_index);
            last_loop_index = loop_index;
        }

        const std::size_t full_bytes = v210_size(fmt.width, fmt.height);
        std::shared_ptr<Frame> frame;
        for (auto& f : frames) {
            if (!f || f.use_count() == 1) {
                if (!f) f = std::make_shared<Frame>();
                frame = f;
                break;
            }
        }
        if (!frame) frame = std::make_shared<Frame>();  // both held by thumbnail readers
        std::vector<std::uint8_t>& full = frame->v210;
        if (full.size() != full_bytes) full.assign(full_bytes, 0);
        const bool write_v = on.video && !video_task_.running.valid();
        const bool write_a = on.audio && !audio_task_.running.valid();
        const bool write_d = on.data && !data_task_.running.valid();
        const bool write_k = on.key && !key_task_.running.valid();
        const bool v210a = cfg.key_mode == KeyMode::V210a;
        const std::size_t a10_bytes = v210a ? alpha10_size(fmt.width, fmt.height) : 0;
        // A progressive grain is rendered straight into the MXL grain (the fill, then the v210a
        // alpha plane), and the fill_key key into the key grain: copying every rendered frame into
        // its grain was most of the writer's time. Interlaced grains are fields cut from `full`.
        GrainTarget video_grain;
        GrainTarget key_grain_target;
        std::uint8_t* fill = full.data();
        if (write_v && flows_open_ && !inter) {
            video_grain.open(video_, idx, full_bytes + a10_bytes);
            if (video_grain.direct) fill = video_grain.payload;
        }
        // The fill_key key; v210a carries its alpha plane after the fill instead. The idle key
        // frame is packed once.
        const int key_y = cfg.idle_key == IdleKey::Transparent ? cfg.key_min : cfg.key_max;
        std::uint8_t* key = nullptr;
        if (cfg.key_mode == KeyMode::FillKey) {
            if (key_idle.size() != full_bytes || key_idle_y != key_y) {
                key_idle.assign(full_bytes, 0);
                fill_v210(key_idle.data(), fmt.width, fmt.height, key_y, kCMid, kCMid);
                key_idle_y = key_y;
                key_idle_token = std::make_shared<int>(0);
            }
            key_buf.resize(full_bytes);
            key = key_buf.data();
            if (write_k && flows_open_ && !inter) {
                key_grain_target.open(key_, idx, full_bytes);
                if (key_grain_target.direct) key = key_grain_target.payload;
            }
        }
        std::uint8_t* a10 = nullptr;
        if (v210a) {
            // Patterns, videos and black carry the idle key in the alpha plane too (it was 0).
            const int a10_v = cfg.idle_key == IdleKey::Transparent ? 0 : 1023;
            if (a10_idle.size() != a10_bytes || a10_idle_v != a10_v) {
                a10_idle.assign(a10_bytes, 0);
                fill_alpha10(a10_idle.data(), fmt.width, fmt.height, a10_v);
                a10_idle_v = a10_v;
                a10_idle_token = std::make_shared<int>(0);
            }
            if (video_grain.direct) {
                a10 = video_grain.payload + full_bytes;
            } else {
                a10_buf.resize(a10_bytes);
                a10 = a10_buf.data();
            }
        }
        // What the grain shows under the overlay. A still source (a pattern that does not move, a
        // still image, black) is not copied again into a grain slot that already holds it.
        StillFrame fill_src;
        StillFrame key_src{key_idle.data(), key_idle_token};
        StillFrame a10_src{a10_idle.data(), a10_idle_token};
        bool keyed_still = false;
        bool premultiplied = false;
        std::string item_name;
        auto transparent_key = [&] {
            if (key && (key_clear.size() != full_bytes || key_clear_y != cfg.key_min)) {
                key_clear.assign(full_bytes, 0);
                fill_v210(key_clear.data(), fmt.width, fmt.height, cfg.key_min, kCMid, kCMid);
                key_clear_y = cfg.key_min;
                key_clear_token = std::make_shared<int>(0);
            }
            if (a10 && a10_clear.size() != a10_bytes) {
                a10_clear.assign(a10_bytes, 0);
                a10_clear_token = std::make_shared<int>(0);
            }
            if (key) key_src = StillFrame{key_clear.data(), key_clear_token};
            if (a10) a10_src = StillFrame{a10_clear.data(), a10_clear_token};
        };
        if (idle || src.type == "pattern" || !media->ready) {
            if (!idle && src.type == "pattern") {
                PatternRequest req;
                req.format = fmt;
                req.pattern = parse_video_pattern(src.pattern);
                req.pluge = src.pluge;
                req.frame_index = static_cast<std::uint64_t>(std::max<std::int64_t>(0, media_frame));
                // Each field of an interlaced grain is sampled at its own time: moving patterns
                // advance between the first and the second field.
                req.field = field;
                // On the frame of the beep (below): both count from the grain index, not from the start of the source.
                req.flash = (src.sync_beep || src.pattern == "av_sync") && is_sync_frame(abs_frame, fmt.frame_rate);
                // A moving pattern is rendered per grain. Any other is the loader's frame; until the
                // loader has it (a few ms after a switch) the last pattern stays, or black.
                if (pattern_moves(req.pattern)) {
                    render_pattern(req, fill);
                } else {
                    const bool same = media->pattern == src.pattern && media->pattern_pluge == src.pluge && media->format == fmt.name;
                    const auto& pf = media->pattern_v210[same && req.flash && !media->pattern_v210[1].empty() ? 1 : 0];
                    if (pf.size() == full_bytes) fill_src = StillFrame{pf.data(), std::shared_ptr<const void>(media, pf.data())};
                    else fill_src = black_frame(fmt.width, fmt.height);
                }
                // Black at alpha 0, whatever the idle key: only the burn-ins are keyed.
                if (req.pattern == VideoPattern::Transparent) transparent_key();
            } else {
                fill_src = black_frame(fmt.width, fmt.height);
                // An item with alpha (a still, an animation) that is loading, converting or was
                // refused is transparent, not the idle key: a keyer must not show a black frame.
                // Stop keeps the idle key.
                if (!idle && src_alpha) transparent_key();
                // Not ready yet means the loader is still decoding. Keep black on time;
                // that wait is not an underrun.
            }
        } else if (media->still) {
            keyed_still = true;
            fill_src = media->still_fill.size() == full_bytes ? StillFrame{media->still_fill.data(), media} : black_frame(fmt.width, fmt.height);
            if (media->still_key.size() == full_bytes) key_src = StillFrame{media->still_key.data(), media};
            if (media->still_a10.size() == a10_bytes) a10_src = StillFrame{media->still_a10.data(), media};
            premultiplied = media->premultiplied;
            item_name = media->name;
        } else if (media->anim) {
            // An animated GIF or APNG as a clip: its frame for this output frame, from RAM. The
            // token is the frame's own address, so a grain slot that still holds it is not copied.
            keyed_still = true;
            const std::int64_t k = std::clamp<std::int64_t>(media_frame, 0, std::max<std::int64_t>(0, media->frames - 1));
            const int n = static_cast<int>(media->anim_durations.size());
            const auto g = static_cast<std::size_t>(animation_frame_at(k, media->frames, media->anim_durations.data(), n));
            const auto& anim_fill = media->anim_fill->data;
            if (anim_fill.size() == static_cast<std::size_t>(n) * full_bytes && g < static_cast<std::size_t>(n)) {
                const std::uint8_t* p = anim_fill.data() + g * full_bytes;
                fill_src = StillFrame{p, std::shared_ptr<const void>(media, p)};
            } else {
                fill_src = black_frame(fmt.width, fmt.height);
            }
            // Media loaded for another key mode (until the loader has reloaded it) has another size.
            const std::size_t alpha_bytes = key ? full_bytes : a10_bytes;
            if (alpha_bytes && media->anim_alpha && media->anim_alpha->data.size() == static_cast<std::size_t>(n) * alpha_bytes &&
                g < static_cast<std::size_t>(n)) {
                const std::uint8_t* p = media->anim_alpha->data.data() + g * alpha_bytes;
                (key ? key_src : a10_src) = StillFrame{p, std::shared_ptr<const void>(media, p)};
            }
            premultiplied = media->premultiplied;
            item_name = media->name;
        } else if (media->ram && media->clip.frames > 0) {
            const std::int64_t f = std::clamp<std::int64_t>(media_frame, 0, media->clip.frames - 1);
            const std::size_t off = static_cast<std::size_t>(f) * full_bytes;
            if (off + full_bytes <= media->clip.v210.size()) std::memcpy(fill, media->clip.v210.data() + off, full_bytes);
            else fill_src = black_frame(fmt.width, fmt.height);
            item_name = media->name;
        } else if (streaming) {
            // Streams from the mezzanine: the decoded frame, else (decode behind) the last one shown.
            streamed = stream_take(media, std::clamp<std::int64_t>(media_frame, 0, media->frames - 1));
            if (streamed && streamed->v210.size() == full_bytes) {
                std::memcpy(fill, streamed->v210.data(), full_bytes);
            } else {
                streamed = nullptr;
                ++stream_missed_;
                if (stream_shown_.v210.size() == full_bytes) std::memcpy(fill, stream_shown_.v210.data(), full_bytes);
                else fill_src = black_frame(fmt.width, fmt.height);
            }
            item_name = media->name;
        } else {
            fill_src = black_frame(fmt.width, fmt.height);
        }
        SlotState* fill_slot = video_grain.direct ? &fill_slots[fill] : nullptr;
        SlotState* key_slot = key_grain_target.direct ? &key_slots[key] : nullptr;
        place_still(fill, full_bytes, fmt.width, fmt.height, fill_src, fill_slot ? &fill_slot->fill : nullptr);
        if (a10) place_alpha(a10, a10_bytes, fmt.width, fmt.height, a10_src, fill_slot ? &fill_slot->alpha : nullptr);
        if (key) place_still(key, full_bytes, fmt.width, fmt.height, key_src, key_slot ? &key_slot->fill : nullptr);

        PlaceholderVars vars;
        vars.label = cfg.label;
        vars.host = hostname();
        vars.item = item_name.empty() ? video_pattern_name(parse_video_pattern(src.pattern)) : item_name;
        vars.loop = std::to_string(loop_index);
        vars.frame = std::to_string(abs_frame);
        vars.utc = clock_string(false);
        vars.local = clock_string(true);
        vars.flow = ids_.video_flow.str().substr(0, 8);
        vars.tai = std::to_string(index_to_timestamp_ns(idx, gr));
        TimecodeQuery tq;
        tq.source = cfg.tc_source;
        tq.drop_frame = cfg.drop_frame;
        tq.free_start_frame = cfg.free_start_frame;
        tq.since_start_frame = std::max<std::int64_t>(0, media_frame);
        tq.media_frame = std::max<std::int64_t>(0, media_frame);
        tq.media_start_frame = parse_tc_frames(media->tc_start, timecode_fps(fmt.frame_rate));
        std::tm tm{};
        const std::time_t wall = std::time(nullptr);
        localtime_r(&wall, &tm);
        tq.tz_offset_seconds = static_cast<int>(tm.tm_gmtoff);
        const Timecode tc = timecode_for_grain(idx, fmt, tq);
        vars.timecode = tc.format();

        OverlayFrame of;
        of.format = fmt;
        of.burnin = cfg.burnin;
        of.vars = vars;
        of.keyed_still = keyed_still;
        of.premultiplied = premultiplied;
        of.grain_index = idx;
        std::shared_ptr<const Sprite> sprites[2];  // held until the overlay is drawn
        for (int i = 0; i < std::min(2, static_cast<int>(cfg.burnin.boxes.size())); ++i) {
            const auto& box = cfg.burnin.boxes[static_cast<std::size_t>(i)];
            if (!box.enabled || box.content == "builtin" || box.content.empty()) continue;
            sprites[i] = sprites_[i].load();
            const auto& sprite = sprites[i];
            if (sprite && sprite->id == box.content && !sprite->frames.empty()) {
                double total = 0;
                const double t = static_cast<double>(index_to_timestamp_ns(idx, gr)) / 1e9;
                const int fi = sprite_frame_at_time(t, sprite->durations.data(), static_cast<int>(sprite->durations.size()), total);
                of.sprites[i].rgba = sprite->frames[static_cast<std::size_t>(fi)].data();
                of.sprites[i].w = sprite->w;
                of.sprites[i].h = sprite->h;
            }
        }
        // Every burn-in also goes into the alpha (v210a) or the key (fill_key), with its opacity.
        AlphaTarget alpha;
        if (a10) alpha = {AlphaTarget::Kind::A10, a10, cfg.key_min, cfg.key_max};
        else if (key) alpha = {AlphaTarget::Kind::Key, key, cfg.key_min, cfg.key_max};
        drawn.clear();
        overlay.apply(fill, alpha, of, &drawn);
        if (fill_slot) fill_slot->fill.rects = drawn;
        if (fill_slot && a10) fill_slot->alpha.rects = drawn;
        if (key_slot) key_slot->fill.rects = drawn;

        // A thumbnail frame is published every 5th grain; rendered in place, it is copied out
        // of the grain only when thumbnail() asked for one.
        const bool publish_thumb = (idx % 5) == 0 && (!video_grain.direct || thumb_wanted_.exchange(false));
        if (publish_thumb && video_grain.direct) std::memcpy(full.data(), fill, full_bytes);

        bool late = false;
        if (video_grain.opened()) {
            late = !video_grain.commit(full.data(), full_bytes, a10, a10_bytes);
        } else if (write_v && flows_open_ && !inter && !v210a) {
            late = !video_.write_video(idx, full.data(), full_bytes); // the grain did not open: fails the same way
        } else if (write_v && flows_open_) {
            // An interlaced grain is one field cut from the frame.
            std::vector<std::uint8_t> grain;
            if (inter) {
                grain.resize(v210_size(fmt.width, fmt.field_height()));
                extract_v210_field(full.data(), fmt.width, fmt.height, lines, grain.data());
            } else {
                grain.assign(full.begin(), full.end());
            }
            if (v210a) {
                const int gh = inter ? fmt.field_height() : fmt.height;
                const std::size_t asz = alpha10_size(fmt.width, gh);
                std::vector<std::uint8_t> apart(asz);
                if (inter) {
                    const std::uint32_t stride = alpha10_line_stride(fmt.width);
                    int o = 0;
                    for (int y = lines; y < fmt.height; y += 2) {
                        if (static_cast<std::size_t>(y + 1) * stride <= a10_bytes)
                            std::memcpy(apart.data() + static_cast<std::size_t>(o) * stride, a10 + static_cast<std::size_t>(y) * stride, stride);
                        ++o;
                    }
                } else if (a10_bytes >= asz) {
                    std::memcpy(apart.data(), a10, asz);
                }
                grain.insert(grain.end(), apart.begin(), apart.end());
            }
            late = !video_.write_video(idx, grain.data(), grain.size());
        }
        if (key_grain_target.opened()) {
            key_grain_target.commit(key_buf.data(), full_bytes);
        } else if (write_k && flows_open_ && !inter) {
            key_.write_video(idx, key, full_bytes);
        } else if (write_k && flows_open_) {
            std::vector<std::uint8_t> field_key(v210_size(fmt.width, fmt.field_height()));
            extract_v210_field(key, fmt.width, fmt.height, lines, field_key.data());
            key_.write_video(idx, field_key.data(), field_key.size());
        }

        const int channels = cfg.audio_channels;
        const std::uint32_t count = samples_in_grain(idx, gr);
        const std::uint64_t sample_index = samples_until_grain(idx, gr);
        const std::size_t second_field_at = field == 1 ? samples_in_grain(abs_frame * 2, gr) : 0;  // in the frame's audio
        std::vector<float> planar(static_cast<std::size_t>(channels) * count, 0.f);
        const bool silence = idle || (transport == "pause" && cfg.pause_audio == PauseAudio::Silence) ||
                             (src.type == "still" && src.audio == "silence");
        if (transport == "pause") clip_audio.pause();
        if (!silence && (src.type == "pattern" || transport == "pause")) {
            const auto program = program_for(src, channels);
            const bool beep = program.sync_beep && is_sync_frame(abs_frame, fmt.frame_rate) && field <= 0;
            render_audio(program, sample_index, static_cast<int>(count), beep, planar.data());
        } else if (!silence && media->ram && media->clip.channels > 0 && media->clip.audio_samples > 0) {
            const auto f = static_cast<std::uint64_t>(std::max<std::int64_t>(0, media_frame));
            const auto first = std::min(samples_until_grain(f, fmt.frame_rate), media->clip.audio_samples);
            const auto n = std::min<std::uint64_t>(samples_in_grain(f, fmt.frame_rate), media->clip.audio_samples - first);
            clip_audio.push(media.get(), media_frame, media->frames, media->clip.audio.data() + first * static_cast<std::uint64_t>(media->clip.channels),
                            static_cast<std::size_t>(n), media->clip.channels, second_field_at);
            clip_audio.take(count, channels, planar.data());
        } else if (!silence && streamed && streamed->channels > 0) {
            clip_audio.push(media.get(), media_frame, media->frames, streamed->audio.data(),
                            streamed->audio.size() / static_cast<std::size_t>(streamed->channels), streamed->channels, second_field_at);
            clip_audio.take(count, channels, planar.data());
        } else if (!silence && src.type == "still") {
            render_audio(program_for(src, channels), sample_index, static_cast<int>(count), false, planar.data());
        }
        if (write_a && flows_open_) {
            if (!audio_.write_audio(sample_index, planar.data(), channels, static_cast<int>(count))) late = true;
        }
        if (write_d && flows_open_) {
            // Same index as the video grain: at an interlaced format each field has its own ANC grain.
            auto grain_anc = encode_anc_grain(anc_packet_for_grain(idx, fmt, tc, cfg.atc));
            data_.write_data(idx, grain_anc.data(), grain_anc.size());
        }
        if (late) underruns_++;
        grains_++;
        last_index = idx;
        have_last = true;
        if (publish_thumb) {
            frame->width = fmt.width;
            frame->height = fmt.height;
            frame->index = idx;
            thumb_frame_.store(frame);
        }
        {
            std::lock_guard lock(meter_mu_);
            meters_.assign(static_cast<std::size_t>(channels), 0.f);
            for (int c = 0; c < channels; ++c) {
                float peak = 0;
                const float* p = planar.data() + static_cast<std::size_t>(c) * count;
                for (std::uint32_t i = 0; i < count; ++i) peak = std::max(peak, std::fabs(p[i]));
                meters_[static_cast<std::size_t>(c)] = peak;
            }
        }
    }
    for (auto* task : {&video_task_, &audio_task_, &data_task_, &key_task_})
        if (task->running.valid()) task->running.get();
    if (flows_open_) {
        video_.close(mxl_);
        audio_.close(mxl_);
        data_.close(mxl_);
        key_.close(mxl_);
        flows_open_ = false;
    }
}

nlohmann::json Output::status() const {
    std::lock_guard lock(mu_);
    auto media = published_.load();
    if (!media) media = std::make_shared<const Media>();
    const double fps = fmt_.frame_rate.to_double();
    // Frame within the current item (a video, or a playlist's entry) and the item's length.
    const std::int64_t length = length_.load();
    const std::int64_t position = std::clamp<std::int64_t>(position_.load(), 0, std::max<std::int64_t>(0, length - 1));
    double progress = 0;
    double remain = 0;
    if (length > 1 && fps > 0) {
        progress = static_cast<double>(position) / static_cast<double>(length);
        remain = static_cast<double>(length - position) / fps;
    }
    return nlohmann::json{{"index", index_},
                          {"label", cfg_.label},
                          {"format", fmt_.name},
                          {"audio_channels", cfg_.audio_channels},
                          {"transport", transport_},
                          {"loop", loop_},
                          {"source", source_to_json(source_)},
                          {"burnin", burnin_to_json(cfg_.burnin)},
                          {"key_mode", key_mode_name(cfg_.key_mode)},
                          {"master_video", master_v_.load()},
                          {"master_audio", master_a_.load()},
                          {"master_data", master_d_.load()},
                          {"master_key", master_k_.load()},
                          {"anc", cfg_.anc},
                          {"tc_source", tc_source_name(cfg_.tc_source)},
                          {"drop_frame", cfg_.drop_frame},
                          {"atc", atc_kind_name(cfg_.atc)},
                          {"video_flow_id", ids_.video_flow.str()},
                          {"audio_flow_id", ids_.audio_flow.str()},
                          {"data_flow_id", ids_.data_flow.str()},
                          {"key_flow_id", ids_.key_flow.str()},
                          {"video_sender_id", ids_.video_sender.str()},
                          {"audio_sender_id", ids_.audio_sender.str()},
                          {"data_sender_id", ids_.data_sender.str()},
                          {"key_sender_id", ids_.key_sender.str()},
                          {"grains", grains_.load()},
                          {"underruns", underruns_.load()},
                          {"loops", loops_.load()},
                          {"decode_ahead", ahead_.load()},
                          {"stream_missed", stream_missed_.load()},
                          {"ram_bytes", ram_bytes_.load()},
                          {"progress", progress},
                          {"remaining_s", remain},
                          {"position", length > 1 ? position : 0},
                          {"frames", length > 1 ? length : 0},
                          {"pause_audio", cfg_.pause_audio == PauseAudio::HoldTone ? "hold_tone" : "silence"},
                          {"idle_key", cfg_.idle_key == IdleKey::Transparent ? "transparent" : "opaque"},
                          {"media_ready", media->ready},
                          {"media_error", media->error},
                          {"item", media->name}};
}

nlohmann::json Output::ids_json() const { return status(); }

void Output::command(const std::string& action) {
    std::function<void()> cb;
    {
        std::lock_guard lock(mu_);
        if (action == "play") {
            transport_ = "play";
            origin_valid_ = false;
            origin_media_ = hold_frame_;
        } else if (action == "pause") {
            // Hold the frame on air (it used to show the last seek or step point).
            if (transport_ == "play") hold_frame_ = playhead_.load();
            transport_ = "pause";
        } else if (action == "stop") {
            transport_ = "stop";
            hold_frame_ = 0;
            origin_media_ = 0;
            origin_valid_ = false;
        } else if (action == "restart") {
            transport_ = "play";
            origin_media_ = 0;
            hold_frame_ = 0;
            origin_valid_ = false;
        } else if (action == "step") {
            if (transport_ == "play") hold_frame_ = playhead_.load();
            transport_ = "pause";
            hold_frame_++;
        }
        cb = on_change;
    }
    if (cb) cb();
}

void Output::library_changed() {
    std::lock_guard lock(mu_);
    const auto media = published_.load();
    const SourceDesc& src = load_override_ ? load_src_ : source_;
    // Only an output still waiting for its item: one that plays loaded media keeps it.
    if ((src.type == "video" || src.type == "still") && !src.item_id.empty() && (!media || !media->ready)) media_gen_++;
}

void Output::set_source(const SourceDesc& src) {
    std::function<void()> cb;
    // Looked up here, not in the writer: the library may be busy.
    const auto has_alpha = [this](const std::string& id) {
        try {
            return library_.get(id).type != ItemType::Video;
        } catch (...) {
            return false;
        }
    };
    const bool alpha_item = (src.type == "video" || src.type == "still") && !src.item_id.empty() && has_alpha(src.item_id);
    auto entries = src.entries;
    for (auto& e : entries) e.alpha = has_alpha(e.item_id);
    {
        std::lock_guard lock(mu_);
        source_ = src;
        source_.alpha_item = alpha_item;
        source_.entries = std::move(entries);
        if (src.pattern == "av_sync") source_.sync_beep = true;
        origin_valid_ = false;
        origin_media_ = 0;
        hold_frame_ = 0;
        load_override_ = false;
        // Reload the picture without recreating MXL flows.
        media_gen_++;
        cb = on_change;
    }
    if (cb) cb();
}

void Output::set_burnin(const BurnInConfig& b) {
    std::function<void()> cb;
    {
        std::lock_guard lock(mu_);
        cfg_.burnin = b;
        if (cfg_.burnin.texts.size() > 8) cfg_.burnin.texts.resize(8);
        if (cfg_.burnin.boxes.size() > 2) cfg_.burnin.boxes.resize(2);
        cb = on_change;
    }
    if (cb) cb();
}

void Output::patch(const nlohmann::json& body, const std::string& client) {
    std::function<void()> cb;
    {
    std::lock_guard lock(mu_);
    bool reopen = false;
    // Taken over as a whole, once every value is known to be valid.
    OutputConfig next = cfg_;
    VideoFormat next_fmt = fmt_;
    if (body.contains("label")) {
        next.label = body.at("label").get<std::string>();
        reopen = true;
    }
    if (body.contains("format")) {
        next.format = body.at("format").get<std::string>();
        auto f = parse_format(next.format);
        if (!f) throw Error("invalid format");
        next_fmt = *f;
        reopen = true;
    }
    if (body.contains("audio_channels")) {
        next.audio_channels = body.at("audio_channels").get<int>();
        if (next.audio_channels < 2 || next.audio_channels > 64) throw Error("audio_channels must be 2..64");
        reopen = true;
    }
    if (body.contains("key_mode")) {
        next.key_mode = parse_key_mode(body.at("key_mode").get<std::string>());
        reopen = true;
    }
    if (body.contains("anc")) {
        next.anc = body.at("anc").get<bool>();
        reopen = true;
    }
    if (body.contains("tc_source")) next.tc_source = parse_tc_source(body.at("tc_source").get<std::string>());
    if (body.contains("drop_frame")) next.drop_frame = body.at("drop_frame").get<bool>();
    if (body.contains("atc")) next.atc = parse_atc_kind(body.at("atc").get<std::string>());
    if (body.contains("loop")) next.loop = body.at("loop").get<bool>();
    if (body.contains("pause_audio")) {
        const auto s = body.at("pause_audio").get<std::string>();
        next.pause_audio = (s == "hold" || s == "hold_tone") ? PauseAudio::HoldTone : PauseAudio::Silence;
    }
    if (body.contains("idle_key")) next.idle_key = body.at("idle_key").get<std::string>() == "transparent" ? IdleKey::Transparent : IdleKey::Opaque;
    if (body.contains("burnin")) next.burnin = burnin_from_json(body.at("burnin"));
    cfg_ = next;
    fmt_ = next_fmt;
    loop_ = next.loop;
    // IS-05 master_enable of this output's senders, as PATCH .../staged on NMOS_PORT sets it.
    if (body.contains("master_video")) switch_master(master_v_, body.at("master_video").get<bool>(), "video", client);
    if (body.contains("master_audio")) switch_master(master_a_, body.at("master_audio").get<bool>(), "audio", client);
    if (body.contains("master_data")) switch_master(master_d_, body.at("master_data").get<bool>(), "data", client);
    if (body.contains("master_key")) switch_master(master_k_, body.at("master_key").get<bool>(), "key", client);
    if (reopen) {
        ids_ = derive_output_ids(node_, index_, fmt_, cfg_.audio_channels, cfg_.key_mode == KeyMode::V210a);
        config_gen_++;
        origin_valid_ = false;
    }
    cb = on_change;
    }
    if (cb) cb();
}

void Output::seek(std::int64_t frame) {
    std::function<void()> cb;
    {
        std::lock_guard lock(mu_);
        if (frame < 0) frame = 0;
        origin_media_ = frame;
        hold_frame_ = frame;
        origin_valid_ = false;
        cb = on_change;
    }
    if (cb) cb();
}

bool Output::on_air(const std::string& item_id) const {
    std::lock_guard lock(mu_);
    for (const auto& box : cfg_.burnin.boxes)
        if (box.enabled && box.content == item_id) return true;
    if (transport_ == "stop") return false;
    if (source_.type == "playlist") return std::any_of(source_.entries.begin(), source_.entries.end(), [&](const PlaylistEntry& e) { return e.item_id == item_id; });
    return (source_.type == "video" || source_.type == "still") && source_.item_id == item_id;
}

void Output::switch_master(std::atomic<bool>& master, bool enabled, const char* sender, const std::string& client) {
    if (master.exchange(enabled) != enabled)
        log_info(std::string(enabled ? "sender_enabled" : "sender_disabled") + ": output " + std::to_string(index_ + 1) + " " + sender + ", by " + client);
}

void Output::set_master(const std::string& sender_id, bool enabled, const std::string& client) {
    OutputIds id;
    {
        std::lock_guard lock(mu_);
        id = ids_;
    }
    if (sender_id == id.video_sender.str()) switch_master(master_v_, enabled, "video", client);
    else if (sender_id == id.audio_sender.str()) switch_master(master_a_, enabled, "audio", client);
    else if (sender_id == id.data_sender.str()) switch_master(master_d_, enabled, "data", client);
    else if (sender_id == id.key_sender.str()) switch_master(master_k_, enabled, "key", client);
}

std::vector<std::uint8_t> Output::thumbnail() const {
    // The writer copies a frame for the thumbnail at its next 5th grain; wait for it briefly.
    thumb_wanted_.store(true);
    for (int i = 0; i < 20; ++i) {
        const auto f = thumb_frame_.load();
        {
            std::lock_guard lock(thumb_mu_);
            if (f && f->index != thumb_index_) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto frame = thumb_frame_.load();
    std::lock_guard lock(thumb_mu_);
    if (frame && frame->index != thumb_index_ && frame->v210.size() == v210_size(frame->width, frame->height)) {
        // Encoded here, in the caller's thread, and only when a newer frame exists.
        const std::string path = std::string("/tmp/mtp-thumb-") + std::to_string(index_) + ".jpg";
        if (v210_to_jpeg(path, frame->v210.data(), frame->width, frame->height, 320)) {
            std::ifstream in(path, std::ios::binary);
            thumb_.assign(std::istreambuf_iterator<char>(in), {});
            thumb_index_ = frame->index;
        }
    }
    return thumb_;
}

std::vector<float> Output::meters() const {
    std::lock_guard lock(meter_mu_);
    return meters_;
}

}  // namespace mtp
