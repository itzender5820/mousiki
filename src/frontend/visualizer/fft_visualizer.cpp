#include "fft_visualizer.h"
#include "kiss_fftr.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace muisc {

namespace {

constexpr float kPi = 3.14159265358979323846f;
// Linear dB window [-68 dB, -18 dB] calibrated for Hann-windowed broadband
// music FFT bin averages so tracks breathe naturally across all 3 layers
// without pow() ceiling compression.
constexpr float kDbFloor = 68.0f;
constexpr float kDbSpan = 50.0f;

// 16 log-spaced frequency edges -> 16 half-bands mirrored to 32 total
// (exact match to Climusic src/visualizer.cpp).
constexpr float kBandEdges[17] = {
    30.0f,  50.0f,  80.0f,  120.0f, 180.0f, 250.0f, 350.0f,  500.0f,
    700.0f, 1000.0f, 1400.0f, 2000.0f, 2800.0f, 4000.0f, 5600.0f, 8000.0f, 12000.0f,
};

// Converts a per-step exponential smoothing alpha calibrated at kRefDt
// into an equivalent alpha for an arbitrary frame delta `dtf`.
float sanitize_pcm_sample(float s) {
    if (std::isnan(s)) return 0.0f;
    if (std::isinf(s)) return (s > 0.0f) ? 1.0f : -1.0f;
    return s;
}

float scale_alpha_for_dt(float alpha_ref, float dtf, float ref_dt) {
    if (!std::isfinite(dtf) || dtf <= 0.0f || !std::isfinite(ref_dt) || ref_dt <= 0.0f) {
        return 0.0f;
    }
    const float a = std::isfinite(alpha_ref) ? std::clamp(alpha_ref, 0.001f, 0.999f) : 0.1f;
    const float res = 1.0f - std::pow(1.0f - a, dtf / ref_dt);
    return std::isfinite(res) ? std::clamp(res, 0.0f, 1.0f) : 0.0f;
}

} // namespace

FftVisualizer::FftVisualizer() {
    cfg_ = kiss_fftr_alloc(kFftSize, 0, nullptr, nullptr);
    spectrum_storage_.resize(static_cast<size_t>(kFftSize / 2 + 1) * sizeof(kiss_fft_cpx));
    for (int i = 0; i < kFftSize; ++i) {
        hann_[i] = 0.5f * (1.0f - std::cos(2.0f * kPi * i / static_cast<float>(kFftSize - 1)));
    }
}

FftVisualizer::~FftVisualizer() {
    if (cfg_) {
        std::free(cfg_);
    }
}

void FftVisualizer::set_fluidity(int level) {
    level = std::clamp(level, 1, 10);
    const float t = static_cast<float>(level - 1) / 9.0f;
    // Matches Climusic density attack curve: 1 = 0.55 (responsive) -> 10 = 0.08 (ultra-fluid).
    attack_alpha_ = 0.55f - t * 0.47f;
}

void FftVisualizer::set_degradation_speed(int level) {
    level = std::clamp(level, 1, 10);
    const float t = static_cast<float>(level - 1) / 9.0f;
    // Inverted relative to fluidity so 1 = slow silky fade (0.03), 10 = crisp release (0.30),
    // spanning Climusic's exact DOWN coefficient range.
    release_alpha_ = 0.03f + t * 0.27f;
}

void FftVisualizer::set_viscosity(int level) {
    level = std::clamp(level, 0, 10);
    // Optional gentle positional neighbor blend (0 = pure Climusic independent bands).
    viscosity_ = (static_cast<float>(level) / 10.0f) * 0.25f;
}

void FftVisualizer::reset() {
    std::lock_guard<std::mutex> lk(mtx_);
    ring_.fill(0.0f);
    ring_write_ = 0;
    smooth_bands_.fill(0.0f);
    cols_buf_.clear();
}

