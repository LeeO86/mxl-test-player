#include "mxl_io.hpp"

#include "util.hpp"
#include "v210.hpp"

#include <mxl/flow.h>
#include <mxl/mxl.h>
#include <mxl/time.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <unistd.h>

namespace mtp {
namespace {

std::string json_escape(std::string s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o.push_back('\\');
        if (c == '\n') {
            o += "\\n";
            continue;
        }
        o.push_back(c);
    }
    return o;
}

std::string safe_group(std::string label) {
    for (char& c : label)
        if (c == ':') c = ' ';
    if (label.empty()) label = "Output";
    return label;
}

// True while a process has a flow of the domain open for writing: MXL writers hold a shared lock on
// the flow's data file, readers none (mxlGarbageCollectFlows looks at the same lock).
bool has_active_writer(const std::string& domain_dir) {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(domain_dir, ec)) {
        if (entry.path().extension() != ".mxl-flow") continue;
        const int fd = ::open((entry.path() / "data").c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        const bool active = ::flock(fd, LOCK_EX | LOCK_NB) != 0;
        ::close(fd);
        if (active) return true;
    }
    return false;
}

}  // namespace

std::string ensure_output_domain(const std::string& domain_dir, const std::string& domain_id, std::uint64_t history_duration_ns,
                                 bool id_required) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(domain_dir, ec);
    if (ec) throw Error("cannot create MXL domain " + domain_dir + ": " + ec.message());
    const auto def_path = fs::path(domain_dir) / "domain_def.json";
    std::string id = domain_id;
    if (fs::exists(def_path)) {
        std::ifstream in(def_path);
        nlohmann::json existing;
        try {
            in >> existing;
        } catch (const std::exception& ex) {
            throw ConfigError(std::string("existing domain_def.json is not JSON: ") + ex.what());
        }
        id = existing.value("id", "");
        if (id.empty()) throw ConfigError("domain_def.json in " + domain_dir + " has no id");
        if (!same_uuid(id, domain_id)) {
            if (id_required)
                throw ConfigError("MXL_OUTPUT_DOMAIN_ID is " + domain_id + ", but domain_def.json in " + domain_dir + " has id " + id +
                                  ": this domain belongs to someone else, nothing was written");
            log_error("domain_id_mismatch: domain_def.json in " + domain_dir + " has id " + id + ", not " + domain_id +
                      "; keeping the existing id");
        }
    } else {
        std::ofstream out(def_path);
        // BCP-007-03 requires id, label, description and tags.
        out << nlohmann::json{{"id", domain_id},
                              {"label", "MXL Test Player"},
                              {"description", "Output domain of mxl-test-player"},
                              {"tags", nlohmann::json::object()}}
                   .dump(2)
            << "\n";
        if (!out) throw Error("cannot write " + def_path.string());
    }
    const auto opt_path = fs::path(domain_dir) / "options.json";
    if (!fs::exists(opt_path)) {
        std::ofstream out(opt_path);
        out << nlohmann::json{{"urn:x-mxl:option:history_duration/v1.0", history_duration_ns}}.dump(2) << "\n";
        if (!out) throw Error("cannot write " + opt_path.string());
    }
    return id;
}

MxlSession::~MxlSession() { close(); }

void MxlSession::open(const std::string& domain_dir, const std::string& domain_id, std::uint64_t history_duration_ns, bool id_required) {
    close();
    domain_ = domain_dir;
    history_duration_ns_ = history_duration_ns;
    wanted_id_ = domain_id;
    domain_id_ = ensure_output_domain(domain_, domain_id, history_duration_ns, id_required);
    instance_ = mxlCreateInstance(domain_.c_str(), nullptr);
    if (!instance_) throw Error("mxlCreateInstance failed for " + domain_);
    if (own_domain()) mxlGarbageCollectFlows(static_cast<mxlInstance>(instance_));
    bool tmp = false;
    if (mxlIsTmpFs(domain_.c_str(), &tmp) == MXL_STATUS_OK && !tmp) {
        log_warn("MXL domain is not on a tmpfs: " + domain_);
    }
    log_info("MXL domain " + domain_ + " id " + domain_id_);
}

