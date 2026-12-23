#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <vector>
#include "backend/audio_pipeline/streaming_pcm.h"

namespace muisc {

namespace fs = std::filesystem;

struct BrailleColumn {
    std::string top;
    std::string mid;
    std::string bot;
};

class WaveformQuantizer {
public:
    static BrailleColumn get_column(int level);

    // "Backend" pass — run once for a full PCM buffer, regardless of terminal
    // width. Downsamples raw PCM to `resolution` RMS-energy bins (default 4096)
    // and normalizes + applies the visual contrast curve. `smooth=true`
    // applies a narrow center-weighted 3-tap blur first.
    static std::vector<float> generate_high_res_envelope(const std::vector<float>& pcm_data,
                                                           int resolution = 4096, bool smooth = true);

    // "Frontend" pass — peak-decimates the high-res envelope down to the
    // terminal's current width, noise-gates, and quantizes to 0-5 braille levels.
    static std::vector<int> resample_for_ui(const std::vector<float>& high_res_model, int terminal_width);

    // Advances `display_levels` one animation tick toward `targets` using a
    // staggered left-to-right wave ramp: column `i` unlocks once `front > i`
    // and moves at most +/-1 level per tick toward `targets[i]`. `front`
    // advances by `front_step` (capped at `unlocked_cols`, clamped to width)
    // so the wave does not race ahead into undecoded trailing zeros.
    static void step_progressive_levels(std::vector<int>& display_levels,
                                        const std::vector<int>& targets,
                                        float& front,
                                        int unlocked_cols,
                                        float front_step = 1.0f);
};

// Incremental RMS accumulator fed from stream_decode_ffmpeg()'s `on_chunk`
// callback so the player receives partial waveform envelopes while decoding
// is still in flight.
class StreamingWaveformBuilder {
public:
    StreamingWaveformBuilder(int resolution, size_t estimated_total_frames, bool smooth);

    // Feeds newly decoded mono f32 samples. Returns true when an updated partial
    // envelope should be published (first completed bin immediately, then at
    // most every `min_interval_ms` when at least one new bin completed).
    bool push_samples(const float* samples, size_t count, int min_interval_ms = 40);

    // Normalizes the bins accumulated so far into a [0, 1] envelope of length
    // `resolution`; bins beyond decoded progress remain 0.0f.
    std::vector<float> build_envelope() const;

    // Fraction of `estimated_total_frames` decoded so far, clamped to [0, 1].
    float decoded_fraction() const;

    bool enabled() const { return enabled_; }

private:
    int resolution_ = 4096;
    bool smooth_ = true;
    bool enabled_ = false;
    size_t est_total_frames_ = 0;
    size_t frames_seen_ = 0;
    size_t chunk_size_ = 1;
    int cur_bin_ = 0;
    int last_published_bin_ = -1;
    float cur_sum_sq_ = 0.0f;
    size_t cur_count_ = 0;
    std::chrono::steady_clock::time_point last_publish_time_{};
    std::vector<float> raw_rms_;
};

// Cooperative cancellation handle for stream_decode_ffmpeg() and its
// fallback ffmpeg subprocess so shutdown or track switches terminate and
// reap the child process cleanly without PID-reuse races.
struct DecodeControl {
    std::atomic<bool> cancel{false};
    std::mutex pid_mutex;
    pid_t active_pid = -1;

    void request_cancel();
    bool is_cancelled() const { return cancel.load(std::memory_order_acquire); }
};

// Decodes into `pcm` as data becomes available (miniaudio first, ffmpeg
// fallback for Opus/WebM/etc.). Runs on the calling thread until done or
// cancelled via `control`. `on_chunk`, if given, is invoked after each chunk.
void stream_decode_ffmpeg(const fs::path& file_path, StreamingPcm& pcm,
                           const std::function<void(const float*, size_t)>& on_chunk = nullptr,
                           DecodeControl* control = nullptr);

} // namespace muisc
