#include "backend/cache_management/cache_manager.h"
#include "backend/cache_management/quickstart_cache.h"
#include "backend/snapshot/snapshot.h"
#include "test_harness.h"
#include <clocale>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <sys/stat.h>

using namespace muisc;
using namespace mousiki_test;

static std::string make_valid_clip_bytes(const std::string& path, double start_sec,
                                         uint64_t total_sec, uint64_t sample_count,
                                         uint32_t sr = 44100) {
    std::string out;
    out.append("MSKQSPC1", 8);
    auto append_pod = [&](const auto& v) {
        out.append(reinterpret_cast<const char*>(&v), sizeof(v));
    };
    auto append_str = [&](const std::string& s) {
        uint32_t len = static_cast<uint32_t>(s.size());
        append_pod(len);
        out.append(s);
    };
    uint8_t is_local = 1;
    append_pod(sr);
    append_pod(start_sec);
    append_pod(total_sec);
    append_pod(is_local);
    append_str(path);
    append_str("");
    append_str("Test Song");
    append_str("Artist");
    append_str("-");
    append_str("WAV");
    append_str("44.1 kHz");
    append_str("1.00MB");
    append_str("2026");
    append_pod(sample_count);
    for (uint64_t i = 0; i < sample_count; ++i) {
        float f = 0.25f;
        append_pod(f);
    }
    return out;
}

