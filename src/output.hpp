#pragma once

#include "config.hpp"
#include "decode.hpp"
#include "ids.hpp"
#include "media.hpp"
#include "mxl_io.hpp"
#include "playlist.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mtp {

struct SourceDesc {
    std::string type = "pattern";
    std::string pattern = "smpte_rp219";
    bool pluge = false;
    std::string audio = "sine";
    double frequency = 1000;
    double level_dbfs = -18;
    bool sync_beep = false;
    std::string item_id;
    std::string playlist_id;
    std::vector<PlaylistEntry> entries;
    bool alpha_item = false;  // the item has alpha (a still, an animation); set by set_source, not saved
};

class Output {
public:
    Output(int index, OutputConfig cfg, VideoFormat platform, MxlSession& mxl, Library& library, Uuid node, std::string font_dir,
           double ram_max_s, int preroll_frames = 25);
    ~Output();
    void start();
    void join();

    int index() const { return index_; }
    nlohmann::json status() const;
    nlohmann::json ids_json() const;
    void command(const std::string& action);
    void set_source(const SourceDesc& src);
    void set_burnin(const BurnInConfig& b);
    void patch(const nlohmann::json& body, const std::string& client = "saved state");
    void seek(std::int64_t frame);
    // The output shows the library item: its source or an entry of its playlist (not while it is
    // stopped), or a moving box, which a stopped output shows too.
    bool on_air(const std::string& item_id) const;
    // `client`: who asked, for the log.
    void set_master(const std::string& sender_id, bool enabled, const std::string& client);
    // Seconds since the writer thread last went round its loop; 0 before it runs.
    double writer_stalled_s() const;
    // The library changed (a conversion finished): media that was not ready is loaded again.
    void library_changed();
    std::vector<std::uint8_t> thumbnail() const;
    std::vector<float> meters() const;
    OutputIds ids() const;
    // flow_def.json of every flow this output writes (also its IS-04 flows).
    std::vector<std::string> flow_definitions() const;
    VideoFormat format() const;
    // Every flow of the output whose sender is on is in the domain (looked at twice a second).
    bool flows_ready() const { return flows_ready_.load(); }
    std::uint64_t grains() const { return grains_.load(); }
    std::uint64_t underruns() const { return underruns_.load(); }
    std::uint64_t loops_done() const { return loops_.load(); }
    int ahead() const { return ahead_.load(); }
    std::uint64_t stream_missed() const { return stream_missed_.load(); }
    std::uint64_t ram_bytes() const { return ram_bytes_.load(); }

    std::function<void()> on_change;

private:
    struct Media {
        bool ready = false;
        bool ram = false;
        bool still = false;
        std::string item_id;
        std::string format;
        RamClip clip;
        std::string mezz;  // a video that streams from its mezzanine (not in RAM): its path
        std::shared_ptr<void> ram_hold;  // the clip's share of the process-wide RAM budget
        std::vector<std::uint8_t> still_fill;
        std::vector<std::uint8_t> still_key;
        std::vector<std::uint8_t> still_a10;
        bool premultiplied = false;  // the still's fill is premultiplied
        // An animation (GIF, APNG) played as a clip, from RAM: `frames` output frames per loop.
        bool anim = false;
        std::shared_ptr<const Library::SharedBlob> anim_fill;   // one v210 frame per animation frame (shared by outputs)
        std::shared_ptr<const Library::SharedBlob> anim_alpha;  // per frame: the v210a alpha plane, or the fill_key key; null without a key
        std::vector<double> anim_durations;
        std::string error;  // why the item cannot play (status `media_error`)
        // A pattern that does not move, rendered by the loader (never by the real-time writer):
        // [0] the frame, [1] its A/V-sync flash frame (av_sync and the sync beep only).
        std::string pattern;
        bool pattern_pluge = false;
        std::vector<std::uint8_t> pattern_v210[2];
        std::int64_t frames = 1;
        int channels = 0;
        std::string name;
        std::string tc_start = "00:00:00:00";
    };

    void writer_main();
    void loader_main();
    // Decode-ahead for a video that streams from its mezzanine (§7): the stream thread decodes the
    // frames from the writer's playhead on into `stream_`; the writer takes the frame it shows.
    struct StreamFrame {
        std::int64_t frame = 0;
        std::vector<std::uint8_t> v210;
        std::vector<float> audio;  // the frame's samples, interleaved, `channels` per sample
        int channels = 0;
    };
    void stream_main();
    const StreamFrame* stream_take(const std::shared_ptr<const Media>& media, std::int64_t frame);
    void stream_drop(std::size_t count);
    struct FlowDefs {
        std::string video, audio, data, key;  // empty when the flow is off
    };
    static FlowDefs flow_defs(const OutputIds& ids, const OutputConfig& cfg, const VideoFormat& fmt);
    // The flows to write: the output has them and their sender is on (IS-05 master_enable).
    struct FlowSet {
        bool video = false, audio = false, data = false, key = false;
        bool operator==(const FlowSet&) const = default;
    };
    FlowSet wanted_flows(const OutputConfig& cfg) const;
    void reopen(const OutputConfig& cfg, const VideoFormat& fmt, const FlowSet& on);
    // Opens every wanted flow that is not open or whose files are gone, and releases the ones not
    // wanted, which removes them from the domain. Opening or removing a video flow takes up to 100 ms:
    // without `wait` it runs beside the writer, so the other flows have no gap. True when a flow changed.
    bool update_flows(const OutputConfig& cfg, const VideoFormat& fmt, const FlowSet& on, bool look, bool wait);
    void apply_flow(MxlFlow& flow, const std::string& def, bool on, std::uint32_t max_commit, std::string& last_error);
    bool flows_present(const FlowSet& on) const;
    AudioProgram program_for(const SourceDesc& src, int channels) const;
    Media load_media(const SourceDesc& src, const VideoFormat& fmt) const;
    Media load_animation(const LibraryItem& item, const std::filesystem::path& dir, const VideoFormat& fmt) const;

