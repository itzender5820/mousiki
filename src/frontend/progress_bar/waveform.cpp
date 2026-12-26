// Modified by Salman Basheer M S, 2026: native Windows support.
#include "waveform.h"
#include "common/error_codes.h"
#include "common/process_util.h"
#include "miniaudio.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#ifdef _WIN32
#include "common/win/process_win.h"
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

extern char** environ;

namespace muisc {

namespace {

constexpr int kMaxWaveformResolution = 1 << 20; // 1M bins ceiling
constexpr int kMaxWaveformWidth = 1 << 16;      // 64K columns ceiling

float sanitize_sample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

} // namespace

BrailleColumn WaveformQuantizer::get_column(int level) {
    switch (level) {
        case 0: return {" ", "\u2836", " "};
        case 1: return {" ", "\u28FF", " "};
        case 2: return {"\u28C0", "\u28FF", "\u2809"};
        case 3: return {"\u28E4", "\u28FF", "\u281B"};
        case 4: return {"\u28F6", "\u28FF", "\u283F"};
        case 5: return {"\u28FF", "\u28FF", "\u28FF"};
        default: return {" ", "\u2836", " "};
    }
}

static std::vector<float> finalize_envelope(const std::vector<float>& raw_rms, bool smooth) {
    const int resolution = static_cast<int>(raw_rms.size());
    std::vector<float> high_res(resolution, 0.0f);
    if (resolution <= 0) return high_res;

    const std::vector<float>* source = &raw_rms;
    std::vector<float> smoothed;
    if (smooth) {
        smoothed.assign(resolution, 0.0f);
        // Narrow center-weighted kernel preserves sudden drops without spreading
        // energy far past where a transient happened.
        const float weights[3] = {0.15f, 0.70f, 0.15f};
        for (int i = 0; i < resolution; ++i) {
            float sum = 0.0f, weight_sum = 0.0f;
            for (int j = -1; j <= 1; ++j) {
                int idx = i + j;
                if (idx >= 0 && idx < resolution) {
                    sum += raw_rms[idx] * weights[j + 1];
                    weight_sum += weights[j + 1];
                }
            }
            smoothed[i] = sum / weight_sum;
        }
        source = &smoothed;
    }

    float global_max = 0.0001f;
    for (float v : *source) {
        if (std::isfinite(v) && v > global_max) global_max = v;
    }

    for (int i = 0; i < resolution; ++i) {
        float val = (*source)[i];
        float normalized = std::isfinite(val) ? (val / global_max) : 0.0f;
        normalized = std::clamp(normalized, 0.0f, 1.0f);
        high_res[i] = std::clamp(std::pow(normalized, 2.5f), 0.0f, 1.0f);
    }

    return high_res;
}

std::vector<float> WaveformQuantizer::generate_high_res_envelope(const std::vector<float>& pcm_data,
                                                                   int resolution, bool smooth) {
    if (resolution <= 0) return {};
    resolution = std::min(resolution, kMaxWaveformResolution);
    std::vector<float> high_res(static_cast<size_t>(resolution), 0.0f);
    if (pcm_data.empty()) return high_res;

    size_t chunk_size = pcm_data.size() / static_cast<size_t>(resolution);
    if (chunk_size == 0) chunk_size = 1;

    std::vector<float> raw_rms(static_cast<size_t>(resolution), 0.0f);
    for (int i = 0; i < resolution; ++i) {
        float sum_sq = 0.0f;
        size_t start = static_cast<size_t>(i) * chunk_size;
        size_t end = std::min(start + chunk_size, pcm_data.size());
        size_t count = end - start;
        if (count > 0) {
            for (size_t j = start; j < end; ++j) {
                float s = sanitize_sample(pcm_data[j]);
                sum_sq += s * s;
            }
            float rms = std::sqrt(sum_sq / static_cast<float>(count));
            raw_rms[i] = std::isfinite(rms) ? rms : 0.0f;
        }
    }

    return finalize_envelope(raw_rms, smooth);
}

void WaveformQuantizer::step_progressive_levels(std::vector<int>& display_levels,
                                                const std::vector<int>& targets,
                                                float& front,
                                                int unlocked_cols,
                                                float front_step) {
    const int n = static_cast<int>(targets.size());
    if (n <= 0) {
        display_levels.clear();
        front = 0.0f;
        return;
    }

    if (display_levels.empty()) {
        display_levels.assign(n, 0);
        front = 0.0f;
    } else if (static_cast<int>(display_levels.size()) != n) {
        // Terminal resized: snap immediately if the reveal already completed,
        // otherwise resample current display levels proportionally.
        const int old_n = static_cast<int>(display_levels.size());
        if (front >= static_cast<float>(old_n)) {
            display_levels = targets;
            front = static_cast<float>(n);
        } else {
            std::vector<int> resized(n, 0);
            for (int i = 0; i < n; ++i) {
                int src = std::clamp((i * old_n) / n, 0, old_n - 1);
                resized[i] = std::min(display_levels[src], std::max(0, targets[i]));
            }
            front = (front / static_cast<float>(old_n)) * static_cast<float>(n);
            display_levels = std::move(resized);
        }
    }

    if (!std::isfinite(front)) front = 0.0f;
    if (!std::isfinite(front_step)) front_step = 0.0f;
    const int max_unlock = std::clamp(unlocked_cols, 0, n);
    if (front < static_cast<float>(max_unlock)) {
        front = std::min(static_cast<float>(max_unlock), front + std::max(0.0f, front_step));
    }

    const int active_front = static_cast<int>(front);
    for (int i = 0; i < n; ++i) {
        int target = std::max(0, targets[i]);
        if (i >= active_front) {
            display_levels[i] = 0;
            continue;
        }
        int cur = display_levels[i];
        if (cur < target) {
            display_levels[i] = cur + 1;
        } else if (cur > target) {
            display_levels[i] = cur - 1;
        }
    }
}

StreamingWaveformBuilder::StreamingWaveformBuilder(int resolution, size_t estimated_total_frames,
                                                   bool smooth)
    : resolution_(std::min(resolution, kMaxWaveformResolution)),
      smooth_(smooth),
      enabled_(resolution_ > 0 && estimated_total_frames > 0),
      est_total_frames_(estimated_total_frames) {
    if (enabled_) {
        chunk_size_ = std::max<size_t>(1, est_total_frames_ / static_cast<size_t>(resolution_));
        raw_rms_.assign(static_cast<size_t>(resolution_), 0.0f);
    }
}

bool StreamingWaveformBuilder::push_samples(const float* samples, size_t count,
                                            int min_interval_ms) {
    if (!enabled_ || !samples || count == 0) return false;

    for (size_t i = 0; i < count; ++i) {
        float x = sanitize_sample(samples[i]);
        cur_sum_sq_ += x * x;
        if (!std::isfinite(cur_sum_sq_)) cur_sum_sq_ = 0.0f;
        ++cur_count_;
        ++frames_seen_;
        if (cur_count_ >= chunk_size_ && cur_bin_ + 1 < resolution_) {
            float rms = std::sqrt(cur_sum_sq_ / static_cast<float>(cur_count_));
            raw_rms_[cur_bin_] = std::isfinite(rms) ? rms : 0.0f;
            ++cur_bin_;
            cur_sum_sq_ = 0.0f;
            cur_count_ = 0;
        }
    }

    if (cur_bin_ <= 0 || cur_bin_ == last_published_bin_) return false;
    auto now = std::chrono::steady_clock::now();
    if (last_published_bin_ >= 0 && min_interval_ms > 0) {
        auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_publish_time_).count();
        if (elapsed_ms < min_interval_ms) return false;
    }
    last_published_bin_ = cur_bin_;
    last_publish_time_ = now;
    return true;
}

