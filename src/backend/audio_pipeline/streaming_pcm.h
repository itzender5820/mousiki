#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#include "common/error_codes.h"

namespace muisc {

// A dynamically growing, lock-free single-producer/single-consumer PCM buffer
// backed by fixed-size chunks. Existing chunks never move or reallocate, so
// readers that acquire-load `available` can read sample_at(i) for i < available
// concurrently with append() with zero locks and zero use-after-free risk.
//
// Pre-reserves from the estimated duration (minimum 5s), and grows seamlessly
// beyond duration * 1.25 for mislabeled/VBR/unknown-duration streams up to a
// hard memory safety ceiling (`max_frames_`). If that hard ceiling or OOM is
// hit, `capacity_exceeded` is set and a structured MSK-* error code is recorded.
struct StreamingPcm {
    static constexpr size_t kChunkShift = 16; // 65,536 frames = 256 KiB per chunk (f32 mono)
    static constexpr size_t kChunkFrames = size_t{1} << kChunkShift;
    static constexpr size_t kChunkMask = kChunkFrames - 1;
    static constexpr size_t kMaxChunks = 2048; // up to 134,217,728 frames (512 MiB)
    static constexpr size_t kDefaultMaxFrames = 64ULL * 1024 * 1024; // 256 MiB (~25 min @ 44.1 kHz)

    std::atomic<size_t> available{0};           // frames safe to read right now
    std::atomic<bool> decode_done{false};
    std::atomic<bool> decode_failed{false};
    std::atomic<bool> capacity_exceeded{false}; // true if hard safety cap or OOM was hit
    std::atomic<ErrorCode> error_code{ErrorCode::None};
    int sample_rate = 44100;

    explicit StreamingPcm(size_t max_frames = kDefaultMaxFrames)
        : max_frames_(clamp_max_frames(max_frames)) {
        for (auto& c : chunks_) c.store(nullptr, std::memory_order_relaxed);
    }

    ~StreamingPcm() {
        size_t allocated = allocated_chunks_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < allocated && i < kMaxChunks; ++i) {
            delete[] chunks_[i].load(std::memory_order_relaxed);
        }
    }

    StreamingPcm(const StreamingPcm&) = delete;
    StreamingPcm& operator=(const StreamingPcm&) = delete;

    size_t max_capacity() const { return max_frames_; }
    size_t capacity() const { return allocated_chunks_.load(std::memory_order_acquire) * kChunkFrames; }
    size_t size() const { return available.load(std::memory_order_acquire); }

    std::string last_error() const {
        std::lock_guard<std::mutex> lk(err_mutex_);
        return last_error_;
    }

    void set_error(ErrorCode code, const std::string& detail = "") {
        error_code.store(code, std::memory_order_release);
        std::lock_guard<std::mutex> lk(err_mutex_);
        last_error_ = format_error(code, detail);
    }

    void reserve_for_seconds(double seconds, int sr) {
        sample_rate = sr > 0 ? sr : 44100;
        double safe_sec = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 1.0;
        double target_d = std::max(safe_sec * static_cast<double>(sample_rate) * 1.25,
                                   static_cast<double>(sample_rate) * 5.0);
        size_t est = (target_d >= static_cast<double>(max_frames_))
                         ? max_frames_
                         : static_cast<size_t>(target_d);
        ensure_capacity(est);
    }

    // Lock-free reader helper. Caller must ensure `idx < available.load(acquire)`.
    float sample_at(size_t idx) const {
        size_t chunk_idx = idx >> kChunkShift;
        if (chunk_idx >= kMaxChunks) return 0.0f;
        const float* ptr = chunks_[chunk_idx].load(std::memory_order_acquire);
        if (!ptr) return 0.0f;
        return ptr[idx & kChunkMask];
    }