void MxlSession::close() {
    if (instance_) {
        mxlDestroyInstance(static_cast<mxlInstance>(instance_));
        instance_ = nullptr;
    }
}

void MxlSession::restore_domain() {
    std::lock_guard lock(restore_mu_);
    if (std::filesystem::exists(std::filesystem::path(domain_) / "domain_def.json")) return;
    ensure_output_domain(domain_, domain_id_, history_duration_ns_);
    log_warn("MXL domain " + domain_ + " was removed from outside: created again");
}

bool remove_domain(const std::string& dir) {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        const auto name = entry.path().filename().string();
        if (name.ends_with(".mxl-flow") || name.starts_with(".mxl-tmp-") || name == "options.json" || name == "domain_def.json")
            std::filesystem::remove_all(entry.path(), ec);
    }
    return ::rmdir(dir.c_str()) == 0;
}

void MxlSession::remove_own_domain() {
    if (domain_.empty()) return;
    const auto name = std::filesystem::path(domain_).filename().string();
    if (name.empty() || name == "mxl" || name == "." || name == "..") {
        log_error("refusing to remove MXL path " + domain_);
        return;
    }
    std::error_code ec;
    if (!std::filesystem::exists(domain_, ec)) return;
    // Read again now: the directory may belong to someone else since the start.
    const auto id = nlohmann::json::parse(std::ifstream(std::filesystem::path(domain_) / "domain_def.json"), nullptr, false);
    if (!id.is_object() || !id.contains("id") || !id.at("id").is_string() || !same_uuid(id.at("id").get<std::string>(), wanted_id_)) {
        log_warn("MXL domain " + domain_ + " does not have the player's own id: not removed");
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator(domain_, ec)) {
        if (!std::filesystem::exists(entry.path() / "domain_def.json", ec)) continue;
        log_error("MXL domain " + domain_ + " contains another domain (" + entry.path().filename().string() + "): not removed");
        return;
    }
    // Our own writers are closed: this is another player with the same settings, started before this
    // one ended (a rolling update).
    if (has_active_writer(domain_)) {
        log_warn("domain_cleanup_skipped: another process writes a flow in " + domain_);
        return;
    }
    if (remove_domain(domain_)) log_info("removed own MXL domain " + domain_);
    else log_warn("MXL domain directory " + domain_ + " kept: " + std::strerror(errno));
    domain_.clear();
}

struct MxlFlow::OpenGrain {
    mxlGrainInfo info{};
    bool open = false;
};

MxlFlow::MxlFlow() = default;

MxlFlow::~MxlFlow() {
    if (writer_) log_warn("MxlFlow destroyed while open");
}

std::uint8_t* MxlFlow::open_grain(std::uint64_t index, std::size_t& size) {
    size = 0;
    if (!writer_) return nullptr;
    if (!open_) open_ = std::make_unique<OpenGrain>();
    std::uint8_t* payload = nullptr;
    open_->info = mxlGrainInfo{};
    const auto st = mxlFlowWriterOpenGrain(static_cast<mxlFlowWriter>(writer_), index, &open_->info, &payload);
    if (st != MXL_STATUS_OK || !payload) return nullptr;
    open_->open = true;
    size = open_->info.grainSize;
    return payload;
}

bool MxlFlow::commit_grain() {
    if (!writer_ || !open_ || !open_->open) return false;
    open_->open = false;
    open_->info.flags = 0;
    open_->info.validSlices = open_->info.totalSlices;
    return mxlFlowWriterCommitGrain(static_cast<mxlFlowWriter>(writer_), &open_->info) == MXL_STATUS_OK;
}

