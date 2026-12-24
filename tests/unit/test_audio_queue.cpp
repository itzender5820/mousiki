#include "backend/audio_pipeline/native_duration.h"
#include "backend/audio_pipeline/player.h"
#include "backend/audio_pipeline/streaming_pcm.h"
#include "backend/online_music/local_source.h"
#include "frontend/progress_bar/waveform.h"
#include "frontend/visualizer/fft_visualizer.h"
#include "test_harness.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

using namespace muisc;
using namespace mousiki_test;

static void push_be32(std::string& b, uint32_t v) {
    b.push_back(static_cast<char>((v >> 24) & 0xFF));
    b.push_back(static_cast<char>((v >> 16) & 0xFF));
    b.push_back(static_cast<char>((v >> 8) & 0xFF));
    b.push_back(static_cast<char>(v & 0xFF));
}
static void push_be64(std::string& b, uint64_t v) {
    push_be32(b, static_cast<uint32_t>(v >> 32));
    push_be32(b, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
}

int main() {
    Suite suite("AudioQueue");

    suite.run("streaming_pcm_reserve_grow_cap_and_concurrent_spsc", [](TestResult& r) {
        StreamingPcm pcm;
        pcm.reserve_for_seconds(-5.0, 44100);
        expect(r, pcm.capacity() >= 44100UL * 5, "negative duration reserves >=5s floor");

        // Dynamic growth past duration * 1.25 without dropping samples.
        StreamingPcm dyn(256 * 1024);
        dyn.reserve_for_seconds(1.0, 8000);
        std::vector<float> extra(100000, 0.25f);
        size_t wrote = dyn.append(extra.data(), extra.size());
        expect(r, wrote == extra.size() && !dyn.capacity_exceeded.load(),
               "dynamic growth keeps all samples beyond 1.25x duration");
        expect(r, dyn.size() == extra.size(), "size tracks all appended frames");

        // Hard safety cap triggers explicit MSK-DEC203 error.
        StreamingPcm capped(8192);
        std::vector<float> big(12000, 0.5f);
        size_t w2 = capped.append(big.data(), big.size());
        expect(r, w2 == 8192 && capped.size() == 8192, "append stops at hard safety cap");
        expect(r, capped.capacity_exceeded.load(), "capacity_exceeded diagnostic set");
        expect(r, capped.error_code.load() == ErrorCode::DEC203, "MSK-DEC203 recorded at safety cap");

        // Concurrent SPSC producer/consumer sanity check (catches data races under ASan/TSan).
        StreamingPcm live;
        live.reserve_for_seconds(1.0, 44100);
        std::atomic<bool> bad{false};
        std::thread prod([&]() {
            std::vector<float> chunk(256, 1.0f);
            for (int i = 0; i < 100; ++i) {
                live.append(chunk.data(), chunk.size());
            }
            live.decode_done.store(true, std::memory_order_release);
        });
        std::thread cons([&]() {
            while (!live.decode_done.load(std::memory_order_acquire)) {
                size_t n = live.available.load(std::memory_order_acquire);
                if (n > 0 && live.sample_at(n - 1) != 1.0f) bad.store(true);
            }
            size_t final_n = live.available.load(std::memory_order_acquire);
            if (final_n != 25600) bad.store(true);
        });
        prod.join();
        cons.join();
        expect(r, !bad.load(), "concurrent SPSC reads see initialized samples and exact final count");
    });

    suite.run("native_duration_corrupt_empty_renamed_and_boundaries", [](TestResult& r) {
        TempDir td;
        // Missing & directory
        expect(r, probe_duration_native(td.path() / "nope.mp3") == 0, "missing -> 0");
        expect(r, probe_duration_native(td.path()) == 0, "directory -> 0");

        // 0-byte renamed audio files
        for (const char* ext : {".mp3", ".flac", ".m4a", ".opus", ".ogg", ".wav"}) {
            fs::path p = td.path() / (std::string("empty") + ext);
            write_file(p, "");
            expect(r, probe_duration_native(p) == 0, std::string("0-byte ") + ext + " -> 0");
        }

        // Plain text renamed to audio extensions
        const std::string junk = "NOT AUDIO DATA AT ALL 1234567890" + std::string(4096, 'X');
        for (const char* ext : {".mp3", ".flac", ".m4a", ".opus", ".ogg"}) {
            fs::path p = td.path() / (std::string("fake") + ext);
            write_file(p, junk);
            expect(r, probe_duration_native(p) == 0, std::string("fake text ") + ext + " -> 0");
        }

        // MP4 atom_size == 0 (to EOF), atom_size == 4 (< 8), atom_size == 1 truncated, timescale == 0
        {
            std::string box;
            push_be32(box, 0);
            box += "moov";
            push_be32(box, 40);
            box += "mvhd";
            std::string mvhd(32, '\0');
            box += mvhd; // version=0, timescale=0 -> must return 0 (no div-by-zero!)
            fs::path p = td.path() / "zero_timescale.m4a";
            write_file(p, box);
            expect(r, probe_duration_native(p) == 0, "MP4 timescale=0 -> 0 (no div/0)");
        }
        {
            std::string box;
            push_be32(box, 1);
            box += "moov";
            push_be64(box, 12); // < 16 header
            fs::path p = td.path() / "bad_ext.mp4";
            write_file(p, box);
            expect(r, probe_duration_native(p) == 0, "MP4 ext size < 16 -> 0");
        }
        {
            // FLAC with sample_rate == 0 (must not divide by zero!)
            std::string flac(42, '\0');
            std::memcpy(flac.data(), "fLaC", 4);
            fs::path p = td.path() / "zero_sr.flac";
            write_file(p, flac);
            expect(r, probe_duration_native(p) == 0, "FLAC sample_rate=0 -> 0 (no div/0)");
        }
        {
            // OGG with Vorbis magic and sample_rate == 0 (must not divide by zero!)
            std::string ogg(128, '\0');
            std::memcpy(ogg.data(), "OggS", 4);
            ogg[28] = 0x01;
            std::memcpy(ogg.data() + 29, "vorbis", 6);
            std::memcpy(ogg.data() + 80, "OggS", 4);
            uint64_t g = 44100ULL * 60ULL;
            std::memcpy(ogg.data() + 86, &g, 8);
            fs::path p = td.path() / "zero_sr.ogg";
            write_file(p, ogg);
            expect(r, probe_duration_native(p) > 0, "OGG Vorbis sr=0 falls back safely without div/0");
        }
        {
            // MP3 with ID3 tag claiming gigantic tag_size past EOF
            std::string mp3(128, '\0');
            mp3[0] = 'I'; mp3[1] = 'D'; mp3[2] = '3';
            mp3[6] = 0x7F; mp3[7] = 0x7F; mp3[8] = 0x7F; mp3[9] = 0x7F;
            fs::path p = td.path() / "huge_id3.mp3";
            write_file(p, mp3);
            expect(r, probe_duration_native(p) == 0, "MP3 huge ID3 offset past EOF -> 0");
        }
    });

    suite.run("waveform_quantizer_and_streaming_builder_boundaries", [](TestResult& r) {
        // Out-of-range levels
        for (int lvl : {-10, 0, 5, 6, 99}) {
            auto c = WaveformQuantizer::get_column(lvl);
            expect(r, !c.mid.empty(), "get_column(" + std::to_string(lvl) + ") returns valid glyphs");
        }

        // Empty PCM, 0/negative resolution, single sample, all-zero, NaN/Inf
        expect(r, WaveformQuantizer::generate_high_res_envelope({}, 128).size() == 128,
               "empty PCM returns zeroed envelope of requested size");
        expect(r, WaveformQuantizer::generate_high_res_envelope({0.1f}, 0).empty(),
               "resolution=0 returns empty");
        expect(r, WaveformQuantizer::generate_high_res_envelope({0.1f}, -4).size() == 0,
               "negative resolution returns empty");
        auto zero_env = WaveformQuantizer::generate_high_res_envelope(std::vector<float>(1000, 0.0f), 64);
        expect(r, zero_env.size() == 64 && zero_env[0] == 0.0f, "silence envelope stays zero");

        std::vector<float> nan_pcm(64, std::numeric_limits<float>::quiet_NaN());
        auto nan_env = WaveformQuantizer::generate_high_res_envelope(nan_pcm, 16);
        expect(r, nan_env.size() == 16, "NaN PCM does not crash");

        // resample_for_ui boundaries
        expect(r, WaveformQuantizer::resample_for_ui({}, 20).size() == 20, "empty model -> zero bars");
        expect(r, WaveformQuantizer::resample_for_ui(zero_env, 0).empty(), "width=0 -> empty");
        expect(r, WaveformQuantizer::resample_for_ui(zero_env, -5).empty(), "negative width -> empty");

        // step_progressive_levels: empty targets, resize mid-reveal, rapid growth/shrink
        std::vector<int> disp;
        float front = 0.0f;
        WaveformQuantizer::step_progressive_levels(disp, {}, front, 0);
        expect(r, disp.empty() && front == 0.0f, "empty targets clears display");

        std::vector<int> targets = {1, 2, 5, 3, 2, 4};
        WaveformQuantizer::step_progressive_levels(disp, targets, front, 2, 1.0f);
        expect(r, disp.size() == 6 && disp[0] == 1 && disp[1] == 0 && disp[2] == 0,
               "step 1 unlocks col 0 only");
        WaveformQuantizer::step_progressive_levels(disp, targets, front, 6, 1.0f);
        expect(r, disp[0] == 1 && disp[1] == 1 && disp[2] == 0,
               "step 2 advances col 0/1 by at most +1");
        // Terminal resize mid-animation (6 -> 12 -> 3)
        std::vector<int> wide(12, 3);
        WaveformQuantizer::step_progressive_levels(disp, wide, front, 12, 1.0f);
        expect(r, disp.size() == 12, "resize 6->12 resamples cleanly");
        std::vector<int> narrow(3, 2);
        WaveformQuantizer::step_progressive_levels(disp, narrow, front, 3, 1.0f);
        expect(r, disp.size() == 3, "resize 12->3 resamples cleanly");

        // StreamingWaveformBuilder disabled & partial push
        StreamingWaveformBuilder disabled(0, 0, true);
        expect(r, !disabled.enabled() && !disabled.push_samples(nan_pcm.data(), 4) &&
                      disabled.build_envelope().empty(),
               "disabled builder safe no-op");
        StreamingWaveformBuilder builder(8, 80, true);
        std::vector<float> tone(40, 0.5f);
        bool pub = builder.push_samples(tone.data(), tone.size(), 0);
        expect(r, pub && builder.decoded_fraction() == 0.5f && builder.build_envelope().size() == 8,
               "streaming builder publishes partial envelope");
        expect(r, builder.push_samples(nullptr, 100) == false, "nullptr samples rejected safely");
    });

    suite.run("fft_visualizer_extreme_inputs_and_rapid_reset", [](TestResult& r) {
        FftVisualizer fft;
        expect(r, fft.compute_bars(0, 0.04).empty(), "0 bars -> empty");
        expect(r, fft.compute_bars(-10, 0.04).empty(), "negative bars -> empty");

        fft.set_fluidity(-100);
        fft.set_fluidity(100);
        fft.set_degradation_speed(-100);
        fft.set_degradation_speed(100);
        fft.set_viscosity(-10);
        fft.set_viscosity(100);

        // Push zero-rate, negative dt, huge dt, NaN samples, and reset rapidly
        std::vector<float> bad(512, std::numeric_limits<float>::quiet_NaN());
        fft.push_samples(bad.data(), bad.size(), 0);
        auto b1 = fft.compute_bars(32, -1.0);
        expect(r, b1.size() == 32, "NaN/zero-sr/neg-dt does not crash");
        for (int v : b1) {
            expect(r, v >= 0 && v <= FftVisualizer::kMaxLevel, "bar clamped within [0, kMaxLevel]");
        }
        std::vector<float> sine(2048, 0.0f);
        for (size_t i = 0; i < sine.size(); ++i) sine[i] = std::sin(2.0f * 3.14159f * 440.0f * i / 44100.0f);
        for (int i = 0; i < 20; ++i) {
            fft.push_samples(sine.data(), sine.size(), 44100);
            auto bars = fft.compute_bars(48, 0.04);
            expect(r, bars.size() == 48, "valid bars count under rapid push/reset");
            fft.reset();
        }
        auto after_reset = fft.compute_bars(16, 100.0);
        bool all_zero = true;
        for (int v : after_reset) if (v != 0) all_zero = false;
        expect(r, all_zero, "after reset all bars are 0");
    });

    suite.run("local_source_empty_broken_symlink_and_loop", [](TestResult& r) {
        TempDir td;
        LocalSource src;
        expect(r, src.scan({(td.path() / "missing").string()}).empty(), "missing root -> empty");

        fs::path empty_dir = td.path() / "empty";
        fs::create_directories(empty_dir);
        expect(r, src.scan({empty_dir.string()}).empty(), "empty dir -> empty");

        // Broken symlink & valid symlink deduplication + case-insensitive ext
        fs::path lib = td.path() / "lib";
        fs::create_directories(lib / "sub");
        write_file(lib / "sub" / "Track.MP3", "abc");
        fs::create_symlink(lib / "missing_target.mp3", lib / "broken.mp3");
        fs::create_symlink(lib / "sub" / "Track.MP3", lib / "dup.mp3");
        // Directory symlink loop (must not hang!)
        fs::create_symlink(lib, lib / "sub" / "loop");

        std::atomic<bool> stop{false};
        auto tracks = src.scan({lib.string()});
        expect(r, tracks.size() == 1, "dedupes symlink and skips broken symlink (got " + std::to_string(tracks.size()) + ")");

        // Immediate stop flag exits cleanly
        stop.store(true);
        size_t seen = 0;
        src.scan_incremental({lib.string()}, [&](LocalTrack) { ++seen; }, &stop);
        expect(r, seen == 0, "stop_flag cancels scan immediately");

        // Non-ASCII UTF-8 find (exercises unsigned char tolower fix)
        write_file(lib / "Café_über.FLAC", "xyz");
        expect(r, src.find("caf", {lib.string()}).has_value(), "UTF-8 title find succeeds");
    });

    suite.run("player_safe_controls_without_device", [](TestResult& r) {
        Player p;
        // All operations with null pcm_ / no device must be safe no-ops
        p.pause();
        expect(r, p.is_paused(), "pause toggles flag");
        p.resume();
        expect(r, !p.is_paused(), "resume toggles flag");
        p.set_volume(-50);
        expect(r, p.volume() == 0, "volume clamped >= 0");
        p.set_volume(250);
        expect(r, p.volume() == 100, "volume clamped <= 100");
        p.seek_relative(-9999.0);
        p.seek_relative(9999.0);
        p.clear_finished();
        expect(r, !p.finished(), "clear_finished works");
        expect(r, p.poll_elapsed() == 0.0, "poll_elapsed starts at 0");
        expect(r, !p.play(nullptr, 0.0, 50), "play(nullptr) returns false");
        p.stop();
        p.stop(); // idempotent double stop
    });

    return suite.summary();
}
