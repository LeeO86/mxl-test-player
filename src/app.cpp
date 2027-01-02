#include "app.hpp"

#include "anc.hpp"
#include "http_server.hpp"
#include "process.hpp"
#include "nmos.hpp"
#include "output.hpp"
#include "util.hpp"
#include "uuid_util.hpp"
#include "widgets.hpp"

#include <mxl/time.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>

#ifndef PLAYER_VERSION
#define PLAYER_VERSION "dev"
#endif
#ifndef PLAYER_MXL_REVISION
#define PLAYER_MXL_REVISION ""
#endif

namespace mtp {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string mime_of(const std::string& path) {
    if (path.size() >= 5 && path.ends_with(".html")) return "text/html; charset=utf-8";
    if (path.ends_with(".js")) return "text/javascript; charset=utf-8";
    if (path.ends_with(".css")) return "text/css; charset=utf-8";
    if (path.ends_with(".svg")) return "image/svg+xml";
    if (path.ends_with(".json")) return "application/json";
    if (path.ends_with(".png")) return "image/png";
    if (path.ends_with(".jpg") || path.ends_with(".jpeg")) return "image/jpeg";
    if (path.ends_with(".woff2")) return "font/woff2";
    return "application/octet-stream";
}

std::string find_web_root(const Config& cfg) {
    if (!cfg.web_root.empty() && fs::exists(cfg.web_root)) return cfg.web_root;
    const char* candidates[] = {"web/dist", "../share/mxl-test-player/web", "/usr/local/share/mxl-test-player/web"};
    for (const char* c : candidates)
        if (fs::exists(fs::path(c) / "index.html")) return c;
    return "web/dist";
}

json builtin_presets() {
    return json::array({{{"id", "bars_tone"},
                         {"name", "Bars + tone"},
                         {"builtin", true},
                         {"video", {{"pattern", "smpte_rp219"}, {"pluge", true}}},
                         {"audio", {{"signal", "sine"}, {"frequency", 1000}, {"level_dbfs", -18}}}},
                        {{"id", "av_sync"},
                         {"name", "A/V sync"},
                         {"builtin", true},
                         {"video", {{"pattern", "av_sync"}}},
                         {"audio", {{"signal", "sync_beep"}, {"level_dbfs", -18}}}},
                        {{"id", "field_order"},
                         {"name", "Field order"},
                         {"builtin", true},
                         {"video", {{"pattern", "field_order"}}},
                         {"audio", {{"signal", "sine"}, {"frequency", 440}, {"level_dbfs", -18}}}},
                        {{"id", "ident_16"},
                         {"name", "Ident 16 ch"},
                         {"builtin", true},
                         {"video", {{"pattern", "smpte_rp219"}}},
                         {"audio", {{"signal", "ident_beeps"}, {"level_dbfs", -18}}}},
                        {{"id", "motion"},
                         {"name", "Motion"},
                         {"builtin", true},
                         {"video", {{"pattern", "motion"}}},
                         {"audio", {{"signal", "pink"}, {"level_dbfs", -20}}}}});
}

SourceDesc source_from_preset(const json& p) {
    SourceDesc s;
    s.type = "pattern";
    s.pattern = p.value("video", json::object()).value("pattern", "smpte_rp219");
    s.pluge = p.value("video", json::object()).value("pluge", false);
    s.audio = p.value("audio", json::object()).value("signal", "sine");
    s.frequency = p.value("audio", json::object()).value("frequency", 1000.0);
    s.level_dbfs = p.value("audio", json::object()).value("level_dbfs", -18.0);
    s.sync_beep = s.pattern == "av_sync" || s.audio == "sync_beep";
    return s;
}

struct Upload {
    std::string id;
    std::string name;
    std::uint64_t size = 0;
    json options = json::object();
    std::map<int, fs::path> chunks;
};

}  // namespace

struct App::Impl {
    Config cfg;
    MxlSession mxl;
    Library library;
    NmosNode nmos;
    HttpServer web;
    HttpServer nmos_http;
    std::vector<std::unique_ptr<Output>> outputs;
    std::string web_root;
    Uuid node;
    std::string domain_id;
    std::mutex lists_mu;  // presets and playlists; not held during save_state()
    std::vector<json> presets;
    std::vector<json> playlists;
    std::mutex mu;  // uploads
    std::map<std::string, Upload> uploads;
    std::uint64_t upload_count = 0;  // since the start
    std::string state_error;  // the last one logged
    std::mutex nmos_mu;  // refresh_nmos(): the outputs are read and handed over as one step
    std::set<std::string> same_labels;  // used by more than one output, as logged last (nmos_mu)
    std::atomic<bool> stalled{false};  // /livez answered 503 last
    std::mutex state_mu;  // one writer of the state file at a time (HTTP threads, outputs, IS-05)
    std::atomic<bool> stop{false};
    std::atomic<bool> shut{false};
    std::atomic<int> code{0};
    std::atomic<std::uint64_t> upload_bytes{0};  // received since the start
    std::thread meter_thread;
    void shutdown_now();

    explicit Impl(Config c)
        : cfg(std::move(c)), library(cfg) {}

    json outputs_state() const;
    json saved_state();
    void save_state();
    void load_state();
    void apply_state(const json& j, const std::string& client);
    std::string not_ready_reason() const;
    std::string stalled_thread() const;
    void refresh_nmos();
    json metrics() const;
    void handle(const HttpRequest& req, HttpResponse& res);
    Output* out(int index);
};

Output* App::Impl::out(int index) {
    if (index < 0 || index >= static_cast<int>(outputs.size())) return nullptr;
    return outputs[static_cast<std::size_t>(index)].get();
}

// The output settings that come back after a restart. Not among them: the format, the audio
// channels and the label, because the deployment sets those.
static const char* const kRestored[] = {"key_mode", "anc", "tc_source", "drop_frame", "atc", "loop", "pause_audio", "idle_key"};