// The first touch of the memory of a new flow is slow: the kernel clears every page then. One 2160p
// grain has 22 MB, too much to add to the time of a grain, so it happens here, before the writer
// gets the flow. A kernel without this call (before 5.14) refuses it; then the first grains pay.
static void touch_grains(mxlFlowWriter writer, std::uint32_t count) {
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    for (std::uint32_t i = 0; i < count; ++i) {
        mxlGrainInfo info{};
        std::uint8_t* payload = nullptr;
        if (mxlFlowWriterOpenGrain(writer, i, &info, &payload) != MXL_STATUS_OK) return;
        const auto start = reinterpret_cast<std::uintptr_t>(payload) / page * page;
        const auto end = reinterpret_cast<std::uintptr_t>(payload) + info.grainSize;
        madvise(reinterpret_cast<void*>(start), end - start, MADV_POPULATE_WRITE);
        mxlFlowWriterCancelGrain(writer);
    }
}

void MxlFlow::open(MxlSession& session, const std::string& flow_json, std::uint32_t max_commit) {
    if (writer_) close(session);
    // Pull the id out of the JSON without a full parser: "id": "uuid"
    const auto key = flow_json.find("\"id\"");
    const auto q1 = flow_json.find('"', key + 4);
    const auto q2 = flow_json.find('"', q1 + 1);
    if (q1 == std::string::npos || q2 == std::string::npos) throw Error("flow json missing id");
    id_ = flow_json.substr(q1 + 1, q2 - q1 - 1);
    mxlFlowWriter w = nullptr;
    bool created = false;
    mxlFlowConfigInfo config{};
    const auto options = "{\"maxCommitBatchSizeHint\":" + std::to_string(max_commit) + "}";
    const auto st = mxlCreateFlowWriter(static_cast<mxlInstance>(session.instance()), flow_json.c_str(),
                                       max_commit > 0 ? options.c_str() : nullptr, &w, &config, &created);
    if (st != MXL_STATUS_OK || !w) throw Error("mxlCreateFlowWriter failed status " + std::to_string(static_cast<int>(st)) + " id " + id_);
    if (created && config.common.format == MXL_DATA_FORMAT_VIDEO) touch_grains(w, config.discrete.grainCount);
    writer_ = w;
    data_path_ = session.domain_dir() + "/" + id_ + ".mxl-flow/data";
    log_info(std::string(created ? "created" : "opened") + " flow " + id_);
}

bool MxlFlow::present() const {
    std::error_code ec;
    // An error other than "not there" is no reason to open the flow again.
    return writer_ && (std::filesystem::exists(data_path_, ec) || ec);
}

void MxlFlow::close(MxlSession& session) {
    if (!writer_) return;
    mxlReleaseFlowWriter(static_cast<mxlInstance>(session.instance()), static_cast<mxlFlowWriter>(writer_));
    writer_ = nullptr;
}

bool MxlFlow::write_video(std::uint64_t index, const std::uint8_t* data, std::size_t size) { return write_data(index, data, size); }

bool MxlFlow::write_data(std::uint64_t index, const std::uint8_t* data, std::size_t size) {
    if (!writer_ || !data) return false;
    mxlGrainInfo info{};
    std::uint8_t* payload = nullptr;
    auto st = mxlFlowWriterOpenGrain(static_cast<mxlFlowWriter>(writer_), index, &info, &payload);
    if (st != MXL_STATUS_OK || !payload) return false;
    const std::size_t n = std::min(size, static_cast<std::size_t>(info.grainSize));
    std::memcpy(payload, data, n);
    if (n < info.grainSize) std::memset(payload + n, 0, info.grainSize - n);
    info.flags = 0;
    info.validSlices = info.totalSlices;
    st = mxlFlowWriterCommitGrain(static_cast<mxlFlowWriter>(writer_), &info);
    return st == MXL_STATUS_OK;
}