void FftVisualizer::compute_bands(const std::array<float, kFftSize>& ring_copy, int write_pos,
                                  int sr, float dtf) {
    if (!cfg_) {
        return;
    }

    if (sr <= 0) {
        sr = 44100;
    }
    for (int i = 0; i < kFftSize; ++i) {
        const int idx = (write_pos + i) % kFftSize;
        windowed_[i] = sanitize_pcm_sample(ring_copy[idx]) * hann_[i];
    }

    const int usable_bins = kFftSize / 2;
    auto* spectrum = reinterpret_cast<kiss_fft_cpx*>(spectrum_storage_.data());
    kiss_fftr(static_cast<kiss_fftr_cfg>(cfg_), windowed_.data(), spectrum);

    const float norm_ref = static_cast<float>(kFftSize) * static_cast<float>(kFftSize);
    const float fr = static_cast<float>(sr) / static_cast<float>(kFftSize);
    constexpr int kHalf = kMaxBands / 2;

    float right[kHalf] = {};
    for (int b = 0; b < kHalf; ++b) {
        const int lo = std::clamp(static_cast<int>(kBandEdges[b] / fr), 1, usable_bins - 1);
        const int hi = std::clamp(static_cast<int>(kBandEdges[b + 1] / fr), lo + 1, usable_bins);
        float e = 0.0f;
        for (int k = lo; k < hi; ++k) {
            const float re = std::isfinite(spectrum[k].r) ? spectrum[k].r : 0.0f;
            const float im = std::isfinite(spectrum[k].i) ? spectrum[k].i : 0.0f;
            e += re * re + im * im;
        }
        if (!std::isfinite(e) || e < 0.0f) e = 0.0f;
        e /= static_cast<float>(hi - lo);
        const float db = 10.0f * std::log10(e / norm_ref + 1e-12f);
        if (std::isnan(db)) {
            right[b] = 0.0f;
        } else if (std::isinf(db)) {
            right[b] = (db > 0.0f) ? kDbSpan : 0.0f;
        } else {
            right[b] = std::clamp(db + kDbFloor, 0.0f, kDbSpan);
        }
    }

    // Mirror: bass sits at center, treble falls naturally toward both edges.
    float full[kMaxBands];
    for (int i = 0; i < kHalf; ++i) {
        full[i] = right[kHalf - 1 - i];
        full[kHalf + i] = right[i];
    }

    // dt-normalized asymmetric exponential smoothing (Climusic UP/DOWN math, no overshoot).
    const float up = scale_alpha_for_dt(attack_alpha_, dtf, kRefDt);
    const float down = scale_alpha_for_dt(release_alpha_, dtf, kRefDt);
    for (int b = 0; b < kMaxBands; ++b) {
        if (!std::isfinite(smooth_bands_[b])) smooth_bands_[b] = 0.0f;
        const float target = std::isfinite(full[b]) ? std::clamp(full[b], 0.0f, kDbSpan) : 0.0f;
        const float a = (target > smooth_bands_[b]) ? up : down;
        const float next = smooth_bands_[b] * (1.0f - a) + target * a;
        smooth_bands_[b] = std::isfinite(next) ? std::clamp(next, 0.0f, kDbSpan) : 0.0f;
    }
}

void FftVisualizer::push_samples(const float* samples, size_t count, int sample_rate) {
    if (!samples || count == 0) return;
    std::lock_guard<std::mutex> lk(mtx_);
    if (sample_rate > 0) {
        sample_rate_ = sample_rate;
    }
    for (size_t i = 0; i < count; ++i) {
        ring_[ring_write_] = sanitize_pcm_sample(samples[i]);
        ring_write_ = (ring_write_ + 1) % kFftSize;
    }
}

std::vector<int> FftVisualizer::compute_bars(int num_bars, double dt) {
    std::vector<int> bars(std::max(0, num_bars), 0);
    if (num_bars <= 0) {
        return bars;
    }

    std::array<float, kFftSize> ring_copy{};
    int write_pos = 0;
    int sr = 44100;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        ring_copy = ring_;
        write_pos = ring_write_;
        sr = sample_rate_;
    }

    const float dtf = std::isfinite(dt) ? static_cast<float>(std::clamp(dt, 0.0, 0.5)) : 0.0f;
    compute_bands(ring_copy, write_pos, sr, dtf);

    // Cosine interpolation across mirrored 32 bands (exact match to Climusic's
    // interpolate_cols()): C1-continuous, eliminates linear bucket kinks.
    if (static_cast<int>(cols_buf_.size()) != num_bars) {
        cols_buf_.assign(num_bars, 0.0f);
    }
    auto band_cx = [&](int b) {
        return (static_cast<float>(b) + 0.5f) / static_cast<float>(kMaxBands) *
               static_cast<float>(num_bars);
    };

    for (int col = 0; col < num_bars; ++col) {
        const float cx = static_cast<float>(col) + 0.5f;
        int bl = 0;
        for (int b = 0; b < kMaxBands; ++b) {
            if (band_cx(b) <= cx) {
                bl = b;
            }
        }
        const int br = std::min(bl + 1, kMaxBands - 1);
        const float xl = band_cx(bl);
        const float xr = band_cx(br);
        const float t = (xr > xl) ? std::clamp((cx - xl) / (xr - xl), 0.0f, 1.0f) : 0.0f;
        const float tc = (1.0f - std::cos(t * kPi)) * 0.5f;
        const float val = smooth_bands_[bl] * (1.0f - tc) + smooth_bands_[br] * tc;
        // Pure linear normalized dB over [-68, -18] dB — no pow() compression or edge clamping.
        cols_buf_[col] = std::isfinite(val) ? std::clamp(val / kDbSpan, 0.0f, 1.0f) : 0.0f;
    }

    // Optional positional neighbor blend (no velocity state, zero oscillation).
    if (viscosity_ > 0.0f && num_bars > 2) {
        float prev = cols_buf_[0];
        for (int i = 0; i < num_bars; ++i) {
            const float cur = cols_buf_[i];
            const float left = (i > 0) ? prev : cur;
            const float right = (i < num_bars - 1) ? cols_buf_[i + 1] : cur;
            prev = cur;
            const float blended = cur * (1.0f - viscosity_) + (left + right) * 0.5f * viscosity_;
            cols_buf_[i] = std::isfinite(blended) ? std::clamp(blended, 0.0f, 1.0f) : 0.0f;
        }
    }

    for (int i = 0; i < num_bars; ++i) {
        const float norm = std::isfinite(cols_buf_[i]) ? std::clamp(cols_buf_[i], 0.0f, 1.0f) : 0.0f;
        bars[i] = std::clamp(static_cast<int>(std::round(norm * static_cast<float>(kMaxLevel))),
                             0, kMaxLevel);
    }
    return bars;
}

} // namespace muisc