// Per output what the state file and the export hold.
json App::Impl::outputs_state() const {
    json arr = json::array();
    for (const auto& o : outputs) {
        const auto st = o->status();
        json e;
        for (const char* key : {"source", "transport", "burnin", "label", "format", "master_video", "master_audio", "master_data", "master_key"}) e[key] = st.at(key);
        for (const char* key : kRestored) e[key] = st.at(key);
        arr.push_back(std::move(e));
    }
    return arr;
}

// What the state file and the export hold.
json App::Impl::saved_state() {
    json state{{"outputs", outputs_state()}};
    std::lock_guard lock(lists_mu);
    state["presets"] = presets;
    state["playlists"] = playlists;
    return state;
}

void App::Impl::save_state() {
    std::lock_guard state_lock(state_mu);
    std::error_code ec;
    fs::create_directories(fs::path(cfg.state_path).parent_path(), ec);
    const auto error = write_file_atomic(cfg.state_path, saved_state().dump(2));
    if (error != state_error && !error.empty()) log_error("state: " + error + "; the last saved state stays");  // once, not at every change
    state_error = error;
}

// Presets and playlists are looked up by their id: one that is no text would make every lookup fail.
static bool has_bad_id(const json& entry) { return entry.contains("id") && !entry.at("id").is_string(); }

// An import with a word the player does not know is refused. (A PATCH takes the default for it.)
static void check_words(const json& state) {
    static const std::map<std::string, std::vector<std::string>> known{{"key_mode", {"off", "fill_key", "v210a"}},
                                                                       {"tc_source", {"tai", "utc", "local", "media", "free"}},
                                                                       {"atc", {"ltc", "vitc1", "vitc2", "ATC_LTC", "ATC_VITC1", "ATC_VITC2"}},
                                                                       {"pause_audio", {"silence", "hold", "hold_tone"}},
                                                                       {"idle_key", {"opaque", "transparent"}}};
    for (const auto& o : state.value("outputs", json::array()))
        for (const auto& [key, words] : known)
            if (o.contains(key) && std::find(words.begin(), words.end(), o.at(key).get<std::string>()) == words.end())
                throw Error("unknown " + key + ": " + o.at(key).get<std::string>());
}

// Throws when a value has the wrong type, before anything of it is used.
static void check_state(const json& j) {
    if (!j.is_object()) throw Error("the state is not a JSON object");
    for (const char* key : {"outputs", "presets", "playlists"}) {
        if (!j.contains(key)) continue;
        if (!j.at(key).is_array()) throw Error(std::string(key) + " is not a list");
        for (const auto& e : j.at(key))
            if (!e.is_object()) throw Error("an entry of " + std::string(key) + " is not an object");
    }
    if (!j.contains("outputs")) return;
    for (const auto& o : j.at("outputs")) {
        if (o.contains("burnin")) burnin_from_json(o.at("burnin"));
        if (o.contains("source")) source_from_json(o.at("source"));
        if (o.contains("transport")) (void)o.at("transport").get<std::string>();
        for (const char* key : {"key_mode", "tc_source", "atc", "pause_audio", "idle_key"})
            if (o.contains(key)) (void)o.at(key).get<std::string>();
        for (const char* key : {"anc", "drop_frame", "loop", "master_video", "master_audio", "master_data", "master_key"})
            if (o.contains(key)) (void)o.at(key).get<bool>();
    }
}

void App::Impl::load_state() {
    std::ifstream in(cfg.state_path);
    if (!in) return;
    json j;
    try {
        in >> j;
        check_state(j);
    } catch (const std::exception& ex) {
        // Kept for a look: the first change writes a new state file.
        const auto aside = cfg.state_path + ".invalid";
        std::error_code ec;
        fs::rename(cfg.state_path, aside, ec);
        log_error("state: " + cfg.state_path + " cannot be read (" + ex.what() + "): start without it" + (ec ? "" : ", kept as " + aside));
        return;
    }
    apply_state(j, "saved state");
}

void App::Impl::apply_state(const json& state, const std::string& client) {
    json j = state;
    {
        std::lock_guard lock(lists_mu);
        if (j.contains("presets") && j["presets"].is_array()) presets = j["presets"].get<std::vector<json>>();
        if (j.contains("playlists") && j["playlists"].is_array()) playlists = j["playlists"].get<std::vector<json>>();
        // From a state file of an older version, which took such ids.
        std::erase_if(presets, has_bad_id);
        std::erase_if(playlists, has_bad_id);
    }
    if (!j.contains("outputs")) return;
    int i = 0;
    for (const auto& o : j["outputs"]) {
        if (i >= static_cast<int>(outputs.size())) break;
        // Only what differs: a key mode set again would open the flows again.
        const auto st = outputs[i]->status();
        json settings = json::object();
        for (const char* key : kRestored)
            if (o.contains(key) && o.at(key) != st.at(key)) settings[key] = o.at(key);
        if (!settings.empty()) outputs[i]->patch(settings, client);
        if (o.contains("burnin")) outputs[i]->set_burnin(burnin_from_json(o["burnin"]));
        if (o.contains("source")) outputs[i]->set_source(source_from_json(o["source"]));
        if (o.contains("transport")) outputs[i]->command(o["transport"].get<std::string>() == "pause" ? "pause" : o["transport"].get<std::string>() == "stop" ? "stop" : "play");
        const auto ids = outputs[i]->ids();
        if (o.contains("master_video")) outputs[i]->set_master(ids.video_sender.str(), o.at("master_video").get<bool>(), client);
        if (o.contains("master_audio")) outputs[i]->set_master(ids.audio_sender.str(), o.at("master_audio").get<bool>(), client);
        if (o.contains("master_data")) outputs[i]->set_master(ids.data_sender.str(), o.at("master_data").get<bool>(), client);
        if (o.contains("master_key")) outputs[i]->set_master(ids.key_sender.str(), o.at("master_key").get<bool>(), client);
        ++i;
    }
}