    // Copies [start, start + count) clamped to `available` into a contiguous vector.
    std::vector<float> copy_range(size_t start, size_t count) const {
        size_t avail = available.load(std::memory_order_acquire);
        if (start >= avail || count == 0) return {};
        size_t actual = std::min(count, avail - start);
        std::vector<float> out(actual);
        size_t dst = 0;
        size_t pos = start;
        while (dst < actual) {
            size_t cidx = pos >> kChunkShift;
            size_t off = pos & kChunkMask;
            size_t take = std::min(actual - dst, kChunkFrames - off);
            const float* ptr = chunks_[cidx].load(std::memory_order_acquire);
            if (!ptr) break;
            std::copy(ptr + off, ptr + off + take, out.begin() + static_cast<std::ptrdiff_t>(dst));
            dst += take;
            pos += take;
        }
        out.resize(dst);
        return out;
    }

    std::vector<float> snapshot() const {
        return copy_range(0, available.load(std::memory_order_acquire));
    }

    // Decode thread only. Dynamically grows chunk storage up to `max_frames_`.
    // Returns the number of frames appended.
    size_t append(const float* samples, size_t count) {
        if (!samples || count == 0) return 0;
        size_t cur = write_pos_;
        if (cur >= max_frames_) {
            capacity_exceeded.store(true, std::memory_order_release);
            if (error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
                set_error(ErrorCode::DEC203, "PCM buffer exceeded safety limit (" +
                                                   std::to_string(max_frames_) + " frames)");
            }
            return 0;
        }

        size_t target_end = cur + std::min(count, max_frames_ - cur);
        size_t written = 0;
        while (cur < target_end) {
            size_t cidx = cur >> kChunkShift;
            size_t off = cur & kChunkMask;
            if (!ensure_chunk(cidx)) {
                capacity_exceeded.store(true, std::memory_order_release);
                if (error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
                    set_error(ErrorCode::SYS901, "failed to allocate PCM chunk");
                }
                break;
            }
            float* ptr = chunks_[cidx].load(std::memory_order_relaxed);
            size_t take = std::min(target_end - cur, kChunkFrames - off);
            std::copy(samples + written, samples + written + take, ptr + off);
            cur += take;
            written += take;
        }

        if (written > 0) {
            write_pos_ = cur;
            available.store(cur, std::memory_order_release);
        }
        if (written < count) {
            capacity_exceeded.store(true, std::memory_order_release);
            if (error_code.load(std::memory_order_relaxed) == ErrorCode::None) {
                set_error(ErrorCode::DEC203, "PCM buffer exceeded safety limit (" +
                                                   std::to_string(max_frames_) + " frames)");
            }
        }
        return written;
    }

private:
    static size_t clamp_max_frames(size_t requested) {
        constexpr size_t kHardMax = kMaxChunks * kChunkFrames;
        if (requested == 0) return kDefaultMaxFrames;
        return std::min(requested, kHardMax);
    }

    bool ensure_chunk(size_t cidx) {
        if (cidx >= kMaxChunks) return false;
        size_t cur_alloc = allocated_chunks_.load(std::memory_order_relaxed);
        while (cur_alloc <= cidx) {
            float* buf = new (std::nothrow) float[kChunkFrames];
            if (!buf) return false;
            chunks_[cur_alloc].store(buf, std::memory_order_release);
            ++cur_alloc;
            allocated_chunks_.store(cur_alloc, std::memory_order_release);
        }
        return true;
    }

    void ensure_capacity(size_t frames) {
        if (frames == 0) return;
        size_t capped = std::min(frames, max_frames_);
        size_t needed_chunks = (capped + kChunkFrames - 1) >> kChunkShift;
        if (needed_chunks > 0) ensure_chunk(needed_chunks - 1);
    }

    size_t max_frames_;
    size_t write_pos_ = 0; // decode thread only
    std::atomic<size_t> allocated_chunks_{0};
    std::array<std::atomic<float*>, kMaxChunks> chunks_{};
    mutable std::mutex err_mutex_;
    std::string last_error_;
};

} // namespace muisc