std::vector<float> StreamingWaveformBuilder::build_envelope() const {
    if (!enabled_) return {};
    std::vector<float> snapshot = raw_rms_;
    if (cur_count_ > 0 && cur_bin_ >= 0 && cur_bin_ < resolution_) {
        snapshot[cur_bin_] = std::sqrt(cur_sum_sq_ / static_cast<float>(cur_count_));
    }
    return finalize_envelope(snapshot, smooth_);
}

float StreamingWaveformBuilder::decoded_fraction() const {
    if (!enabled_ || est_total_frames_ == 0) return 0.0f;
    return std::clamp(static_cast<float>(frames_seen_) / static_cast<float>(est_total_frames_),
                      0.0f, 1.0f);
}

std::vector<int> WaveformQuantizer::resample_for_ui(const std::vector<float>& high_res_model, int terminal_width) {
    if (terminal_width <= 0) return {};
    terminal_width = std::min(terminal_width, kMaxWaveformWidth);
    std::vector<int> ui_waveform(static_cast<size_t>(terminal_width), 0);
    if (high_res_model.empty()) return ui_waveform;

    float ratio = static_cast<float>(high_res_model.size()) / static_cast<float>(terminal_width);

    for (int i = 0; i < terminal_width; ++i) {
        int start_idx = static_cast<int>(i * ratio);
        int end_idx = static_cast<int>((i + 1) * ratio);
        start_idx = std::clamp(start_idx, 0, static_cast<int>(high_res_model.size()));
        end_idx = std::clamp(end_idx, start_idx, static_cast<int>(high_res_model.size()));
        if (end_idx == start_idx && start_idx < static_cast<int>(high_res_model.size())) {
            end_idx = start_idx + 1; // resolution > terminal_width in every realistic case, but guard the edge anyway
        }

        // Peak decimation: the loudest bin in this column's bucket wins,
        // so a brief transient never gets averaged away into nothing —
        // it's why this needs the pre-computed high-res model in the
        // first place rather than a plain low-res RMS pass at whatever
        // width happened to be current at load time.
        float local_peak = 0.0f;
        for (int j = start_idx; j < end_idx; ++j) {
            float v = high_res_model[j];
            if (std::isfinite(v) && v > local_peak) local_peak = v;
        }
        local_peak = std::clamp(local_peak, 0.0f, 1.0f);

        if (local_peak < 0.08f) local_peak = 0.0f;
        ui_waveform[i] = static_cast<int>(std::round(local_peak * 5.0f));
    }

    return ui_waveform;
}