void App::Impl::refresh_nmos() {
    std::lock_guard lock(nmos_mu);
    std::set<std::string> labels, same;
    for (const auto& o : outputs)
        if (const auto label = o->status().value("label", ""); !labels.insert(label).second) same.insert(label);
    for (const auto& label : same)
        if (!same_labels.count(label)) log_warn("more than one output has the label \"" + label + "\": they look the same in NMOS and in a multiviewer");
    same_labels = same;
    NmosModel m;
    m.node_id = node.str();
    m.device_id = uuid_v5(node, "device").str();
    m.label = cfg.nmos_label;
    m.host = cfg.nmos_host_address;
    m.api_port = cfg.nmos_port;
    m.tags = cfg.nmos_tags;
    m.domain_id = domain_id;
    for (const auto& o : outputs) {
        const auto st = o->status();
        json flows = json::object();
        for (const auto& def : o->flow_definitions()) {
            auto f = json::parse(def);
            const auto id = f.at("id").get<std::string>();
            flows[id] = std::move(f);
        }
        const auto ids = o->ids();
        auto push = [&](const Uuid& sender, const Uuid& flow, const Uuid& source, const char* role, const char* format, const char* master) {
            NmosSenderState s;
            s.id = sender.str();
            s.master_enable = st.value(master, true);  // IS-05 /active follows the output, also after a restart
            s.flow_id = flow.str();
            s.source_id = source.str();
            s.label = st.value("label", "") + std::string(" ") + role;
            s.description = s.label;
            s.format = format;
            s.flow = flows.value(s.flow_id, json::object());
            s.index = o->index();
            m.senders.push_back(std::move(s));
        };
        push(ids.video_sender, ids.video_flow, ids.video_source, "Video", "urn:x-nmos:format:video", "master_video");
        push(ids.audio_sender, ids.audio_flow, ids.audio_source, "Audio", "urn:x-nmos:format:audio", "master_audio");
        if (st.value("anc", true)) push(ids.data_sender, ids.data_flow, ids.data_source, "Data", "urn:x-nmos:format:data", "master_data");
        if (st.value("key_mode", "off") == "fill_key")
            push(ids.key_sender, ids.key_flow, ids.key_source, "Key", "urn:x-nmos:format:video", "master_key");
    }
    nmos.update(m);
}

json App::Impl::metrics() const {
    std::ostringstream os;
    os << "# HELP mxl_test_player_output_state Transport state 0=stop 1=play 2=pause\n";
    os << "# TYPE mxl_test_player_output_state gauge\n";
    os << "# TYPE mxl_test_player_grains_written_total counter\n";
    os << "# TYPE mxl_test_player_underruns_total counter\n";
    os << "# TYPE mxl_test_player_loops_total counter\n";
    os << "# TYPE mxl_test_player_decode_ahead_frames gauge\n";
    os << "# TYPE mxl_test_player_stream_missed_total counter\n";
    os << "# TYPE mxl_test_player_ram_clip_bytes gauge\n";
    os << "# TYPE mxl_test_player_library_items gauge\n";
    os << "# TYPE mxl_test_player_library_bytes gauge\n";
    os << "# TYPE mxl_test_player_upload_bytes_total counter\n";
    os << "# TYPE mxl_test_player_conversion_jobs gauge\n";
    std::uint64_t uploads = 0;
    for (auto& o : outputs) {
        const auto st = o->status();
        const std::string tr = st.value("transport", "stop");
        const int state = tr == "play" ? 1 : tr == "pause" ? 2 : 0;
        const int idx = o->index();
        os << "mxl_test_player_output_state{output=\"" << idx << "\"} " << state << "\n";
        os << "mxl_test_player_grains_written_total{output=\"" << idx << "\"} " << o->grains() << "\n";
        os << "mxl_test_player_underruns_total{output=\"" << idx << "\"} " << o->underruns() << "\n";
        os << "mxl_test_player_loops_total{output=\"" << idx << "\"} " << o->loops_done() << "\n";
        os << "mxl_test_player_decode_ahead_frames{output=\"" << idx << "\"} " << o->ahead() << "\n";
        os << "mxl_test_player_stream_missed_total{output=\"" << idx << "\"} " << o->stream_missed() << "\n";
        os << "mxl_test_player_ram_clip_bytes{output=\"" << idx << "\"} " << o->ram_bytes() << "\n";
        os << "mxl_test_player_source_info{output=\"" << idx << "\",source=\"" << st["source"].value("type", "") << "\",item=\""
           << st.value("item", "") << "\"} 1\n";
    }
    os << "# TYPE mxl_test_player_ram_budget_used_bytes gauge\nmxl_test_player_ram_budget_used_bytes " << library.ram_used() << "\n";
    int queued = 0, running = 0, failed = 0, done = 0;
    for (const auto& j : library.jobs()) {
        if (j.state == "queued") ++queued;
        else if (j.state == "running") ++running;
        else if (j.state == "failed") ++failed;
        else ++done;
    }
    os << "mxl_test_player_conversion_jobs{state=\"queued\"} " << queued << "\n";
    os << "mxl_test_player_conversion_jobs{state=\"running\"} " << running << "\n";
    os << "mxl_test_player_conversion_jobs{state=\"failed\"} " << failed << "\n";
    os << "mxl_test_player_conversion_jobs{state=\"done\"} " << done << "\n";
    os << "mxl_test_player_library_items " << library.item_count() << "\n";
    os << "mxl_test_player_library_bytes " << library.total_bytes() << "\n";
    os << "mxl_test_player_upload_bytes_total " << uploads << "\n";
    return json();  // placeholder, real text returned by handle
}

std::string App::Impl::not_ready_reason() const {
    for (const auto& o : outputs)
        if (!o->flows_ready()) return "the flows of output " + std::to_string(o->index() + 1) + " do not exist";
    if (nmos.registry_configured() && !nmos.was_registered()) return "not registered at the NMOS registry yet";
    return {};
}

// The writer of an output goes round for every grain, whatever the output plays: when it stands
// still for 10 s only a restart helps. It never waits for the registry, the library volume or a client.
std::string App::Impl::stalled_thread() const {
    for (const auto& o : outputs)
        if (const double s = o->writer_stalled_s(); s >= 10)
            return "the writer thread of output " + std::to_string(o->index() + 1) + " has not moved for " + std::to_string(static_cast<int>(s)) + " s";
    return {};
}

