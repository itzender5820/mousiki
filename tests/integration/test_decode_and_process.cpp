#include "backend/audio_pipeline/streaming_pcm.h"
#include "backend/metadata_probe/metadata_probe.h"
#include "common/process_util.h"
#include "frontend/progress_bar/waveform.h"
#include "test_harness.h"
#include <cstring>
#include <string>

using namespace muisc;
using namespace mousiki_test;

int main() {
    Suite suite("IntegrationDecodeProcess");

    suite.run("corrupt_zero_byte_and_renamed_audio_decode_safely", [](TestResult& r) {
        TempDir td;
        const std::vector<std::pair<std::string, std::string>> bad_files = {
            {"empty.mp3", ""},
            {"empty.opus", ""},
            {"empty.flac", ""},
            {"text.mp3", "This is definitely not an MP3 file."},
            {"text.flac", "fLaC_garbage_header_bytes_1234567890"},
            {"text.m4a", "not an mp4 atom at all"},
            {"truncated.wav", std::string("RIFF\x24\x00\x00\x00WAVEfmt ", 16)},
        };
        for (const auto& [name, content] : bad_files) {
            fs::path p = td.path() / name;
            write_file(p, content);
            StreamingPcm pcm;
            pcm.reserve_for_seconds(5.0, 44100);
            stream_decode_ffmpeg(p, pcm);
            expect(r, pcm.decode_done.load(), name + ": decode_done set");
            expect(r, pcm.decode_failed.load() || pcm.available.load() == 0,
                   name + ": invalid audio flags failure or yields 0 samples");
        }
    });

    suite.run("valid_truncated_wav_mid_stream", [](TestResult& r) {
        TempDir td;
        // Write a minimal RIFF/WAVE header claiming 44100 samples, but truncate after 100 bytes
        std::string wav(44 + 200, '\0');
        std::memcpy(wav.data(), "RIFF", 4);
        uint32_t riff_sz = 36 + 88200;
        std::memcpy(wav.data() + 4, &riff_sz, 4);
        std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
        uint32_t fmt_sz = 16;
        uint16_t audio_fmt = 1, channels = 1, block_align = 2, bps = 16;
        uint32_t sr = 44100, byte_rate = 88200, data_sz = 88200;
        std::memcpy(wav.data() + 16, &fmt_sz, 4);
        std::memcpy(wav.data() + 20, &audio_fmt, 2);
        std::memcpy(wav.data() + 22, &channels, 2);
        std::memcpy(wav.data() + 24, &sr, 4);
        std::memcpy(wav.data() + 28, &byte_rate, 4);
        std::memcpy(wav.data() + 32, &block_align, 2);
        std::memcpy(wav.data() + 34, &bps, 2);
        std::memcpy(wav.data() + 36, "data", 4);
        std::memcpy(wav.data() + 40, &data_sz, 4);
        fs::path p = td.path() / "trunc_mid.wav";
        write_file(p, wav);

        StreamingPcm pcm;
        pcm.reserve_for_seconds(2.0, 44100);
        stream_decode_ffmpeg(p, pcm);
        expect(r, pcm.decode_done.load(), "truncated WAV completes cleanly");
    });

    suite.run("shell_quote_and_run_capture_metacharacters_and_errors", [](TestResult& r) {
        const std::vector<std::string> payloads = {
            "",
            "simple",
            "with spaces and\ttabs",
            "single'quote'here",
            "\"$(echo INJECTED)\" `id` ; rm -rf / #",
            "backslash\\and$VAR",
        };
        for (const auto& p : payloads) {
            ProcResult res = run_capture("printf '%s' " + shell_quote(p));
            expect(r, res.ok() && res.out == p, "shell_quote round-trip failed for: " + p);
        }

        // Non-zero exit code & stderr merge
        ProcResult fail = run_capture("echo err_msg >&2; exit 42", true);
        expect(r, fail.exit_code == 42 && fail.out.find("err_msg") != std::string::npos,
               "run_capture preserves exit code and merged stderr");

        ProcResult quiet = run_capture("echo hidden >&2; exit 7", false);
        expect(r, quiet.exit_code == 7 && quiet.out.find("hidden") == std::string::npos,
               "run_capture suppresses stderr when merge_stderr=false");
    });

    suite.run("metadata_probe_on_corrupt_and_missing_files", [](TestResult& r) {
        TempDir td;
        fs::path missing = td.path() / "missing.opus";
        auto md = probe_metadata(missing, "FallbackTitle", "FallbackArtist", "local");
        expect(r, md.name == "FallbackTitle" && md.artist == "FallbackArtist",
               "missing file preserves fallbacks");
        expect(r, probe_duration_seconds(missing) < 0.0, "missing duration < 0");

        fs::path fake = td.path() / "fake.mp3";
        write_file(fake, "NOT AN MP3");
        auto md2 = probe_metadata(fake, "Fake", "", "local");
        expect(r, md2.name == "Fake" && md2.artist == "-", "corrupt file keeps fallbacks");
    });

    suite.run("decode_control_precancel_and_active_ffmpeg_cancel", [](TestResult& r) {
        TempDir td;
        // 1. Pre-cancelled DecodeControl exits immediately without marking decode_failed.
        fs::path wav = td.path() / "pre.wav";
        write_file(wav, std::string("RIFF\x24\x00\x00\x00WAVEfmt ", 16));
        StreamingPcm pcm1;
        pcm1.reserve_for_seconds(1.0, 44100);
        DecodeControl pre_ctrl;
        pre_ctrl.request_cancel();
        stream_decode_ffmpeg(wav, pcm1, nullptr, &pre_ctrl);
        expect(r, pcm1.decode_done.load(), "pre-cancelled decode marks decode_done");
        expect(r, !pcm1.decode_failed.load(), "pre-cancelled decode does not set decode_failed");
        expect(r, pre_ctrl.active_pid == -1, "no active child pid left after pre-cancel");

        // 2. Active cancel against a fallback-decoded stream cleans up child pid cleanly.
        fs::path opus = td.path() / "tone.opus";
        ProcResult gen = run_capture(
            "ffmpeg -nostdin -v error -y -f lavfi -i anullsrc=r=48000:cl=mono -t 10 -c:a libopus " +
            shell_quote(opus.string()));
        if (gen.ok()) {
            StreamingPcm pcm2;
            pcm2.reserve_for_seconds(10.0, 44100);
            DecodeControl live_ctrl;
            bool cancelled_sent = false;
            stream_decode_ffmpeg(
                opus, pcm2,
                [&](const float*, size_t) {
                    if (!cancelled_sent) {
                        cancelled_sent = true;
                        live_ctrl.request_cancel();
                    }
                },
                &live_ctrl);
            expect(r, pcm2.decode_done.load(), "cancelled opus decode marks decode_done");
            expect(r, live_ctrl.active_pid == -1, "fallback ffmpeg pid cleared and reaped");
        } else {
            expect(r, true, "ffmpeg libopus unavailable; skipping live cancel sub-check");
        }
    });

    return suite.summary();
}