int main() {
    std::setlocale(LC_ALL, "C");
    std::setlocale(LC_NUMERIC, "C");
    EnvUnsetGuard xdg_cfg("XDG_CONFIG_HOME");
    EnvUnsetGuard xdg_cache("XDG_CACHE_HOME");
    EnvUnsetGuard xdg_data("XDG_DATA_HOME");

    Suite suite("QuickstartXDG");

    suite.run("resume_clip_missing_empty_truncated_garbage_bitflip", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        QuickstartClip clip;

        // Missing
        expect(r, !load_quickstart_clip(clip), "missing resume_clip.bin returns false");

        // 0-byte
        write_file(quickstart_clip_path(), "");
        expect(r, !load_quickstart_clip(clip), "0-byte resume_clip.bin returns false");

        // Truncated header (4 bytes)
        write_file(quickstart_clip_path(), "MSKQ");
        expect(r, !load_quickstart_clip(clip), "truncated header returns false");

        // Valid magic, truncated mid-struct
        std::string valid = make_valid_clip_bytes("/tmp/song.wav", 1.0, 100, 128);
        for (size_t cut : {8UL, 10UL, 16UL, 24UL, 40UL, valid.size() - 1}) {
            write_file(quickstart_clip_path(), valid.substr(0, cut));
            expect(r, !load_quickstart_clip(clip),
                   "truncated clip at byte " + std::to_string(cut) + " rejected");
        }

        // Random garbage bytes
        std::mt19937 rng(42);
        std::string garbage(2048, '\0');
        for (char& c : garbage) c = static_cast<char>(rng() & 0xFF);
        write_file(quickstart_clip_path(), garbage);
        expect(r, !load_quickstart_clip(clip), "random garbage rejected");

        // Bit-flipped magic bytes (every single bit in first 8 bytes)
        for (size_t b = 0; b < 8; ++b) {
            std::string flipped = valid;
            flipped[b] = static_cast<char>(flipped[b] ^ 0x01);
            write_file(quickstart_clip_path(), flipped);
            expect(r, !load_quickstart_clip(clip),
                   "bit-flipped magic byte " + std::to_string(b) + " rejected");
        }
    });

    suite.run("resume_clip_extreme_sample_rate_len_and_start_sec", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        QuickstartClip clip;

        // sr = 0 and sr = 192001
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", 0.0, 10, 8, 0));
        expect(r, !load_quickstart_clip(clip), "sr=0 rejected");
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", 0.0, 10, 8, 192001));
        expect(r, !load_quickstart_clip(clip), "sr=192001 rejected");

        // Negative start_sec
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", -1.5, 10, 8));
        expect(r, !load_quickstart_clip(clip), "negative start_sec rejected");

        // NaN start_sec
        write_file(quickstart_clip_path(),
                   make_valid_clip_bytes("/tmp/a.wav", std::numeric_limits<double>::quiet_NaN(), 10, 8));
        expect(r, !load_quickstart_clip(clip), "NaN start_sec rejected");

        // Inf start_sec
        write_file(quickstart_clip_path(),
                   make_valid_clip_bytes("/tmp/a.wav", std::numeric_limits<double>::infinity(), 10, 8));
        expect(r, !load_quickstart_clip(clip), "Inf start_sec rejected");

        // start_sec > total_sec (accepted or rejected? check!)
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", 999.0, 10, 8));
        bool loaded_past_end = load_quickstart_clip(clip);
        expect(r, !loaded_past_end,
               "start_sec (999) > total_sec (10) rejected cleanly (currently accepted)");

        // start_sec == total_sec (exact EOF)
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", 10.0, 10, 8));
        expect(r, load_quickstart_clip(clip), "exact EOF clip parses without crash");

        // sample_count == 0
        write_file(quickstart_clip_path(), make_valid_clip_bytes("/tmp/a.wav", 0.0, 10, 0));
        expect(r, !load_quickstart_clip(clip), "sample_count=0 rejected");

        // Oversized sample_count header (no actual bytes -> must reject without huge alloc!)
        {
            std::string huge = make_valid_clip_bytes("/tmp/a.wav", 0.0, 10, 8);
            uint64_t bad_count = 0xFFFFFFFFULL;
            std::memcpy(&huge[huge.size() - 8 * sizeof(float) - sizeof(uint64_t)],
                        &bad_count, sizeof(bad_count));
            write_file(quickstart_clip_path(), huge);
            expect(r, !load_quickstart_clip(clip), "oversized sample_count rejected without OOM");
        }
    });

    suite.run("data_cache_corrupt_escaping_and_stat_edge_cases", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        std::vector<QuickstartEntry> out;

        expect(r, !load_quickstart_cache(out), "missing data.cache returns false");

        write_file(quickstart_cache_path(), "");
        expect(r, !load_quickstart_cache(out), "empty data.cache returns false");

        write_file(quickstart_cache_path(), "WRONG-MAGIC\n/a\tb\tc\td\t1\t2\t3\n");
        expect(r, !load_quickstart_cache(out), "bad header rejected");

        write_file(quickstart_cache_path(),
                   "MSK-QS-1\n"
                   "too\tfew\tfields\n"
                   "\ttitle\tfolder\tartist\t1\t2\t3\n"
                   "/bad/num\tt\tf\ta\tNaN_x\t10\t20\n"
                   "/good/path\\t1\tTitle\\nLine\tFolder\\\\Sub\tArt\\rist\t12.5\t4096\t1700000000\n");
        expect(r, load_quickstart_cache(out), "valid header with mixed bad lines loads");
        expect(r, out.size() == 1, "only valid line kept (got " + std::to_string(out.size()) + ")");
        if (out.size() == 1) {
            expect(r, out[0].path == "/good/path\t1", "escaped tab round-tripped");
            expect(r, out[0].title == "Title\nLine", "escaped newline round-tripped");
            expect(r, out[0].folder == "Folder\\Sub", "escaped backslash round-tripped");
            expect(r, out[0].artist == "Art\rist", "escaped CR round-tripped");
            expect(r, out[0].duration_sec == 12.5, "float duration parsed");
        }

        // stat_file_sig on missing, directory, and regular file
        uint64_t sz = 0;
        int64_t mt = 0;
        expect(r, !stat_file_sig(td.path() / "missing.wav", sz, mt), "stat_file_sig rejects missing");
        expect(r, !stat_file_sig(td.path(), sz, mt), "stat_file_sig rejects directory");
        fs::path reg = td.path() / "f.wav";
        write_file(reg, "12345");
        expect(r, stat_file_sig(reg, sz, mt) && sz == 5, "stat_file_sig succeeds on regular file");

        // Round-trip save_quickstart_cache with special characters
        QuickstartEntry e;
        e.path = "/tmp/a\tb\nc\\d.wav";
        e.title = "Song\r\nTitle";
        e.folder = "Dir";
        e.artist = "Art";
        e.duration_sec = 99.75;
        e.file_size = 55;
        e.mtime_sec = 123456;
        expect(r, save_quickstart_cache({e}), "save_quickstart_cache succeeds");
        expect(r, load_quickstart_cache(out) && out.size() == 1 && out[0].path == e.path &&
                      out[0].title == e.title,
               "data.cache escapes round-trip");
    });

    suite.run("unwritable_chmod_000_directories_leave_no_stale_tmp", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());

        fs::path cache_root = td.path() / ".cache";
        fs::create_directories(cache_root);
        chmod(cache_root.c_str(), 0500); // non-writable (cannot create subdirs)

        // Note: if running as root, chmod 0500 won't deny writes; skip check if euid == 0.
        if (geteuid() != 0) {
            QuickstartClip clip;
            clip.sample_rate = 44100;
            clip.start_sec = 1.0;
            clip.total_sec = 10;
            clip.samples.assign(100, 0.1f);
            expect(r, !save_quickstart_clip(clip), "save_quickstart_clip returns false on unwritable dir");
            expect(r, !save_quickstart_cache({{"/a.wav", "t", "f", "a", 1.0, 1, 1}}),
                   "save_quickstart_cache returns false on unwritable dir");
            SnapshotData unwritable_snap;
            unwritable_snap.has_now_playing = true;
            unwritable_snap.now_playing = {true, "/a.wav", "", "t", "a"};
            unwritable_snap.position_sec = 1.0;
            save_snapshot(unwritable_snap);
            expect(r, !fs::exists(snapshot_path()), "snapshot not created in unwritable dir");
            expect(r, !fs::exists(snapshot_path().string() + ".tmp"), "no stale snapshot .tmp");
            expect(r, !fs::exists(quickstart_clip_path().string() + ".tmp"), "no stale clip .tmp");
            expect(r, !fs::exists(quickstart_cache_path().string() + ".tmp"), "no stale cache .tmp");
        }
        chmod(cache_root.c_str(), 0700);
    });

    suite.run("snapshot_corrupt_empty_negative_and_roundtrip", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        SnapshotData s;

        expect(r, !load_snapshot(s), "missing snapshot returns false");
        write_file(snapshot_path(), "");
        expect(r, !load_snapshot(s), "0-byte snapshot returns false");
        write_file(snapshot_path(), "{not json");
        expect(r, !load_snapshot(s), "corrupt snapshot returns false");
        write_file(snapshot_path(), "[]");
        expect(r, !load_snapshot(s), "array root snapshot returns false");
        write_file(snapshot_path(), "{\"volume\": 50}");
        expect(r, !load_snapshot(s), "snapshot with no now_playing and empty queue rejected");

        // Round-trip valid snapshot with extreme position/volume values
        SnapshotData src;
        src.has_now_playing = true;
        src.now_playing = {true, "/tmp/song \"1\".wav", "", "Title\n", "Artist\\"};
        src.position_sec = -10.5;
        src.volume = 999;
        src.play_mode = 99;
        src.muted = true;
        src.queue.push_back({false, "", "abc123", "YT Track", "Uploader"});
        save_snapshot(src);
        expect(r, load_snapshot(s), "saved snapshot reloads");
        expect(r, s.has_now_playing && s.now_playing.title == "Title\n", "snapshot escapes round-trip");
        expect(r, s.queue.size() == 1 && s.queue[0].video_id == "abc123", "snapshot queue round-trip");

        delete_snapshot();
        expect(r, !fs::exists(snapshot_path()), "delete_snapshot removes file");
    });

    suite.run("cache_manager_sanitize_edge_cases", [](TestResult& r) {
        expect(r, CacheManager::sanitize("") == "untitled", "empty -> untitled");
        expect(r, CacheManager::sanitize("///\\\\\\:*?\"<>|") == "untitled", "only illegal chars -> untitled");
        expect(r, CacheManager::sanitize("...  .. ") == "untitled", "only dots/spaces -> untitled");
        expect(r, CacheManager::sanitize("  song.mp3..  ") == "song.mp3", "trims outer spaces and dots");
        std::string embedded_nul = std::string("a\0b", 3);
        expect(r, CacheManager::sanitize(embedded_nul) == "ab", "embedded NUL stripped");
        std::string four_byte;
        for (int i = 0; i < 60; ++i) four_byte += "\xF0\x9F\x8E\xB5"; // 240 bytes of 🎵
        std::string cut = CacheManager::sanitize(four_byte);
        expect(r, cut.size() <= 200 && (cut.size() % 4) == 0, "4-byte UTF-8 truncation preserves boundary");
        std::string two_byte;
        for (int i = 0; i < 120; ++i) two_byte += "\xC3\xA9"; // 240 bytes of é
        std::string cut2 = CacheManager::sanitize(two_byte);
        expect(r, cut2.size() <= 200 && (cut2.size() % 2) == 0, "2-byte UTF-8 truncation preserves boundary");
    });

    suite.run("missing_home_env_falls_back_gracefully", [](TestResult& r) {
        TempDir td;
        fs::path old_cwd = fs::current_path();
        fs::current_path(td.path());
        EnvGuard home("HOME", "");
        unsetenv("HOME");
        // Verify path helpers never crash or dereference nullptr when HOME is unset.
        expect(r, !quickstart_cache_path().empty(), "quickstart_cache_path non-empty without HOME");
        expect(r, !quickstart_clip_path().empty(), "quickstart_clip_path non-empty without HOME");
        expect(r, !snapshot_path().empty(), "snapshot_path non-empty without HOME");
        fs::current_path(old_cwd);
    });

    suite.run("snapshot_extreme_numbers_and_write_failure_cleanup", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());

        // Extreme out-of-range numeric values in snapshot.json must clamp cleanly without UB.
        write_file(snapshot_path(),
                   "{\"play_mode\": 1e30, \"volume\": -1e30, \"cursor_index\": 1e20, "
                   "\"cursor_scroll\": -1e20, \"position_sec\": 1e308, "
                   "\"now_playing\": {\"is_local\": true, \"path\": \"/a.wav\", "
                   "\"video_id\": \"\", \"title\": \"T\", \"artist\": \"A\"}}");
        SnapshotData s;
        expect(r, load_snapshot(s), "extreme numeric snapshot loads without UB/crash");
        expect(r, s.play_mode == std::numeric_limits<int>::max(), "play_mode clamped to INT_MAX");
        expect(r, s.volume == std::numeric_limits<int>::min(), "volume clamped to INT_MIN");
        expect(r, std::isfinite(s.position_sec), "position_sec finite");

        // Overflowing exponent (1e99999) is cleanly rejected by tinyjson::parse.
        write_file(snapshot_path(),
                   "{\"position_sec\": 1e99999, "
                   "\"now_playing\": {\"is_local\": true, \"path\": \"/a.wav\", "
                   "\"video_id\": \"\", \"title\": \"T\", \"artist\": \"A\"}}");
        SnapshotData bad_exp;
        expect(r, !load_snapshot(bad_exp), "overflowing exponent rejected cleanly");

        // save_snapshot must not leave a stale .tmp when target is a directory.
        fs::remove(snapshot_path());
        fs::create_directories(snapshot_path());
        SnapshotData src;
        src.has_now_playing = true;
        src.now_playing = {true, "/a.wav", "", "T", "A"};
        save_snapshot(src);
        expect(r, !fs::exists(snapshot_path().string() + ".tmp"),
               "no stale snapshot.json.tmp when target path is a directory");

        // Preserve existing valid snapshot if directory becomes read-only before save.
        fs::remove_all(snapshot_path());
        save_snapshot(src);
        expect(r, fs::exists(snapshot_path()), "baseline snapshot written");
        if (geteuid() != 0) {
            fs::path snap_dir = snapshot_path().parent_path();
            chmod(snap_dir.c_str(), 0500);
            SnapshotData overwrite = src;
            overwrite.now_playing.title = "OVERWRITTEN";
            save_snapshot(overwrite);
            chmod(snap_dir.c_str(), 0700);
            expect(r, !fs::exists(snapshot_path().string() + ".tmp"),
                   "no stale .tmp after read-only snapshot dir failure");
            SnapshotData reloaded;
            expect(r, load_snapshot(reloaded) && reloaded.now_playing.title == "T",
                   "existing snapshot preserved on write failure");
        }
    });

    return suite.summary();
}