// Primary decode path: miniaudio's own built-in decoder, entirely
// in-process — no subprocess, no shell, nothing that depends on where
// (or whether) a shell binary happens to live on this device. Covers
// WAV/MP3/FLAC/OGG directly. This is the same approach as the reference
// implementation that prompted this rewrite: ma_decoder_init_file() +
// ma_decoder_read_pcm_frames() in a loop, chunk by chunk, which is what
// lets it start producing frames almost immediately with no process-spawn
// overhead at all.
static bool stream_decode_miniaudio(const fs::path& file_path, StreamingPcm& pcm,
                                     const std::function<void(const float*, size_t)>& on_chunk,
                                     DecodeControl* control) {
    if (control && control->is_cancelled()) return true;
    ma_decoder decoder;
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 44100);
    if (ma_decoder_init_file(file_path.string().c_str(), &config, &decoder) != MA_SUCCESS) {
        return false; // let the caller fall back to the ffmpeg path (e.g. Opus, which this can't touch)
    }

    float buf[4096];
    ma_uint64 frames_read = 0;
    for (;;) {
        if (control && control->is_cancelled()) break;
        ma_result result = ma_decoder_read_pcm_frames(&decoder, buf, 4096, &frames_read);
        if (frames_read > 0) {
            pcm.append(buf, static_cast<size_t>(frames_read));
            if (on_chunk) on_chunk(buf, static_cast<size_t>(frames_read));
        }
        if (result != MA_SUCCESS || frames_read == 0) break;
    }
    ma_decoder_uninit(&decoder);
    return true;
}

#ifdef _WIN32
static void stream_decode_ffmpeg_fallback(const fs::path& file_path, StreamingPcm& pcm,
                                          const std::function<void(const float*, size_t)>& on_chunk,
                                          DecodeControl* control) {
    std::string cmd = "ffmpeg -nostdin -v error -i " + shell_quote(file_path.string())
                     + " -f f32le -ac 1 -ar 44100 -";
    std::vector<char> pending;
    int code = run_process_win(cmd, false, control, [&](const char* d, size_t n) {
        pending.insert(pending.end(), d, d + n);
        size_t count = pending.size() / sizeof(float);
        if (count == 0) return;
        std::vector<float> chunk(count);
        std::memcpy(chunk.data(), pending.data(), count * sizeof(float));
        pending.erase(pending.begin(), pending.begin() + count * sizeof(float));
        pcm.append(chunk.data(), chunk.size());
        if (on_chunk) on_chunk(chunk.data(), chunk.size());
    });
    bool cancelled = control && control->is_cancelled();
    if (!cancelled && code != 0 && pcm.available.load() == 0) {
        if (pcm.error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
            pcm.set_error(ErrorCode::DEC200, "could not decode (is ffmpeg installed?)");
        }
        pcm.decode_failed.store(true);
    }
    pcm.decode_done.store(true);
}
#else
static int wait_and_reap_child(pid_t pid, bool cancelled, DecodeControl* control) {
    return reap_process_group(pid, cancelled, control);
}

