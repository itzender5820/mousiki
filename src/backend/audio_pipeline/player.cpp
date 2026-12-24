#include "player.h"
#include "audio_backend.h"
#include "common/logging/console_log.h"
#include <algorithm>
#include <cstring>

namespace muisc {

Player::Player() = default;
Player::~Player() { stop(); }

void Player::data_callback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frame_count) {
    Player* self = static_cast<Player*>(device->pUserData);
    float* out = static_cast<float*>(output);

    if (!self || !self->pcm_ || self->paused_.load()) {
        std::memset(out, 0, frame_count * sizeof(float));
        return;
    }

    StreamingPcm& pcm = *self->pcm_;
    long long cur = self->cursor_frames_.load();
    float gain = self->gain_.load();
    // Acquire-load: pairs with the release-store in StreamingPcm::append(),
    // guaranteeing every index below `avail` was fully written by the
    // decode thread before we read it here.
    size_t avail = pcm.available.load(std::memory_order_acquire);

    for (ma_uint32 i = 0; i < frame_count; ++i) {
        long long idx = cur + static_cast<long long>(i);
        out[i] = (idx >= 0 && static_cast<size_t>(idx) < avail) ? pcm.sample_at(static_cast<size_t>(idx)) * gain : 0.0f;
    }

    // Feed pre-gain PCM so volume/mute changes do not squash or kill the spectrum,
    // matching Climusic's AudioEngine/Visualizer tap.
    if (self->fft_sink_) {
        float raw[256];
        ma_uint32 off = 0;
        while (off < frame_count) {
            ma_uint32 n = std::min<ma_uint32>(256, frame_count - off);
            for (ma_uint32 i = 0; i < n; ++i) {
                long long idx = cur + static_cast<long long>(off + i);
                raw[i] = (idx >= 0 && static_cast<size_t>(idx) < avail)
                             ? pcm.sample_at(static_cast<size_t>(idx))
                             : 0.0f;
            }
            self->fft_sink_->push_samples(raw, n, self->sample_rate_);
            off += n;
        }
    }

    long long new_cur = cur + static_cast<long long>(frame_count);
    // Only truly "finished" once decode is done AND playback has caught
    // all the way up to everything it ever produced — not just the
    // current available count, which may still be growing while we play.
    if (pcm.decode_done.load() &&
        new_cur >= 0 && static_cast<size_t>(new_cur) >= pcm.available.load(std::memory_order_acquire)) {
        self->finished_.store(true);
    }
    self->cursor_frames_.store(new_cur);
}

bool Player::play(std::shared_ptr<StreamingPcm> pcm, double start_sec, int volume_pct,
                   FftVisualizer* fft_sink, bool start_paused) {
    stop();
    if (!pcm) return false;

    if (!context_ready_) {
        context_ready_ = init_platform_audio_context(context_);
        // Not fatal if this fails — ma_device_init(nullptr, ...) below
        // falls back to miniaudio's own default backend selection.
    }

    pcm_ = std::move(pcm);
    fft_sink_ = fft_sink;
    sample_rate_ = pcm_->sample_rate > 0 ? pcm_->sample_rate : 44100;
    volume_pct_ = std::clamp(volume_pct, 0, 100);
    gain_.store(volume_pct_ / 100.0f);
    finished_.store(false);
    paused_.store(start_paused);
    cursor_frames_.store(static_cast<long long>(std::max(0.0, start_sec) * sample_rate_));

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 1;
    cfg.sampleRate = static_cast<ma_uint32>(sample_rate_);
    cfg.dataCallback = data_callback;
    cfg.pUserData = this;

    ma_context* ctx = context_ready_ ? &context_ : nullptr;
    ma_result init_res = ma_device_init(ctx, &cfg, &device_);
    if (init_res != MA_SUCCESS) {
        pcm_.reset();
        ConsoleLog::instance().log_verbose(
            format_error(ErrorCode::AUD200, std::string("ma_device_init failed: ") + ma_result_description(init_res)));
        return false;
    }
    ma_result start_res = ma_device_start(&device_);
    if (start_res != MA_SUCCESS) {
        ma_device_uninit(&device_);
        pcm_.reset();
        ConsoleLog::instance().log_verbose(
            format_error(ErrorCode::AUD200, std::string("ma_device_start failed: ") + ma_result_description(start_res)));
        return false;
    }
    ConsoleLog::instance().log_verbose(
        std::string("audio: device started, backend=") + ma_get_backend_name(device_.pContext->backend) +
        ", rate=" + std::to_string(sample_rate_) + "Hz");

    device_ready_ = true;
    return true;
}

void Player::pause() { paused_.store(true); }
void Player::resume() { paused_.store(false); }

void Player::seek_relative(double delta_sec) {
    if (!pcm_) return;
    long long delta_frames = static_cast<long long>(delta_sec * sample_rate_);
    long long cur = cursor_frames_.load();
    // Clamp against reserved capacity (the eventual max), not the
    // currently-decoded amount — seeking a bit ahead of what's decoded
    // so far is fine, it just plays silence until decode catches up.
    long long cap = static_cast<long long>(std::max(pcm_->available.load(std::memory_order_acquire),
                                                    pcm_->capacity()));
    long long next = std::clamp<long long>(cur + delta_frames, 0, cap);
    cursor_frames_.store(next);
    if (next < cap) finished_.store(false);
}

void Player::set_volume(int volume_pct) {
    volume_pct_ = std::clamp(volume_pct, 0, 100);
    gain_.store(volume_pct_ / 100.0f);
}

double Player::poll_elapsed() const {
    if (sample_rate_ <= 0) return 0.0;
    return static_cast<double>(cursor_frames_.load()) / sample_rate_;
}

void Player::stop() {
    if (device_ready_) {
        ma_device_uninit(&device_);
        device_ready_ = false;
    }
    pcm_.reset();
    fft_sink_ = nullptr;
}

} // namespace muisc