void App::Impl::handle(const HttpRequest& req, HttpResponse& res) {
    if (widget_path(req.path)) {
        // The widget page is the UI's index.html; main.js mounts the widget for /widget/ paths.
        std::ifstream in(fs::path(web_root) / "index.html", std::ios::binary);
        std::string page(std::istreambuf_iterator<char>(in), {});
        widget_response(cfg, req, page.empty() ? "<!doctype html><title>mxl-test-player</title><p>The web UI was not found.</p>" : page, res);
        return;
    }
    if (req.method == "OPTIONS") {
        res.status = 204;
        return;
    }
    auto text = [&](const json& j, int status = 200) {
        res.status = status;
        res.set_text(j.dump());
    };
    const auto& path = req.path;
    if (path == "/livez") {
        const auto stuck = stalled_thread();
        if (const bool now = !stuck.empty(); stalled.exchange(now) != now) {
            if (now) log_error("livez: " + stuck);
            else log_info("livez: all writer threads run again");
        }
        res.status = stuck.empty() ? 200 : 503;
        res.set_text(stuck.empty() ? "ok\n" : stuck + "\n", "text/plain");
        return;
    }
    if (path == "/readyz") {
        // A registry that is lost later does not change the code: the player goes on playing.
        const auto reason = not_ready_reason();
        json body{{"status", reason.empty() ? "ok" : "not ready"}, {"nmos_registered", nmos.registered()}, {"timing_trusted", timing_trusted()}};
        if (!reason.empty()) body["reason"] = reason;
        text(body, reason.empty() ? 200 : 503);
        return;
    }
    if (path == "/statusz") {
        json outs = json::array();
        for (auto& o : outputs) outs.push_back(o->status());
        text(json{{"ok", true}, {"outputs", outs}, {"domain", cfg.mxl_domain_dir}});
        return;
    }
    if (path == "/metrics") {
        std::ostringstream os;
        os.precision(15);
        os << "# HELP mxl_test_player_grains_written_total Grains committed\n# TYPE mxl_test_player_grains_written_total counter\n";
        os << "# TYPE mxl_test_player_underruns_total counter\n# TYPE mxl_test_player_loops_total counter\n";
        os << "# TYPE mxl_test_player_output_state gauge\n# TYPE mxl_test_player_decode_ahead_frames gauge\n";
        os << "# TYPE mxl_test_player_stream_missed_total counter\n";
        os << "# TYPE mxl_test_player_ram_clip_bytes gauge\n# TYPE mxl_test_player_library_items gauge\n";
        os << "# TYPE mxl_test_player_library_bytes gauge\n# TYPE mxl_test_player_upload_bytes_total counter\n";
        os << "# TYPE mxl_test_player_conversion_jobs gauge\n# TYPE mxl_test_player_source_info gauge\n";
        os << "# TYPE mxl_test_player_conversion_duration_seconds histogram\n";
        os << "# HELP mxl_test_player_sender_enabled 0 while the sender is off (IS-05 master_enable): its flow is not in the domain\n";
        os << "# TYPE mxl_test_player_sender_enabled gauge\n";
        for (auto& o : outputs) {
            const auto st = o->status();
            const std::string tr = st.value("transport", "stop");
            const int state = tr == "play" ? 1 : tr == "pause" ? 2 : 0;
            os << "mxl_test_player_output_state{output=\"" << o->index() << "\"} " << state << "\n";
            os << "mxl_test_player_grains_written_total{output=\"" << o->index() << "\"} " << o->grains() << "\n";
            os << "mxl_test_player_underruns_total{output=\"" << o->index() << "\"} " << o->underruns() << "\n";
            os << "mxl_test_player_loops_total{output=\"" << o->index() << "\"} " << o->loops_done() << "\n";
            os << "mxl_test_player_decode_ahead_frames{output=\"" << o->index() << "\"} " << o->ahead() << "\n";
            os << "mxl_test_player_stream_missed_total{output=\"" << o->index() << "\"} " << o->stream_missed() << "\n";
            os << "mxl_test_player_ram_clip_bytes{output=\"" << o->index() << "\"} " << o->ram_bytes() << "\n";
            os << "mxl_test_player_source_info{output=\"" << o->index() << "\",source=\"" << st["source"].value("type", "pattern") << "\"} 1\n";
            for (const std::string role : {"video", "audio", "data", "key"}) {
                if ((role == "data" && !st.value("anc", true)) || (role == "key" && st.value("key_mode", "off") != "fill_key")) continue;
                os << "mxl_test_player_sender_enabled{output=\"" << o->index() << "\",sender=\"" << role << "\"} " << st.value("master_" + role, true) << "\n";
            }
        }
        os << "# TYPE mxl_test_player_ram_budget_used_bytes gauge\nmxl_test_player_ram_budget_used_bytes " << library.ram_used() << "\n";
        int counts[4] = {};
        const char* names[] = {"queued", "running", "done", "failed"};
        for (const auto& j : library.jobs()) {
            int k = 2;
            if (j.state == "queued") k = 0;
            else if (j.state == "running") k = 1;
            else if (j.state == "failed") k = 3;
            counts[k]++;
        }
        const auto durations = library.conversion_durations();
        for (std::size_t k = 0; k < durations.bounds.size(); ++k)
            os << "mxl_test_player_conversion_duration_seconds_bucket{le=\"" << durations.bounds[k] << "\"} " << durations.counts[k] << "\n";
        os << "mxl_test_player_conversion_duration_seconds_bucket{le=\"+Inf\"} " << durations.count << "\n";
        os << "mxl_test_player_conversion_duration_seconds_sum " << durations.sum << "\n";
        os << "mxl_test_player_conversion_duration_seconds_count " << durations.count << "\n";
        for (int k = 0; k < 4; ++k) os << "mxl_test_player_conversion_jobs{state=\"" << names[k] << "\"} " << counts[k] << "\n";
        os << "mxl_test_player_library_items " << library.item_count() << "\n";
        os << "mxl_test_player_library_bytes " << library.total_bytes() << "\n";
        os << "mxl_test_player_upload_bytes_total " << upload_bytes << "\n";
        os << "# HELP mxl_test_player_nmos_registered 1 while the NMOS registry has this node\n# TYPE mxl_test_player_nmos_registered gauge\n";
        os << "mxl_test_player_nmos_registered " << nmos.registered() << "\n";
        os << "# HELP mxl_test_player_timing_trusted 1 when the host clock knows the TAI offset (37 s)\n# TYPE mxl_test_player_timing_trusted gauge\n";
        os << "mxl_test_player_timing_trusted " << timing_trusted() << "\n";
        os << "# TYPE mxl_test_player_build_info gauge\n";
        os << "mxl_test_player_build_info{version=\"" PLAYER_VERSION "\",mxl_revision=\"" PLAYER_MXL_REVISION "\"} 1\n";
        res.set_text(os.str(), "text/plain; version=0.0.4");
        return;
    }
    auto body_json = [&]() {
        if (req.body.empty()) return json::object();
        const std::string body(req.body.begin(), req.body.end());
        if (json_too_deep(body)) throw Error("more than 64 nested levels");
        return json::parse(body);
    };
    try {
        if (path == "/api/v1/config/export" && req.method == "GET") {
            text(json{{"version", 1},
                      {"note", "No secrets are stored. Deployment settings (ports, registry, seed) are informational and are not applied by import."},
                      {"deployment",
                       json{{"format", cfg.format.name},
                            {"audio_channels", cfg.audio_channels},
                            {"outputs_count", cfg.outputs},
                            {"nmos_label", cfg.nmos_label},
                            {"nmos_seed", cfg.nmos_seed},
                            {"nmos_host_address", cfg.nmos_host_address}}},
                      {"state", saved_state()}});
            return;
        }
        if (path == "/api/v1/config/import" && req.method == "POST") {
            auto doc = body_json();
            json state = doc.contains("state") ? doc.at("state") : doc;
            check_state(state);
            check_words(state);
            for (const char* key : {"presets", "playlists"})
                for (const auto& e : state.value(key, json::array()))
                    if (has_bad_id(e)) throw Error("an id in " + std::string(key) + " is not text");
            if (!state.contains("outputs") && !state.contains("presets") && !state.contains("playlists")) throw Error("no outputs, presets or playlists in it");
            apply_state(state, req.client + " (import)");
            refresh_nmos();
            save_state();
            text(json{{"ok", true}});
            return;
        }
        if (path == "/api/v1/info" && req.method == "GET") {
            text(json{{"version", PLAYER_VERSION},
                      {"mxl_revision", PLAYER_MXL_REVISION},
                      {"label", cfg.nmos_label},
                      {"format", cfg.format.name},
                      {"outputs", cfg.outputs},
                      {"audio_channels", cfg.audio_channels}});
            return;
        }
        if (path == "/api/v1/config" && req.method == "GET") {
            // Every setting with its effective value and origin (environment, file, argument, default).
            json settings = json::array();
            for (const auto& s : cfg.settings) settings.push_back(json{{"key", s.key}, {"value", s.value}, {"source", s.source}});
            text(json{{"format", cfg.format.name},
                      {"outputs", cfg.outputs},
                      {"audio_channels", cfg.audio_channels},
                      {"library_dir", cfg.library_dir},
                      {"web_port", cfg.web_port},
                      {"nmos_port", cfg.nmos_port},
                      {"domain", cfg.mxl_domain_dir},
                      {"domain_id", domain_id},
                      {"settings", settings}});
            return;
        }
        if (path == "/api/v1/outputs" && req.method == "GET") {
            json arr = json::array();
            for (auto& o : outputs) arr.push_back(o->status());
            text(arr);
            return;
        }
        if (path.rfind("/api/v1/outputs/", 0) == 0) {
            auto rest = path.substr(std::string("/api/v1/outputs/").size());
            const auto slash = rest.find('/');
            const int index = std::stoi(slash == std::string::npos ? rest : rest.substr(0, slash));
            auto* o = out(index);
            if (!o) {
                text(json{{"error", "not found"}}, 404);
                return;
            }
            const std::string leaf = slash == std::string::npos ? "" : rest.substr(slash + 1);
            if (leaf.empty() && req.method == "GET") {
                text(o->status());
                return;
            }
            if (leaf.empty() && (req.method == "PATCH" || req.method == "PUT")) {
                o->patch(body_json(), req.client + " (web API)");
                refresh_nmos();
                save_state();
                text(o->status());
                return;
            }
            if (leaf == "transport" && req.method == "POST") {
                o->command(body_json().value("action", "play"));
                save_state();
                text(o->status());
                return;
            }
            if (leaf == "source" && (req.method == "PUT" || req.method == "POST")) {
                auto b = body_json();
                if (b.contains("preset")) {
                    const auto id = b["preset"].get<std::string>();
                    json found;
                    for (const auto& p : builtin_presets())
                        if (p["id"] == id) found = p;
                    {
                        std::lock_guard lock(lists_mu);
                        for (const auto& p : presets)
                            if (p.value("id", "") == id) found = p;
                    }
                    if (found.is_null()) {
                        text(json{{"error", "unknown preset"}}, 404);
                        return;
                    }
                    o->set_source(source_from_preset(found));
                } else {
                    o->set_source(source_from_json(b));
                }
                save_state();
                text(o->status());
                return;
            }
            if (leaf == "burnin" && (req.method == "PUT" || req.method == "PATCH")) {
                o->set_burnin(burnin_from_json(body_json()));
                save_state();
                text(o->status());
                return;
            }
            if (leaf == "seek" && req.method == "POST") {
                o->seek(body_json().value("frame", 0));
                text(o->status());
                return;
            }
            if (leaf == "thumbnail" || leaf == "thumbnail.jpg") {
                auto jpg = o->thumbnail();
                if (jpg.empty()) {
                    res.status = 204;
                    return;
                }
                res.status = 200;
                res.content_type = "image/jpeg";
                res.body = std::move(jpg);
                return;
            }
            if (leaf == "probe" && req.method == "GET") {
                const auto idx_s = query_get(req.query, "index");
                const auto st = o->status();
                const auto fmt = o->format();
                // Without ?index= the grain two grains back, which is written by now.
                const Rational gr = fmt.grain_rate();
                mxlRational rate{gr.num, gr.den};
                std::uint64_t index = idx_s.empty() ? mxlGetCurrentIndex(&rate) - 2 : std::strtoull(idx_s.c_str(), nullptr, 10);
                auto video = read_grain(mxl, st.value("video_flow_id", ""), index, fmt.width, fmt.interlaced() ? fmt.field_height() : fmt.height, 500);
                auto anc = read_grain(mxl, st.value("data_flow_id", ""), index, 0, 0, 200);
                Timecode tc;
                AtcKind kind = AtcKind::Ltc;
                std::string tc_s;
                // The probe head holds the grain's first min(grain size, 4096) bytes: the whole ANC grain.
                if (anc.ok && decode_anc_timecode(anc.head.data(), anc.head.size(), tc, kind)) tc_s = tc.format();
                text(json{{"ok", video.ok},
                          {"index", index},
                          {"y", video.y},
                          {"cb", video.cb},
                          {"cr", video.cr},
                          {"fnv", std::to_string(video.fnv)},
                          {"anc_ok", anc.ok},
                          {"anc_timecode", tc_s},
                          {"video_flow_id", st["video_flow_id"]}});
                return;
            }
            text(json{{"error", "not found"}}, 404);
            return;
        }
        if (path == "/api/v1/library" && req.method == "GET") {
            json arr = json::array();
            const auto q = query_get(req.query, "q");
            for (const auto& it : library.list()) {
                if (!q.empty() && it.name.find(q) == std::string::npos) {
                    bool tag = false;
                    for (const auto& t : it.tags)
                        if (t.find(q) != std::string::npos) tag = true;
                    if (!tag) continue;
                }
                arr.push_back(library.to_json(it));
            }
            text(arr);
            return;
        }
        if (path.rfind("/api/v1/library/", 0) == 0) {
            auto rest = path.substr(std::string("/api/v1/library/").size());
            const auto slash = rest.find('/');
            const auto id = slash == std::string::npos ? rest : rest.substr(0, slash);
            const auto leaf = slash == std::string::npos ? "" : rest.substr(slash + 1);
            if (!library.exists(id)) {
                text(json{{"error", "not found"}}, 404);
                return;
            }
            if (leaf.empty() && req.method == "GET") {
                text(library.to_json(library.get(id)));
                return;
            }
            if ((leaf == "thumbnail" || leaf == "thumbnail.jpg") && req.method == "GET") {
                std::ifstream in(fs::path(library.item_dir(id)) / "thumb.jpg", std::ios::binary);
                if (!in) {
                    res.status = 204;  // not converted yet
                    return;
                }
                res.body.assign(std::istreambuf_iterator<char>(in), {});
                res.content_type = "image/jpeg";
                res.status = 200;
                return;
            }
            if (leaf.empty() && req.method == "DELETE") {
                const auto on_air = [&]() -> std::string {
                    std::string users;
                    for (const auto& o : outputs)
                        if (o->on_air(id)) users += (users.empty() ? "" : ", ") + o->status().value("label", "");
                    return users.empty() ? "" : "the item is on air on " + users + ": play something else there first";
                };
                std::string err;
                if (!library.remove(id, err, on_air)) {
                    text(json{{"error", err}}, 409);
                    return;
                }
                text(json{{"ok", true}});
                return;
            }
            if (leaf.empty() && (req.method == "PATCH" || req.method == "PUT")) {
                auto b = body_json();
                std::vector<std::string> tags;
                if (b.contains("tags"))
                    for (const auto& t : b["tags"]) tags.push_back(t.get<std::string>());
                std::string err;
                auto cur = library.get(id);
                if (!b.contains("tags")) tags = cur.tags;
                if (!library.update_meta(id, b.value("name", ""), tags, err)) {
                    text(json{{"error", err}}, 400);
                    return;
                }
                text(library.to_json(library.get(id)));
                return;
            }
            if (leaf == "reconvert" && req.method == "POST") {
                std::string err;
                if (!library.reconvert(id, body_json(), cfg.format, err)) {
                    text(json{{"error", err}}, 400);
                    return;
                }
                text(json{{"ok", true}});
                return;
            }
        }
        if (path == "/api/v1/jobs" && req.method == "GET") {
            json arr = json::array();
            for (const auto& j : library.jobs()) {
                arr.push_back(json{{"id", j.id},
                                   {"item_id", j.item_id},
                                   {"format", j.format},
                                   {"state", j.state},
                                   {"progress", j.progress},
                                   {"error", j.error},
                                   {"duration_s", j.duration_s}});
            }
            text(arr);
            return;
        }
        if (path == "/api/v1/uploads" && req.method == "POST") {
            auto b = body_json();
            Upload u;
            {
                std::lock_guard lock(mu);
                u.id = uuid_v5(uuid_namespace_dns(), b.value("name", "upload") + std::to_string(upload_count++)).str();
            }
            // Only the file name: a path in it would write outside the library.
            u.name = fs::path(b.value("name", "upload.bin")).filename().string();
            if (u.name.empty() || u.name == "." || u.name == ".." || u.name.size() > 200) {
                text(json{{"error", "invalid file name"}}, 400);
                return;
            }
            u.size = b.value("size", std::uint64_t{0});
            u.options = b.value("options", json::object());
            if (u.size > cfg.upload_limit_bytes) {
                text(json{{"error", "file exceeds upload limit"}}, 413);
                return;
            }
            fs::create_directories(fs::path(cfg.library_dir) / "_uploads" / u.id);
            {
                std::lock_guard lock(mu);
                uploads[u.id] = u;
            }
            text(json{{"id", u.id}, {"chunk_size", 8 * 1024 * 1024}}, 201);
            return;
        }
        if (path.rfind("/api/v1/uploads/", 0) == 0) {
            auto rest = path.substr(std::string("/api/v1/uploads/").size());
            const auto slash = rest.find('/');
            const auto id = slash == std::string::npos ? rest : rest.substr(0, slash);
            std::unique_lock lock(mu);
            auto it = uploads.find(id);
            if (it == uploads.end()) {
                text(json{{"error", "unknown upload"}}, 404);
                return;
            }
            if (rest.find("/chunks/") != std::string::npos && req.method == "PUT") {
                const auto num = std::stoi(rest.substr(rest.rfind('/') + 1));
                auto dest = fs::path(cfg.library_dir) / "_uploads" / id / ("chunk-" + std::to_string(num));
                std::uint64_t total = req.body.size();
                std::error_code ec;
                for (const auto& [n, file] : it->second.chunks)
                    if (n != num) total += fs::file_size(file, ec);
                if (total > (it->second.size > 0 ? it->second.size : cfg.upload_limit_bytes)) {
                    text(json{{"error", "more bytes than announced"}}, 413);
                    return;
                }
                std::ofstream out(dest, std::ios::binary);
                out.write(reinterpret_cast<const char*>(req.body.data()), static_cast<std::streamsize>(req.body.size()));
                out.close();
                if (!out) {
                    it->second.chunks.erase(num);
                    fs::remove(dest, ec);
                    text(json{{"error", "chunk not written, is the library volume full?"}}, 507);
                    return;
                }
                it->second.chunks[num] = dest;
                upload_bytes += req.body.size();
                text(json{{"ok", true}, {"chunk", num}, {"bytes", req.body.size()}});
                return;
            }
            if (rest.size() >= id.size() + 9 && rest.find("/complete") != std::string::npos && req.method == "POST") {
                auto assembled = fs::path(cfg.library_dir) / "_uploads" / id / ("file-" + it->second.name);
                {
                    std::ofstream out(assembled, std::ios::binary);
                    for (const auto& ch : it->second.chunks) {
                        std::ifstream in(ch.second, std::ios::binary);
                        out << in.rdbuf();
                    }
                    out.close();
                    std::error_code ec;
                    if (!out) {
                        fs::remove(assembled, ec);
                        text(json{{"error", "file not written, is the library volume full?"}}, 507);
                        return;
                    }
                    if (it->second.size > 0 && fs::file_size(assembled, ec) != it->second.size) {
                        fs::remove(assembled, ec);
                        text(json{{"error", "upload incomplete"}}, 400);
                        return;
                    }
                }
                auto opts = it->second.options;
                auto name = it->second.name;
                uploads.erase(it);
                lock.unlock();
                auto item = library.ingest_file(assembled.string(), name, opts, cfg.format);
                std::error_code ec;
                fs::remove_all(fs::path(cfg.library_dir) / "_uploads" / id, ec);
                text(library.to_json(item), 201);
                return;
            }
            json received = json::array();
            for (const auto& ch : it->second.chunks) received.push_back(ch.first);
            text(json{{"id", id}, {"received", received}, {"size", it->second.size}});
            return;
        }
        if (path == "/api/v1/presets" && req.method == "GET") {
            json arr = builtin_presets();
            std::lock_guard lock(lists_mu);
            for (const auto& p : presets) arr.push_back(p);
            text(arr);
            return;
        }
        if (path == "/api/v1/presets" && req.method == "POST") {
            auto b = body_json();
            if (has_bad_id(b)) throw Error("id is not text");
            if (!b.contains("id")) b["id"] = uuid_v5(node, b.value("name", "preset")).str();
            b["builtin"] = false;
            {
                std::lock_guard lock(lists_mu);
                presets.push_back(b);
            }
            save_state();
            text(b, 201);
            return;
        }
        if (path.rfind("/api/v1/presets/", 0) == 0 && req.method == "DELETE") {
            const auto id = path.substr(std::string("/api/v1/presets/").size());
            {
                std::lock_guard lock(lists_mu);
                std::erase_if(presets, [&](const json& p) { return p.value("id", "") == id; });
            }
            save_state();
            text(json{{"ok", true}});
            return;
        }
        if (path == "/api/v1/playlists" && req.method == "GET") {
            std::lock_guard lock(lists_mu);
            text(playlists);
            return;
        }
        if (path == "/api/v1/playlists" && req.method == "POST") {
            auto b = body_json();
            if (has_bad_id(b)) throw Error("id is not text");
            {
                std::lock_guard lock(lists_mu);
                if (!b.contains("id")) b["id"] = uuid_v5(node, std::to_string(playlists.size()) + b.value("name", "pl")).str();
                playlists.push_back(b);
            }
            save_state();
            text(b, 201);
            return;
        }
        if (path.rfind("/api/v1/playlists/", 0) == 0) {
            const auto id = path.substr(std::string("/api/v1/playlists/").size());
            const bool change = req.method == "PUT" || req.method == "PATCH";
            auto b = change ? body_json() : json();
            std::unique_lock lock(lists_mu);
            for (auto it = playlists.begin(); it != playlists.end(); ++it) {
                if (it->value("id", "") != id) continue;
                if (req.method == "DELETE") {
                    playlists.erase(it);
                    lock.unlock();
                    save_state();
                    text(json{{"ok", true}});
                    return;
                }
                if (change) {
                    b["id"] = id;
                    *it = b;
                    lock.unlock();
                    save_state();
                    text(b);
                    return;
                }
                text(*it);
                return;
            }
            text(json{{"error", "not found"}}, 404);
            return;
        }
        if (path == "/api/v1/nmos" && req.method == "GET") {
            text(json{{"node_id", node.str()},
                      {"device_id", uuid_v5(node, "device").str()},
                      {"label", cfg.nmos_label},
                      {"host_address", cfg.nmos_host_address},
                      {"registered", nmos.registered()},
                      {"query", cfg.nmos_query_address},
                      {"query_port", cfg.nmos_query_port},
                      {"registry", cfg.nmos_registry_address},
                      {"registry_port", cfg.nmos_registry_port},
                      {"port", cfg.nmos_port},
                      {"dns_sd", cfg.nmos_dns_sd},
                      {"domain_id", domain_id}});
            return;
        }
    } catch (const std::exception& ex) {
        text(json{{"error", ex.what()}}, 400);
        return;
    }
    // Static UI.
    if (req.method == "GET") {
        std::string rel = path == "/" ? "/index.html" : path;
        if (rel.find("..") != std::string::npos) {
            text(json{{"error", "bad path"}}, 400);
            return;
        }
        // relative_path(): "//etc/passwd" would replace the web root by an absolute path.
        fs::path file = fs::path(web_root) / fs::path(rel).relative_path();
        if (fs::is_directory(file)) file /= "index.html";
        if (!fs::exists(file)) file = fs::path(web_root) / "index.html";
        if (fs::exists(file) && fs::is_regular_file(file)) {
            std::ifstream in(file, std::ios::binary);
            res.body.assign(std::istreambuf_iterator<char>(in), {});
            res.content_type = mime_of(file.string());
            res.status = 200;
            return;
        }
    }
    text(json{{"error", "not found"}}, 404);
}

