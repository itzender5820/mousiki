#pragma once
#include <array>
#include <mutex>
#include <vector>

namespace muisc {

// Short-time FFT spectrum analyzer for the visualizer strip under the
// metadata panel.
//
// Fed live with pre-gain mono PCM from Player::data_callback() into a
// 2048-sample ring buffer; the render thread snapshots the ring, runs
// kiss_fftr into 16 log-spaced half-bands mirrored to 32 (bass at center,
// treble at edges), applies Climusic-style dt-normalized asymmetric
// exponential smoothing (no spring overshoot or velocity cuts), and maps
// bands to arbitrary bar counts via cosine interpolation.
class FftVisualizer {
public:
    FftVisualizer();
    ~FftVisualizer();

    FftVisualizer(const FftVisualizer&) = delete;
    FftVisualizer& operator=(const FftVisualizer&) = delete;

    // Called from the AUDIO CALLBACK thread with pre-gain mono samples.
    void push_samples(const float* samples, size_t count, int sample_rate);

    static constexpr int kLayers = 3;
    static constexpr int kMaxLevel = kLayers * 4; // 12 sub-cell Braille levels across 3 rows

    // Called from the render thread. Returns `num_bars` levels in [0, kMaxLevel].
    // `dt` is real elapsed frame time so smoothing matches Climusic's
    // 2048-sample / 44.1 kHz update cadence regardless of render FPS.
    std::vector<int> compute_bars(int num_bars, double dt);

    // 1 (responsive, alpha=0.55) .. 10 (ultra-smooth, alpha=0.08).
    // Matches Climusic's viz_density attack curve.
    void set_fluidity(int level);

    // 1 (slow fade, alpha=0.03) .. 10 (fast release, alpha=0.30).
    // Matches Climusic's viz_density release curve (inverted scale).
    void set_degradation_speed(int level);

    // 0 (independent columns) .. 10 (gentle positional neighbor blend).
    void set_viscosity(int level);

    // Clears the ring and smoothing state on track switch.
    void reset();

private:
    static constexpr int kFftSize = 2048;
    static constexpr int kMaxBands = 32;
    // Climusic runs compute_bands_locked() once per 2048-sample buffer @ 44.1 kHz.
    static constexpr float kRefDt = static_cast<float>(kFftSize) / 44100.0f;

    std::mutex mtx_; // guards ring_/ring_write_/sample_rate_ across audio/render threads
    std::array<float, kFftSize> ring_{};
    int ring_write_ = 0;
    int sample_rate_ = 44100;

    void* cfg_ = nullptr; // kiss_fftr_cfg
    std::array<float, kFftSize> hann_{};
    std::array<float, kFftSize> windowed_{};
    std::vector<char> spectrum_storage_; // avoids exposing kiss_fft_cpx in header

    std::array<float, kMaxBands> smooth_bands_{}; // 0..kDbSpan dB range, render thread only
    std::vector<float> cols_buf_;

    // Climusic reference per-step smoothing coefficients (at kRefDt).
    float attack_alpha_ = 0.55f;  // density=1 default
    float release_alpha_ = 0.24f; // degradation=8 default
    float viscosity_ = 0.075f;    // viscosity=3 default

    void compute_bands(const std::array<float, kFftSize>& ring_copy, int write_pos,
                       int sample_rate, float dtf);
};

} // namespace muisc