// Fallback for formats miniaudio's built-in decoders don't cover — Opus
// (yt-dlp's cache format) being the main one this project actually needs.
static void stream_decode_ffmpeg_fallback(const fs::path& file_path, StreamingPcm& pcm,
                                           const std::function<void(const float*, size_t)>& on_chunk,
                                           DecodeControl* control) {
    if (control && control->is_cancelled()) {
        pcm.decode_done.store(true);
        return;
    }

    std::string cmd = "ffmpeg -nostdin -v error -i " + shell_quote(file_path.string())
                     + " -f f32le -ac 1 -ar 44100 -";

    int out_pipe[2];
    if (pipe(out_pipe) != 0) {
        pcm.set_error(ErrorCode::SYS900, "failed to create ffmpeg decode pipe");
        pcm.decode_failed.store(true);
        pcm.decode_done.store(true);
        return;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&actions, out_pipe[1]);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);

    const char* argv[] = {"sh", "-c", cmd.c_str(), nullptr};
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "sh", &actions, &attr, const_cast<char* const*>(argv), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    close(out_pipe[1]);

    if (rc != 0) {
        close(out_pipe[0]);
        pcm.set_error(ErrorCode::DEC202, "failed to spawn ffmpeg decoder");
        pcm.decode_failed.store(true);
        pcm.decode_done.store(true);
        return;
    }

    bool cancelled = false;
    if (control) {
        std::lock_guard<std::mutex> lk(control->pid_mutex);
        control->active_pid = pid;
        if (control->is_cancelled()) {
            cancelled = true;
            if (::kill(-pid, SIGTERM) != 0) ::kill(pid, SIGTERM);
        }
    }

    char carry[sizeof(float) - 1];
    size_t carry_len = 0;
    std::array<char, 65536> buf{};
    while (!cancelled) {
        if (control && control->is_cancelled()) {
            cancelled = true;
            break;
        }
        struct pollfd pfd{};
        pfd.fd = out_pipe[0];
        pfd.events = POLLIN;
        int prc = poll(&pfd, 1, 50);
        if (prc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (prc == 0) continue;

        ssize_t n = read(out_pipe[0], buf.data(), buf.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        size_t total = carry_len + static_cast<size_t>(n);
        size_t whole_floats = total / sizeof(float);
        size_t whole_bytes  = whole_floats * sizeof(float);

        if (whole_floats > 0) {
            std::vector<float> chunk(whole_floats);
            size_t out_byte = 0;
            for (size_t i = 0; i < carry_len && out_byte < whole_bytes; ++i, ++out_byte)
                reinterpret_cast<char*>(chunk.data())[out_byte] = carry[i];
            size_t from_buf = whole_bytes - carry_len;
            std::memcpy(reinterpret_cast<char*>(chunk.data()) + carry_len,
                        buf.data(), from_buf);

            pcm.append(chunk.data(), chunk.size());
            if (on_chunk) on_chunk(chunk.data(), chunk.size());

            size_t leftover_start = from_buf;
            carry_len = static_cast<size_t>(n) - from_buf;
            for (size_t i = 0; i < carry_len; ++i)
                carry[i] = buf[leftover_start + i];
        } else {
            for (size_t i = 0; i < static_cast<size_t>(n) && carry_len < sizeof(carry); ++i)
                carry[carry_len++] = buf[i];
        }
    }
    close(out_pipe[0]);

    int status = wait_and_reap_child(pid, cancelled, control);
    if (!cancelled && !(status >= 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0) &&
        pcm.available.load() == 0) {
        if (pcm.error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
            pcm.set_error(ErrorCode::DEC200, "audio file is corrupted, unreadable, or empty");
        }
        pcm.decode_failed.store(true);
    }
    pcm.decode_done.store(true);
}

#endif // _WIN32

void stream_decode_ffmpeg(const fs::path& file_path, StreamingPcm& pcm,
                           const std::function<void(const float*, size_t)>& on_chunk,
                           DecodeControl* control) {
    if (stream_decode_miniaudio(file_path, pcm, on_chunk, control)) {
        pcm.decode_done.store(true);
        if (pcm.available.load() == 0 && !(control && control->is_cancelled())) {
            if (pcm.error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
                pcm.set_error(ErrorCode::DEC200, "audio file is corrupted, unreadable, or empty");
            }
            pcm.decode_failed.store(true);
        }
        return;
    }
    stream_decode_ffmpeg_fallback(file_path, pcm, on_chunk, control);
}

} // namespace muisc