bool MxlFlow::write_audio(std::uint64_t first_sample, const float* planar, int channels, int count) {
    if (!writer_ || !planar || count <= 0 || channels <= 0) return false;
    mxlMutableWrappedMultiBufferSlice slices{};
    // MXL takes the index after the last sample. With the first one the blocks overlapped whenever
    // a grain has one sample more than the one before (59.94, 29.97), and MXL refused them.
    auto st = mxlFlowWriterOpenSamples(static_cast<mxlFlowWriter>(writer_), first_sample + static_cast<std::uint64_t>(count),
                                       static_cast<std::size_t>(count), &slices);
    if (st != MXL_STATUS_OK) return false;
    const int nch = static_cast<int>(slices.count);
    const auto stride = slices.stride;
    const int use = std::min(channels, nch);
    for (int c = 0; c < use; ++c) {
        const float* src = planar + static_cast<std::size_t>(c) * static_cast<std::size_t>(count);
        int left = count;
        for (int frag = 0; frag < 2 && left > 0; ++frag) {
            auto& fr = slices.base.fragments[frag];
            if (!fr.pointer || fr.size == 0) continue;
            auto* dst = reinterpret_cast<float*>(static_cast<std::uint8_t*>(fr.pointer) + static_cast<std::size_t>(c) * stride);
            const int n = std::min(left, static_cast<int>(fr.size / sizeof(float)));
            std::memcpy(dst, src, static_cast<std::size_t>(n) * sizeof(float));
            src += n;
            left -= n;
        }
    }
    st = mxlFlowWriterCommitSamples(static_cast<mxlFlowWriter>(writer_));
    return st == MXL_STATUS_OK;
}

std::uint64_t MxlFlow::current_index(Rational rate) const {
    mxlRational r{rate.num, rate.den};
    return mxlGetCurrentIndex(&r);
}

std::string video_flow_json(const Uuid& id, const std::string& label, const std::string& group, const char* role, const VideoFormat& fmt,
                            bool v210a, const Uuid& source_id, const Uuid& device_id) {
    const std::string media = v210a ? "video/v210a" : "video/v210";
    const int cw = fmt.width / 2;
    std::string s = "{\n";
    s += "  \"id\": \"" + id.str() + "\",\n";
    s += "  \"label\": \"" + json_escape(label) + "\",\n";
    s += "  \"description\": \"" + json_escape(label) + "\",\n";
    s += "  \"format\": \"urn:x-nmos:format:video\",\n";
    s += "  \"media_type\": \"" + media + "\",\n";
    s += "  \"tags\": {\"urn:x-nmos:tag:grouphint/v1.0\": [\"" + json_escape(safe_group(group)) + ":" + role + "\"]},\n";
    s += "  \"grain_rate\": {\"numerator\": " + std::to_string(fmt.frame_rate.num) + ", \"denominator\": " +
         std::to_string(fmt.frame_rate.den) + "},\n";
    s += "  \"frame_width\": " + std::to_string(fmt.width) + ",\n";
    s += "  \"frame_height\": " + std::to_string(fmt.height) + ",\n";
    s += "  \"interlace_mode\": \"" + std::string(fmt.interlace_mode()) + "\",\n";
    s += "  \"colorspace\": \"BT709\",\n";
    s += "  \"source_id\": \"" + source_id.str() + "\",\n";
    s += "  \"device_id\": \"" + device_id.str() + "\",\n";
    s += "  \"parents\": [],\n";
    s += "  \"components\": [\n";
    s += "    {\"name\": \"Y\", \"width\": " + std::to_string(fmt.width) + ", \"height\": " + std::to_string(fmt.height) +
         ", \"bit_depth\": 10},\n";
    s += "    {\"name\": \"Cb\", \"width\": " + std::to_string(cw) + ", \"height\": " + std::to_string(fmt.height) + ", \"bit_depth\": 10},\n";
    s += "    {\"name\": \"Cr\", \"width\": " + std::to_string(cw) + ", \"height\": " + std::to_string(fmt.height) + ", \"bit_depth\": 10}\n";
    s += "  ]\n}\n";
    return s;
}

