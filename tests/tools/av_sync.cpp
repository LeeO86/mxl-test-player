// Lab tool: where the beep of the A/V sync pattern starts, seen from its flash, as a reader gets both.
//   player_av_sync <domain dir> <video flow id> <audio flow id> <grains>
// Prints one line per flash: <grain index> <samples from the start of the grain to the nearest beep>.
// Used by tests/integration/flows.py. Progressive v210; the audio is silent between the beeps.
#include <mxl/flow.h>
#include <mxl/mxl.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: %s <domain dir> <video flow id> <audio flow id> <grains>\n", argv[0]);
        return 2;
    }
    mxlInstance inst = mxlCreateInstance(argv[1], "");
    if (!inst) return 3;
    mxlFlowReader video = nullptr;
    mxlFlowReader audio = nullptr;
    if (mxlCreateFlowReader(inst, argv[2], "", &video) != MXL_STATUS_OK || mxlCreateFlowReader(inst, argv[3], "", &audio) != MXL_STATUS_OK) return 4;
    mxlFlowInfo info{};
    if (mxlFlowReaderGetInfo(video, &info) != MXL_STATUS_OK) return 5;
    const auto rate = info.config.common.grainRate;
    const auto first_sample = [&](std::uint64_t grain) {
        return static_cast<long long>(grain * 48000ull * static_cast<std::uint64_t>(rate.denominator) / static_cast<std::uint64_t>(rate.numerator));
    };
    struct Flash {
        std::uint64_t grain;
        long long sample;
    };
    std::vector<Flash> flashes;
    std::vector<long long> beeps;
    const std::uint64_t start = info.runtime.headIndex;
    const std::uint64_t end = start + static_cast<std::uint64_t>(std::atoll(argv[4]));
    long long pos = first_sample(start);
    long long quiet = 0;
    bool white = true;
    for (std::uint64_t grain = start; grain < end; ++grain) {
        mxlGrainInfo gi{};
        std::uint8_t* payload = nullptr;
        if (mxlFlowReaderGetGrain(video, grain, 500000000ull, &gi, &payload) != MXL_STATUS_OK || !payload) return 6;
        // Luma of 19 places over the frame: only the flash is white everywhere.
        bool all = true;
        for (std::uint32_t i = 1; i < 20 && all; ++i) {
            const auto word = *reinterpret_cast<const std::uint32_t*>(payload + (gi.grainSize / 20 * i & ~15u));
            all = ((word >> 10) & 1023u) > 900;
        }
        if (all && !white) flashes.push_back({grain, first_sample(grain)});
        white = all;
        // Three grains behind the video, so that the samples are there.
        constexpr int kBlock = 480;
        while (pos + kBlock <= first_sample(grain - 3)) {
            mxlWrappedMultiBufferSlice s{};  // samples [pos, pos + kBlock): MXL takes the end
            if (mxlFlowReaderGetSamples(audio, static_cast<std::uint64_t>(pos + kBlock), kBlock, 500000000ull, &s) != MXL_STATUS_OK) return 7;
            for (const auto& fragment : s.base.fragments) {
                const auto* v = static_cast<const float*>(fragment.pointer);
                for (std::size_t i = 0; i < fragment.size / sizeof(float); ++i, ++pos) {
                    if (std::fabs(v[i]) <= 1e-4f) {
                        ++quiet;
                        continue;
                    }
                    if (quiet > 2400) beeps.push_back(pos);
                    quiet = 0;
                }
            }
        }
    }
    for (const auto& f : flashes) {
        if (f.sample > pos - 24000) continue;  // the audio behind it was not read
        if (f.sample < first_sample(start) + 4800) continue;  // too little silence read before its beep
        long long best = 1ll << 40;
        for (const auto b : beeps) {
            if (std::llabs(b - f.sample) < std::llabs(best)) best = b - f.sample;
        }
        std::printf("%llu %lld\n", static_cast<unsigned long long>(f.grain), best);
    }
    mxlReleaseFlowReader(inst, video);
    mxlReleaseFlowReader(inst, audio);
    mxlDestroyInstance(inst);
    return 0;
}