    int index_;
    MxlSession& mxl_;
    Library& library_;
    Uuid node_;
    std::string font_dir_;
    VideoFormat platform_;
    double ram_max_s_ = 20;
    int preroll_frames_ = 25;

    mutable std::mutex mu_;
    OutputConfig cfg_;
    SourceDesc source_;
    VideoFormat fmt_;
    OutputIds ids_;
    std::string transport_ = "play";
    bool loop_ = true;
    std::int64_t origin_frame_index_ = 0;
    std::int64_t origin_media_ = 0;
    std::int64_t hold_frame_ = 0;
    std::uint64_t play_origin_grain_ = 0;
    bool origin_valid_ = false;
    int config_gen_ = 0;
    int applied_gen_ = -1;
    int media_gen_ = 0;
    SourceDesc load_src_;
    bool load_override_ = false;
    std::atomic<std::shared_ptr<const Media>> published_;

    std::atomic<bool> stop_{false};
    std::atomic<bool> master_v_{true};
    std::atomic<bool> master_a_{true};
    std::atomic<bool> master_d_{true};
    std::atomic<bool> master_k_{true};
    std::atomic<std::int64_t> writer_beat_ms_{0};  // steady clock, each time round the writer's loop
    std::atomic<std::uint64_t> grains_{0};
    std::atomic<std::uint64_t> underruns_{0};
    std::atomic<std::uint64_t> loops_{0};
    std::atomic<int> ahead_{0};
    std::atomic<std::uint64_t> stream_missed_{0};  // grains of a streamed video whose frame was not decoded in time
    std::atomic<std::uint64_t> ram_bytes_{0};
    // Written by the writer each grain: the playhead (what pause holds), and the frame within the
    // current item and the item's length (for the status).
    std::atomic<std::int64_t> playhead_{0};
    std::atomic<std::int64_t> position_{0};
    std::atomic<std::int64_t> length_{0};
    std::thread thread_;
    std::thread loader_;
    std::thread streamer_;

    std::mutex stream_mu_;
    std::condition_variable stream_cv_;
    std::shared_ptr<const Media> stream_media_;  // the streaming media the writer plays
    std::int64_t stream_want_ = 0;               // the frame the writer showed last
    std::uint64_t stream_gen_ = 0;               // counts restarts of the window (a seek, new media)
    std::deque<StreamFrame> stream_;
    std::int64_t stream_last_ = -1;              // the frame stream_take returned last (still in `stream_`)
    StreamFrame stream_shown_;                   // that frame once it left `stream_` (writer thread only)
    std::vector<std::vector<std::uint8_t>> stream_pool_;  // frame buffers to reuse

    MxlFlow video_, audio_, data_, key_;
    // While `running` is valid the flow belongs to that task: the writer does not touch it.
    struct FlowTask {
        std::future<void> running;
        bool on = false;    // what it was started for
        std::string error;  // the last one logged
    };
    FlowTask video_task_, audio_task_, data_task_, key_task_;
    bool flows_open_ = false;
    std::atomic<bool> flows_ready_{false};

    struct Sprite {
        std::string id;
        int w = 0, h = 0;
        std::vector<std::vector<std::uint8_t>> frames;
        std::vector<double> durations;
    };
    // The moving boxes' sprites. The loader thread reads them: a library volume that hangs must
    // not hold up the writer.
    std::atomic<std::shared_ptr<const Sprite>> sprites_[2];
    void load_sprite(int box, const std::string& id);
    void switch_master(std::atomic<bool>& master, bool enabled, const char* sender, const std::string& client);

    // The writer publishes a rendered frame every few grains; thumbnail() encodes
    // the JPEG from it when asked, so the writer thread never encodes.
    struct Frame {
        std::vector<std::uint8_t> v210;
        int width = 0;
        int height = 0;
        std::uint64_t index = 0;
    };
    std::atomic<std::shared_ptr<const Frame>> thumb_frame_;
    mutable std::atomic<bool> thumb_wanted_{false};  // grains rendered in place are copied out only on request
    mutable std::mutex thumb_mu_;
    mutable std::vector<std::uint8_t> thumb_;
    mutable std::uint64_t thumb_index_ = 0;
    mutable std::mutex meter_mu_;
    std::vector<float> meters_;
};

SourceDesc source_from_json(const nlohmann::json& j);
nlohmann::json source_to_json(const SourceDesc& s);

}  // namespace mtp