std::string audio_flow_json(const Uuid& id, const std::string& label, const std::string& group, int channels, const Uuid& source_id,
                            const Uuid& device_id) {
    std::string s = "{\n";
    s += "  \"id\": \"" + id.str() + "\",\n";
    s += "  \"label\": \"" + json_escape(label) + "\",\n";
    s += "  \"description\": \"" + json_escape(label) + "\",\n";
    s += "  \"format\": \"urn:x-nmos:format:audio\",\n";
    s += "  \"media_type\": \"audio/float32\",\n";
    s += "  \"tags\": {\"urn:x-nmos:tag:grouphint/v1.0\": [\"" + json_escape(safe_group(group)) + ":Audio\"]},\n";
    s += "  \"sample_rate\": {\"numerator\": 48000, \"denominator\": 1},\n";
    s += "  \"channel_count\": " + std::to_string(channels) + ",\n";
    s += "  \"bit_depth\": 32,\n";
    s += "  \"source_id\": \"" + source_id.str() + "\",\n";
    s += "  \"device_id\": \"" + device_id.str() + "\",\n";
    s += "  \"parents\": []\n}\n";
    return s;
}

std::string data_flow_json(const Uuid& id, const std::string& label, const std::string& group, const VideoFormat& fmt, const Uuid& source_id,
                           const Uuid& device_id) {
    std::string s = "{\n";
    s += "  \"id\": \"" + id.str() + "\",\n";
    s += "  \"label\": \"" + json_escape(label) + "\",\n";
    s += "  \"description\": \"" + json_escape(label) + "\",\n";
    s += "  \"format\": \"urn:x-nmos:format:data\",\n";
    s += "  \"media_type\": \"video/smpte291\",\n";
    s += "  \"tags\": {\"urn:x-nmos:tag:grouphint/v1.0\": [\"" + json_escape(safe_group(group)) + ":Data\"]},\n";
    // ANC of an interlaced format runs at the field rate (2x the frame rate), one grain per field
    // at the video field's index; the video flow declares the frame rate and MXL doubles it.
    const Rational gr = fmt.grain_rate();
    s += "  \"grain_rate\": {\"numerator\": " + std::to_string(gr.num) + ", \"denominator\": " + std::to_string(gr.den) + "},\n";
    s += "  \"source_id\": \"" + source_id.str() + "\",\n";
    s += "  \"device_id\": \"" + device_id.str() + "\",\n";
    s += "  \"parents\": []\n}\n";
    return s;
}

GrainProbe read_grain(MxlSession& session, const std::string& flow_id, std::uint64_t index, int width, int height, int timeout_ms) {
    GrainProbe probe;
    probe.index = index;
    mxlFlowReader reader = nullptr;
    auto st = mxlCreateFlowReader(static_cast<mxlInstance>(session.instance()), flow_id.c_str(), nullptr, &reader);
    if (st != MXL_STATUS_OK || !reader) return probe;
    mxlGrainInfo info{};
    std::uint8_t* payload = nullptr;
    st = mxlFlowReaderGetGrain(reader, index, static_cast<std::uint64_t>(timeout_ms) * 1000000ull, &info, &payload);
    if (st == MXL_STATUS_OK && payload && info.grainSize > 0) {
        probe.ok = true;
        const std::size_t n = std::min<std::size_t>(info.grainSize, 4096);
        probe.head.assign(payload, payload + n);
        probe.fnv = fnv1a64(payload, info.grainSize);
        if (width > 0 && height > 0 && info.grainSize >= v210_line_stride(width)) {
            std::vector<std::uint16_t> y(static_cast<std::size_t>(width));
            std::vector<std::uint16_t> cb(static_cast<std::size_t>(width / 2));
            std::vector<std::uint16_t> cr(static_cast<std::size_t>(width / 2));
            const int row = std::min(height - 1, height / 2);
            unpack_v210_line(payload + static_cast<std::size_t>(row) * v210_line_stride(width), width, y.data(), cb.data(), cr.data());
            const int x = width / 2;
            probe.y = y[static_cast<std::size_t>(x)];
            probe.cb = cb[static_cast<std::size_t>(x / 2)];
            probe.cr = cr[static_cast<std::size_t>(x / 2)];
        }
    }
    mxlReleaseFlowReader(static_cast<mxlInstance>(session.instance()), reader);
    return probe;
}

}  // namespace mtp