App::App(Config cfg) : impl_(new Impl(std::move(cfg))) {
    impl_->node = node_id_from_seed(impl_->cfg.nmos_seed);
    impl_->domain_id = impl_->cfg.mxl_domain_id.empty() ? domain_id_from_seed(impl_->cfg.nmos_seed).str() : impl_->cfg.mxl_domain_id;
    if (impl_->cfg.font_dir.empty()) {
        if (fs::exists("assets/fonts/DejaVuSans.ttf")) impl_->cfg.font_dir = "assets/fonts";
        else if (fs::exists("/usr/local/share/mxl-test-player/fonts/DejaVuSans.ttf"))
            impl_->cfg.font_dir = "/usr/local/share/mxl-test-player/fonts";
        else impl_->cfg.font_dir = "assets/fonts";
    }
    impl_->web_root = find_web_root(impl_->cfg);
    impl_->mxl.open(impl_->cfg.mxl_domain_dir, impl_->domain_id, impl_->cfg.history_duration_ns, !impl_->cfg.mxl_domain_id.empty());
    impl_->domain_id = impl_->mxl.domain_id();
    for (int i = 0; i < impl_->cfg.outputs; ++i) {
        auto o = std::make_unique<Output>(i, impl_->cfg.output_configs[static_cast<std::size_t>(i)], impl_->cfg.format, impl_->mxl, impl_->library,
                                          impl_->node, impl_->cfg.font_dir, impl_->cfg.ram_clip_max_s,
                                          impl_->cfg.preroll_frames);
        impl_->outputs.push_back(std::move(o));
    }
    impl_->load_state();
    for (auto& o : impl_->outputs) {
        // Only now: a half restored state must not replace the saved one.
        o->on_change = [this] { impl_->save_state(); };
        o->start();
    }
    impl_->library.on_change = [this] {
        for (auto& o : impl_->outputs) o->library_changed();
    };
    impl_->library.start();
    impl_->nmos.on_master = [this](const std::string& id, bool en, const std::string& client) {
        for (auto& o : impl_->outputs) o->set_master(id, en, client + " (IS-05)");
        impl_->refresh_nmos();
        impl_->save_state();  // the enable flags come back after a restart
    };
    impl_->refresh_nmos();
    impl_->nmos.start(impl_->cfg.nmos_registry_address, impl_->cfg.nmos_registry_port, impl_->cfg.nmos_query_address,
                      impl_->cfg.nmos_query_port);
    impl_->nmos_http.start(impl_->cfg.nmos_port, [this](const HttpRequest& rq, HttpResponse& rs) { impl_->nmos.handle(rq, rs); }, true);
    impl_->web.start(impl_->cfg.web_port, [this](const HttpRequest& rq, HttpResponse& rs) { impl_->handle(rq, rs); });
    impl_->meter_thread = std::thread([this] {
        while (!impl_->stop) {
            json outs = json::array();
            for (auto& o : impl_->outputs) {
                json m = json::array();
                for (float p : o->meters()) m.push_back(p);
                outs.push_back(json{{"index", o->index()}, {"peaks", m}, {"status", o->status()}});
            }
            json jobs = json::array();
            for (const auto& j : impl_->library.jobs()) jobs.push_back(json{{"id", j.id}, {"state", j.state}, {"progress", j.progress}, {"item_id", j.item_id}});
            impl_->web.broadcast_text(json{{"type", "tick"}, {"outputs", outs}, {"jobs", jobs}}.dump());
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    if (!timing_trusted())
        log_error("the host's TAI offset is " + std::to_string(host_tai_offset()) + " s, not 37: grain times are wrong, check the time service");
    log_info("web :" + std::to_string(impl_->cfg.web_port) + " nmos :" + std::to_string(impl_->cfg.nmos_port));
}

void App::Impl::shutdown_now() {
    if (shut.exchange(true)) return;
    const int timeout_s = std::max(1, cfg.shutdown_timeout_s);
    std::thread([timeout_s] {
        std::this_thread::sleep_for(std::chrono::seconds(timeout_s));
        _exit(143);
    }).detach();
    stop = true;
    stop_children();
    if (meter_thread.joinable()) meter_thread.join();
    web.stop();
    nmos_http.stop();
    library.stop();
    library.purge_uploads();
    for (auto& o : outputs) o->join();
    save_state();
    nmos.deregister();
    const bool cleanup = cfg.mxl_cleanup_on_exit;
    mxl.close();
    if (cleanup) mxl.remove_own_domain();
}

App::~App() {
    if (!impl_) return;
    impl_->shutdown_now();
    delete impl_;
    impl_ = nullptr;
}

int App::run() {
    while (!impl_->stop) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    impl_->shutdown_now();
    return impl_->code;
}

void App::request_stop(int code) {
    impl_->code = code;
    impl_->stop = true;
}

}  // namespace mtp
