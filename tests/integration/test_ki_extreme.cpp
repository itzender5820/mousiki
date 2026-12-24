#include "app.h"
#include "backend/audio_pipeline/streaming_pcm.h"
#include "backend/cache_management/cache_manager.h"
#include "backend/cache_management/quickstart_cache.h"
#include "backend/lyrics/lyrics_fetcher.h"
#include "backend/networking/http_client.h"
#include "backend/online_music/local_source.h"
#include "backend/snapshot/snapshot.h"
#include "common/error_codes.h"
#include "common/logging/console_log.h"
#include "common/lru_cache.h"
#include "common/process_util.h"
#include "common/settings.h"
#include "common/tiny_toml.h"
#include "common/xdg_paths.h"
#include "frontend/progress_bar/waveform.h"
#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <clocale>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <limits>
#include <random>
#include <regex>
#include <set>
#include <sys/stat.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace muisc {

struct AppTestAccess {
    static Settings& settings(App& a) { return a.settings_; }
    static bool& settings_dirty(App& a) { return a.settings_dirty_; }
    static void open_settings(App& a) { a.open_settings(); }
    static void handle_settings_key(App& a, int key) { a.handle_settings_key(key); }
    static void set_settings_cursor(App& a, int tab, int row, int col) {
        a.settings_tab_ = tab;
        a.settings_row_ = row;
        a.settings_col_ = col;
    }
    static void set_edit_buf(App& a, const std::string& val) { a.color_edit_buffer_ = val; }
    static void commit_edit(App& a) {
        a.settings_commit_edit();
        a.settings_session_dirty_ = true;
    }
    static void set_mode(App& a, Mode m) { a.mode_ = m; }
    static Mode mode(const App& a) { return a.mode_; }
    static void save_if_dirty(App& a) {
        if (a.settings_dirty_) {
            save_settings(a.settings_);
            a.settings_dirty_ = false;
        }
    }
    static std::vector<std::string> runtime_scan_paths(const App& a, bool include_cache) {
        return a.runtime_scan_paths(include_cache);
    }
    static void set_tracks(App& a, std::vector<LocalTrack> tracks) {
        a.all_local_tracks_ = std::move(tracks);
        a.local_view_ = a.all_local_tracks_;
    }
    static void set_pcm(App& a, std::shared_ptr<StreamingPcm> pcm) {
        a.has_track_ = true;
        a.current_pcm_ = std::move(pcm);
    }
    static void trigger_lyrics(App& a, const std::string& title, const std::string& artist,
                               const fs::path& path, bool force_net = false) {
        a.launch_lyrics_fetch(title, artist, path, force_net);
    }
    static void trigger_waveform(App& a) { a.recompute_waveform_for_current_track(); }
    static void trigger_row_meta(App& a) { a.launch_row_meta_resolver(); }
    static std::string trigger_missing_handoff(App& a, const std::string& title) {
        a.handle_missing_handoff_track(title, true);
        return a.status_line_;
    }
    static LruCache<std::string, RowMeta>& row_meta_cache(App& a) { return a.row_meta_cache_; }
    static std::mutex& row_meta_mutex(App& a) { return a.row_meta_mutex_; }
};

} // namespace muisc

using namespace muisc;
using namespace mousiki_test;

namespace {

struct IsolatedEnv {
    TempDir td;
    EnvGuard home;
    EnvGuard xdg_cfg;
    EnvGuard xdg_cache;
    EnvGuard xdg_data;
    EnvGuard http_proxy;
    EnvGuard https_proxy;
    explicit IsolatedEnv(const char* prefix = "mousiki_ki_")
        : td(prefix),
          home("HOME", td.path().string()),
          xdg_cfg("XDG_CONFIG_HOME", (td.path() / ".config").string()),
          xdg_cache("XDG_CACHE_HOME", (td.path() / ".cache").string()),
          xdg_data("XDG_DATA_HOME", (td.path() / ".local" / "share").string()),
          http_proxy("http_proxy", "http://127.0.0.1:1"),
          https_proxy("https_proxy", "http://127.0.0.1:1") {}
    const fs::path& path() const { return td.path(); }
};

bool is_pid_alive_or_zombie(pid_t pid) {
    if (pid <= 0) return false;
    if (::kill(pid, 0) != 0) return false;
    return true;
}

bool set_old_mtime(const fs::path& p, time_t target_sec) {
    struct timespec times[2]{};
    times[0].tv_sec = target_sec;
    times[0].tv_nsec = 0;
    times[1].tv_sec = target_sec;
    times[1].tv_nsec = 0;
    return ::utimensat(AT_FDCWD, p.c_str(), times, 0) == 0;
}

bool wait_for_pid_file(const fs::path& p, pid_t& out_pid, int timeout_ms) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        std::string txt = read_file(p);
        if (!txt.empty()) {
            char* endp = nullptr;
            long val = std::strtol(txt.c_str(), &endp, 10);
            if (endp != txt.c_str() && val > 0) {
                out_pid = static_cast<pid_t>(val);
                return true;
            }
        }
        usleep(10000);
    }
    return false;
}

void run_ki15(TestResult& r) {
    IsolatedEnv env("ki15_");
    fs::path bin_dir = env.path() / "mock_bin";
    fs::create_directories(bin_dir);

    // 1. Fast mock ffprobe for 220-iteration spawn-and-destroy churn.
    fs::path fast_ffprobe = bin_dir / "ffprobe";
    write_file(fast_ffprobe, "#!/bin/sh\necho 'duration=12.5'\necho 'TAG:artist=TestArt'\n");
    chmod(fast_ffprobe.c_str(), 0755);

    std::string old_path = std::getenv("PATH") ? std::getenv("PATH") : "";
    {
        EnvGuard path_guard("PATH", bin_dir.string() + ":" + old_path);
        fs::path track_path = env.path() / "song.wav";
        write_file(track_path, "dummy");
        // Local sidecar so lyrics churn stays instant and deterministic offline.
        write_file(env.path() / "song.lrc", "[00:01.00]Hello\n");

        auto pcm = std::make_shared<StreamingPcm>();
        std::vector<float> samples(4096, 0.25f);
        pcm->append(samples.data(), samples.size());

        std::mt19937 rng(1337);
        std::uniform_int_distribution<int> jitter(0, 200);
        auto churn_t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 220; ++i) {
            App app;
            AppTestAccess::set_tracks(app, {{"Song", track_path, "Dir"}});
            AppTestAccess::set_pcm(app, pcm);
            AppTestAccess::trigger_lyrics(app, "Song", "Art", track_path, false);
            AppTestAccess::trigger_waveform(app);
            AppTestAccess::trigger_row_meta(app);
            int us = jitter(rng);
            if (us > 0) usleep(static_cast<useconds_t>(us));
            // App destructor cancels and joins all workers cleanly.
        }
        auto churn_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - churn_t0)
                            .count();
        expect(r, churn_ms < 60000, "220-iter App churn finished cleanly (" + std::to_string(churn_ms) + "ms)");
    }

    // 2. Blocking mock ffprobe subprocess-orphan stress test (kills sh + grandchild sleep).
    fs::path pid_file = env.path() / "ffprobe.pid";
    fs::path subpid_file = env.path() / "sleep.pid";
    fs::path slow_ffprobe = bin_dir / "ffprobe";
    write_file(slow_ffprobe,
               "#!/bin/sh\n"
               "echo $$ > " + shell_quote(pid_file.string()) + "\n"
               "sleep 60 &\n"
               "echo $! > " + shell_quote(subpid_file.string()) + "\n"
               "wait\n");
    chmod(slow_ffprobe.c_str(), 0755);

    pid_t ff_pid = -1;
    pid_t sleep_pid = -1;
    long long teardown_ms = 0;
    {
        EnvGuard path_guard("PATH", bin_dir.string() + ":" + old_path);
        fs::path track_path = env.path() / "slow.opus";
        write_file(track_path, "slow");
        {
            App app;
            AppTestAccess::set_tracks(app, {{"Slow", track_path, "Dir"}});
            AppTestAccess::trigger_row_meta(app);
            bool got_ff = wait_for_pid_file(pid_file, ff_pid, 3000);
            bool got_sub = wait_for_pid_file(subpid_file, sleep_pid, 3000);
            expect(r, got_ff && got_sub, "mock ffprobe and grandchild sleep started");
            auto t0 = std::chrono::steady_clock::now();
            // Leaving scope destroys App -> cancels ProcessControl -> kills process group -> reaps.
            (void)t0;
        }
        // Measure direct ProcessControl + run_capture cancellation teardown latency cleanly too.
        fs::remove(pid_file);
        fs::remove(subpid_file);
        ProcessControl ctrl;
        pid_t ff2 = -1, sub2 = -1;
        std::thread worker([&]() {
            run_capture("ffprobe " + shell_quote(track_path.string()), false, &ctrl);
        });
        expect(r, wait_for_pid_file(pid_file, ff2, 3000), "direct mock ffprobe started");
        expect(r, wait_for_pid_file(subpid_file, sub2, 3000), "direct mock grandchild started");
        auto t0 = std::chrono::steady_clock::now();
        ctrl.request_cancel();
        worker.join();
        teardown_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
        expect(r, teardown_ms < 3000,
               "cancel + reap finished within bounded timeout (" + std::to_string(teardown_ms) + "ms)");
        expect(r, !is_pid_alive_or_zombie(ff2), "mock ffprobe process terminated & reaped");
        expect(r, !is_pid_alive_or_zombie(sub2), "grandchild sleep process terminated");
    }
    if (ff_pid > 0) expect(r, !is_pid_alive_or_zombie(ff_pid), "App teardown killed mock ffprobe");
    if (sleep_pid > 0) expect(r, !is_pid_alive_or_zombie(sleep_pid), "App teardown killed grandchild sleep");
}

void run_ki07(TestResult& r) {
    IsolatedEnv env("ki07_");
    const std::string seed =
        "# Header comment that must stay intact\n"
        "[hotkeys]   # unusual section ordering\n"
        "quit = \"q\"  # inline comment\n"
        "volume_up = \"+\"\n\n"
        "[animation]\n"
        "   listing_style = 1   # spacing preserved\n"
        "sort_as = \"abc\"\n"
        "waveform_style = \"smooth\"\n"
        "[colors.frame]\n"
        "border_top = 90\n";
    fs::path cfg = config_path();
    write_file(cfg, seed);
    time_t old_mtime = std::time(nullptr) - 120;
    expect(r, set_old_mtime(cfg, old_mtime), "seeded old mtime on config.toml");

    struct stat st_before{};
    expect(r, ::stat(cfg.c_str(), &st_before) == 0, "stat config before");

    // Case A: open App -> clean exit without edits -> byte-for-byte & mtime unchanged.
    {
        App app;
        expect(r, !AppTestAccess::settings_dirty(app), "settings_dirty starts false");
        AppTestAccess::save_if_dirty(app);
    }
    struct stat st_a{};
    expect(r, ::stat(cfg.c_str(), &st_a) == 0, "stat config after Case A");
    expect(r, read_file(cfg) == seed, "Case A: config.toml byte-for-byte identical");
    expect(r, st_a.st_mtime == st_before.st_mtime, "Case A: config.toml mtime unchanged");

    // Case B: open Settings -> mutate tabs 0,1,2,3 -> exit via Esc (and separately 'q').
    for (int exit_key : {27, static_cast<int>('q')}) {
        App app;
        Settings orig = AppTestAccess::settings(app);
        AppTestAccess::open_settings(app);
        // Tab 0: border_color
        AppTestAccess::set_settings_cursor(app, 0, 0, 0);
        AppTestAccess::set_edit_buf(app, "199");
        AppTestAccess::commit_edit(app);
        // Tab 1: element_disk = false
        AppTestAccess::set_settings_cursor(app, 1, 0, 0);
        AppTestAccess::set_edit_buf(app, "false");
        AppTestAccess::commit_edit(app);
        // Tab 2: waveform_style=raw, listing_style=new, sort_as=za
        AppTestAccess::set_settings_cursor(app, 2, 1, 0);
        AppTestAccess::set_edit_buf(app, "raw");
        AppTestAccess::commit_edit(app);
        AppTestAccess::set_settings_cursor(app, 2, 8, 0);
        AppTestAccess::set_edit_buf(app, "new");
        AppTestAccess::commit_edit(app);
        AppTestAccess::set_settings_cursor(app, 2, 9, 0);
        AppTestAccess::set_edit_buf(app, "za");
        AppTestAccess::commit_edit(app);
        // Tab 3: quit hotkey
        AppTestAccess::set_settings_cursor(app, 3, 0, 0);
        AppTestAccess::set_edit_buf(app, "Z");
        AppTestAccess::commit_edit(app);

        AppTestAccess::set_mode(app, Mode::Settings);
        AppTestAccess::handle_settings_key(app, exit_key);
        expect(r, AppTestAccess::mode(app) == Mode::Browse, "Case B: exited Settings to Browse");
        const Settings& after = AppTestAccess::settings(app);
        expect(r, after.border_color == orig.border_color, "Case B: border_color rolled back");
        expect(r, after.element_disk == orig.element_disk, "Case B: element_disk rolled back");
        expect(r, after.waveform_smooth == orig.waveform_smooth, "Case B: waveform_smooth rolled back");
        expect(r, after.listing_style == orig.listing_style, "Case B: listing_style rolled back");
        expect(r, after.sort_as == orig.sort_as, "Case B: sort_as rolled back");
        expect(r, after.hotkeys == orig.hotkeys, "Case B: hotkeys rolled back");
        expect(r, !AppTestAccess::settings_dirty(app), "Case B: settings_dirty unchanged (false)");
        AppTestAccess::save_if_dirty(app);

        struct stat st_b{};
        expect(r, ::stat(cfg.c_str(), &st_b) == 0, "stat config after Case B");
        expect(r, read_file(cfg) == seed, "Case B: config.toml byte-for-byte untouched");
        expect(r, st_b.st_mtime == st_before.st_mtime, "Case B: config.toml mtime untouched");
    }

    // Case C: open Settings -> mutate -> explicitly save ('s') -> reload matches.
    {
        App app;
        AppTestAccess::open_settings(app);
        AppTestAccess::set_settings_cursor(app, 0, 0, 0);
        AppTestAccess::set_edit_buf(app, "201");
        AppTestAccess::commit_edit(app);
        AppTestAccess::set_settings_cursor(app, 2, 8, 0);
        AppTestAccess::set_edit_buf(app, "new");
        AppTestAccess::commit_edit(app);
        AppTestAccess::set_settings_cursor(app, 2, 9, 0);
        AppTestAccess::set_edit_buf(app, "za");
        AppTestAccess::commit_edit(app);
        AppTestAccess::handle_settings_key(app, 's');
        expect(r, !AppTestAccess::settings_dirty(app), "Case C: dirty cleared on explicit save");
    }
    Settings reloaded = load_settings();
    expect(r, reloaded.border_color == "201", "Case C: border_color persisted");
    expect(r, reloaded.listing_style == 2, "Case C: listing_style persisted");
    expect(r, reloaded.sort_as == 1, "Case C: sort_as persisted");
}

void run_ki11(TestResult& r) {
    std::vector<std::pair<std::string, std::string>> adversarial = {
        {"Love & War? #1", "Artist http://evil.example/x"},
        {"日本語 🎵 أغنية", "a&b=c#d?e f"},
        {"\"quotes\" 'single'\r\nline", "http://lyrics.kugou.com/downgrade"},
        {std::string(4096, 'A'), "B&C"},
    };
    for (const auto& [song, artist] : adversarial) {
        std::string su = build_kugou_search_url(song, artist);
        expect(r, su.rfind("https://lyrics.kugou.com/search?", 0) == 0,
               "search URL strictly https://lyrics.kugou.com/search");
        expect(r, su.find('#') == std::string::npos, "search URL escapes #");
        expect(r, su.find("http://") == std::string::npos, "search URL has zero unescaped http://");

        std::string du = build_kugou_download_url(song, artist);
        expect(r, du.rfind("https://lyrics.kugou.com/download?", 0) == 0,
               "download URL strictly https://lyrics.kugou.com/download");
        expect(r, du.find('#') == std::string::npos, "download URL escapes #");
        expect(r, du.find("http://") == std::string::npos, "download URL has zero unescaped http://");
    }

    // Source-level regression check under src/backend/lyrics/.
    fs::path lyrics_dir = fs::path(MOUSIKI_SOURCE_DIR) / "src" / "backend" / "lyrics";
    std::error_code ec;
    int scanned = 0;
    for (const auto& entry : fs::recursive_directory_iterator(lyrics_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        std::string content = read_file(entry.path());
        expect(r, content.find("http://lyrics.kugou.com") == std::string::npos,
               "no plaintext KuGou URL in " + entry.path().filename().string());
        ++scanned;
    }
    expect(r, scanned > 0, "scanned lyrics source files");
}

void run_ki17(TestResult& r) {
    TempDir td("ki17_");
    fs::path real_cache = td.path() / "real cache dir";
    fs::create_directories(real_cache);
    fs::path link_cache = td.path() / "cache link";
    fs::create_symlink(real_cache, link_cache);
    fs::path music_dir = td.path() / "my music";
    fs::create_directories(music_dir);
    write_file(music_dir / "local.wav", "dummy");
    write_file(real_cache / "mousiki" / "cached_stream.opus", "dummy");

    EnvGuard home("HOME", td.path().string());
    EnvGuard xdg_cfg("XDG_CONFIG_HOME", (td.path() / "cfg").string());
    EnvGuard xdg_cache("XDG_CACHE_HOME", link_cache.string() + "///");
    EnvGuard xdg_data("XDG_DATA_HOME", (td.path() / "data").string());

    write_file(config_path(),
               "[paths]\nlocal_music = [\n    \"" + music_dir.string() + "\",\n]\n");

    std::string raw_cache;
    std::string canon_cache;
    {
        App app;
        CacheManager cm;
        raw_cache = cm.cache_dir().string();
        std::error_code ec;
        canon_cache = fs::canonical(cm.cache_dir(), ec).string();

        const auto& cfg_paths = AppTestAccess::settings(app).local_music_paths;
        expect(r, cfg_paths.size() == 1 && cfg_paths[0] == music_dir.string(),
               "settings_.local_music_paths excludes cache_dir");

        auto scan_no_cache = AppTestAccess::runtime_scan_paths(app, false);
        expect(r, scan_no_cache.size() == 1 && scan_no_cache[0] == music_dir.string(),
               "default scan paths exclude cache_dir");

        auto scan_with_cache = AppTestAccess::runtime_scan_paths(app, true);
        expect(r, scan_with_cache.size() == 2,
               "explicit cache query includes cache_dir once");

        // Trigger multiple save_settings cycles.
        for (int i = 0; i < 3; ++i) {
            AppTestAccess::settings(app).visualizer_fluidity = 2 + i;
            save_settings(AppTestAccess::settings(app));
        }
    }

    std::string saved_toml = read_file(config_path());
    expect(r, saved_toml.find(raw_cache) == std::string::npos, "raw cache_dir never persisted in config.toml");
    expect(r, saved_toml.find(canon_cache) == std::string::npos, "canonical cache_dir never persisted in config.toml");
    expect(r, saved_toml.find("real cache dir") == std::string::npos, "cache folder name never persisted");

    Settings reloaded = load_settings();
    expect(r, reloaded.local_music_paths.size() == 1 && reloaded.local_music_paths[0] == music_dir.string(),
           "reloaded local_music_paths has no cache pollution or duplicates");
}

void run_ki08(TestResult& r) {
    Settings defaults;
    apply_default_hotkeys(defaults);
    expect(r, defaults.hotkey("HKeyIncreaseVolume") == "+", "default volume up is '+'");
    expect(r, defaults.hotkey("HKeyDecreaseVolume") == "-", "default volume down is '-'");
    expect(r, defaults.hotkey("HKeyIncreaseVolume") != "1", "volume up is not legacy '1'");
    expect(r, defaults.hotkey("HKeyDecreaseVolume") != "2", "volume down is not legacy '2'");

    // Verify 100% parity against config.example.toml [hotkeys].
    fs::path example_path = fs::path(MOUSIKI_SOURCE_DIR) / "config.example.toml";
    std::string example_text = read_file(example_path);
    expect(r, !example_text.empty(), "config.example.toml readable");
    tinytoml::Document doc = tinytoml::parse(example_text);
    const auto* hk_sec = doc.find_section("hotkeys");
    expect(r, hk_sec != nullptr && !hk_sec->entries.empty(), "[hotkeys] section present in example");
    if (hk_sec) {
        // Parse example into a Settings via load_settings() so key mapping matches runtime.
        IsolatedEnv env("ki08_");
        write_file(config_path(), example_text);
        Settings from_example = load_settings();
        for (const auto& [action, ex_val] : from_example.hotkeys) {
            expect(r, defaults.hotkeys.count(action) > 0,
                   "default hotkeys contains " + action);
            if (defaults.hotkeys.count(action)) {
                expect(r, defaults.hotkeys[action] == ex_val,
                       "parity for " + action + ": default='" + defaults.hotkeys[action] +
                           "' vs example='" + ex_val + "'");
            }
        }
    }

    // Verify custom overrides (back to 1/2 and explicit unbind "").
    IsolatedEnv env("ki08_ovr_");
    write_file(config_path(),
               "[hotkeys]\n"
               "volume_up = \"1\"\n"
               "volume_down = \"2\"\n"
               "quit = \"\"\n");
    Settings ov = load_settings();
    expect(r, ov.hotkey("HKeyIncreaseVolume") == "1", "override volume_up=1 respected");
    expect(r, ov.hotkey("HKeyDecreaseVolume") == "2", "override volume_down=2 respected");
    expect(r, ov.hotkeys.count("HKeyQuit") == 1 && ov.hotkeys["HKeyQuit"].empty(),
           "explicitly unbound hotkey stays empty");
    expect(r, ov.hotkey("HKeyTogglePlayPause") == "p", "unrelated default preserved");
}

void run_ki19(TestResult& r) {
    TempDir td("ki19_");
    EnvGuard home("HOME", td.path().string());

    // 1. Valid absolute XDG paths with spaces, UTF-8, and repeated trailing slashes.
    {
        fs::path custom_cfg = td.path() / "cfg space 日本語";
        fs::path custom_cache = td.path() / "cache space 日本語";
        fs::path custom_data = td.path() / "data space 日本語";
        EnvGuard ec("XDG_CONFIG_HOME", custom_cfg.string() + "///");
        EnvGuard eh("XDG_CACHE_HOME", custom_cache.string() + "///");
        EnvGuard ed("XDG_DATA_HOME", custom_data.string() + "///");
        expect(r, config_path() == custom_cfg / "mousiki" / "config.toml", "valid XDG_CONFIG_HOME normalized");
        expect(r, quickstart_cache_path() == custom_cache / "mousiki" / "quickstart" / "data.cache",
               "valid XDG_CACHE_HOME normalized");
        expect(r, snapshot_path() == custom_cache / "mousiki" / "snapshot" / "snapshot.json",
               "snapshot honors XDG_CACHE_HOME");
        expect(r, xdg_data_dir() == custom_data / "mousiki", "valid XDG_DATA_HOME normalized");
    }

    // 2. Unset variables -> $HOME fallback.
    {
        EnvUnsetGuard ec("XDG_CONFIG_HOME");
        EnvUnsetGuard eh("XDG_CACHE_HOME");
        EnvUnsetGuard ed("XDG_DATA_HOME");
        expect(r, config_path() == td.path() / ".config" / "mousiki" / "config.toml", "unset XDG_CONFIG_HOME -> $HOME/.config");
        expect(r, snapshot_path() == td.path() / ".cache" / "mousiki" / "snapshot" / "snapshot.json",
               "unset XDG_CACHE_HOME -> $HOME/.cache");
        expect(r, xdg_data_dir() == td.path() / ".local/share" / "mousiki",
               "unset XDG_DATA_HOME -> $HOME/.local/share");
    }

    // 3. Empty strings -> $HOME fallback.
    {
        EnvGuard ec("XDG_CONFIG_HOME", "");
        EnvGuard eh("XDG_CACHE_HOME", "");
        EnvGuard ed("XDG_DATA_HOME", "");
        expect(r, config_path() == td.path() / ".config" / "mousiki" / "config.toml", "empty XDG_CONFIG_HOME -> $HOME/.config");
        expect(r, quickstart_clip_path() == td.path() / ".cache" / "mousiki" / "quickstart" / "resume_clip.bin",
               "empty XDG_CACHE_HOME -> $HOME/.cache");
        expect(r, xdg_data_dir() == td.path() / ".local/share" / "mousiki",
               "empty XDG_DATA_HOME -> $HOME/.local/share");
    }

    // 4. Relative paths -> MUST be ignored per XDG spec.
    for (const char* rel : {"./custom", "relative/dir", "../escape"}) {
        EnvGuard ec("XDG_CONFIG_HOME", rel);
        EnvGuard eh("XDG_CACHE_HOME", rel);
        EnvGuard ed("XDG_DATA_HOME", rel);
        expect(r, config_path() == td.path() / ".config" / "mousiki" / "config.toml",
               std::string("relative XDG_CONFIG_HOME ignored: ") + rel);
        expect(r, snapshot_path() == td.path() / ".cache" / "mousiki" / "snapshot" / "snapshot.json",
               std::string("relative XDG_CACHE_HOME ignored: ") + rel);
        expect(r, xdg_data_dir() == td.path() / ".local/share" / "mousiki",
               std::string("relative XDG_DATA_HOME ignored: ") + rel);
    }

    // 5. Deeply nested non-existent directories created cleanly.
    {
        fs::path deep_cfg = td.path() / "a" / "b" / "c" / "cfg";
        fs::path deep_cache = td.path() / "x" / "y" / "z" / "cache";
        EnvGuard ec("XDG_CONFIG_HOME", deep_cfg.string());
        EnvGuard eh("XDG_CACHE_HOME", deep_cache.string());
        Settings s;
        save_settings(s);
        CacheManager cm;
        save_quickstart_cache({{"/song.wav", "S", "F", "A", 10.0, 100, 1000}});
        ConsoleLog::instance().init(LogVerbosity::Basic);
        expect(r, fs::exists(deep_cfg / "mousiki" / "config.toml"), "nested config dir created");
        expect(r, fs::exists(deep_cache / "mousiki"), "nested cache dir created");
        expect(r, fs::exists(deep_cache / "mousiki" / "quickstart" / "data.cache"), "nested quickstart dir created");
        expect(r, fs::exists(deep_cache / "mousiki" / "logs" / "console.log"), "nested logs dir created");
    }
}

void run_ki13(TestResult& r) {
    // 1. Overshoot 10x+ across multiple 65,536-frame chunks for mislabeled durations.
    const size_t total_frames = 200000; // > 3 full chunks of 65,536
    std::vector<float> pattern(total_frames);
    for (size_t i = 0; i < total_frames; ++i) {
        pattern[i] = static_cast<float>((i % 4096) - 2048) / 2048.0f;
    }

    for (double dur : {1.0, 0.0, -5.0, std::numeric_limits<double>::quiet_NaN()}) {
        StreamingPcm pcm(512 * 1024);
        pcm.reserve_for_seconds(dur, 8000);
        size_t pos = 0;
        size_t chunk_sz = 3333; // unaligned chunking across boundaries
        while (pos < total_frames) {
            size_t n = std::min(chunk_sz, total_frames - pos);
            size_t w = pcm.append(pattern.data() + pos, n);
            if (w != n) {
                expect(r, false, "unexpected drop during overshoot append");
                break;
            }
            pos += n;
        }
        expect(r, !pcm.capacity_exceeded.load(), "no capacity_exceeded below safety cap");
        expect(r, pcm.error_code.load() == ErrorCode::None, "no error below safety cap");
        expect(r, pcm.size() == total_frames, "all 200k frames preserved");

        bool exact = true;
        for (size_t i = 0; i < total_frames; ++i) {
            if (pcm.sample_at(i) != pattern[i]) {
                exact = false;
                break;
            }
        }
        expect(r, exact, "bit-exact sample_at() integrity across chunk boundaries");
        std::vector<float> snap = pcm.snapshot();
        expect(r, snap == pattern, "snapshot() bit-exact integrity");
        std::vector<float> mid = pcm.copy_range(65500, 200);
        bool mid_ok = mid.size() == 200;
        for (size_t i = 0; i < mid.size() && mid_ok; ++i) {
            if (mid[i] != pattern[65500 + i]) mid_ok = false;
        }
        expect(r, mid_ok, "copy_range() exact across chunk boundary");
    }

    // 2. Pushing past hard memory safety ceiling emits explicit MSK-DEC203 error.
    {
        StreamingPcm capped(100000);
        size_t wrote = capped.append(pattern.data(), pattern.size());
        expect(r, wrote == 100000, "capped append stops cleanly at safety cap");
        expect(r, capped.size() == 100000, "size equals hard safety cap");
        expect(r, capped.capacity_exceeded.load(), "capacity_exceeded flagged");
        expect(r, capped.error_code.load() == ErrorCode::DEC203, "ErrorCode::DEC203 set");
        expect(r, capped.last_error().rfind("MSK-DEC203:", 0) == 0, "MSK-DEC203 diagnostic formatted");
    }

    // 3. Concurrent SPSC producer/consumer across multiple chunk boundaries (TSan stress).
    {
        StreamingPcm live(512 * 1024);
        live.reserve_for_seconds(0.5, 8000); // forces growth across chunks while reading
        std::atomic<bool> bad{false};
        std::thread prod([&]() {
            size_t pos = 0;
            while (pos < total_frames) {
                size_t n = std::min<size_t>(1024, total_frames - pos);
                live.append(pattern.data() + pos, n);
                pos += n;
            }
            live.decode_done.store(true, std::memory_order_release);
        });
        std::thread cons([&]() {
            size_t checked = 0;
            while (!live.decode_done.load(std::memory_order_acquire) ||
                   checked < live.available.load(std::memory_order_acquire)) {
                size_t avail = live.available.load(std::memory_order_acquire);
                while (checked < avail) {
                    if (live.sample_at(checked) != pattern[checked]) {
                        bad.store(true, std::memory_order_relaxed);
                        return;
                    }
                    ++checked;
                }
            }
            if (checked != total_frames) bad.store(true, std::memory_order_relaxed);
        });
        prod.join();
        cons.join();
        expect(r, !bad.load(), "concurrent multi-chunk SPSC reads bit-exact");
    }
}

void run_ki14(TestResult& r) {
    IsolatedEnv env("ki14_");
    App app;
    auto& cache = AppTestAccess::row_meta_cache(app);
    auto& mu = AppTestAccess::row_meta_mutex(app);
    const size_t cap = cache.capacity();
    expect(r, cap > 4096, "LRU cache capacity exceeds legacy 4096 cap");

    // Seed 500 hot tracks (indices 0..499) + stream 25,000 cold tracks beyond 4096.
    const int kHot = 500;
    const int kTotal = 25500;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (int i = 0; i < kHot; ++i) {
            cache.put("/music/hot_" + std::to_string(i) + ".flac",
                      {"HotArtist" + std::to_string(i), 100.0 + i});
        }
    }

    // Verify track index 5000+ resolves accurately while hot set stays resident.
    std::atomic<bool> stop_reader{false};
    std::atomic<bool> bad_value{false};
    std::thread reader([&]() {
        std::mt19937 rng(7);
        std::uniform_int_distribution<int> hot_dist(0, kHot - 1);
        while (!stop_reader.load(std::memory_order_acquire)) {
            int idx = hot_dist(rng);
            RowMeta rm;
            std::lock_guard<std::mutex> lk(mu);
            if (cache.get("/music/hot_" + std::to_string(idx) + ".flac", rm)) {
                if (rm.duration_sec != 100.0 + idx) bad_value.store(true, std::memory_order_relaxed);
            }
        }
    });

    for (int i = kHot; i < kTotal; ++i) {
        std::lock_guard<std::mutex> lk(mu);
        // Refresh hot entries periodically to simulate Zipfian access.
        if (i % 64 == 0) {
            for (int h = 0; h < kHot; ++h) {
                RowMeta dummy;
                cache.get("/music/hot_" + std::to_string(h) + ".flac", dummy);
            }
        }
        cache.put("/music/cold_" + std::to_string(i) + ".flac",
                  {"ColdArtist" + std::to_string(i), 200.0 + i});
        if (cache.size() > cap) bad_value.store(true, std::memory_order_relaxed);
    }
    stop_reader.store(true, std::memory_order_release);
    reader.join();

    expect(r, !bad_value.load(), "no corrupted entries or cap overflow under concurrency");
    std::lock_guard<std::mutex> lk(mu);
    expect(r, cache.size() <= cap, "final size strictly bounded by LRU capacity");
    int hot_hits = 0;
    for (int h = 0; h < kHot; ++h) {
        RowMeta rm;
        if (cache.peek("/music/hot_" + std::to_string(h) + ".flac", rm) && rm.duration_sec == 100.0 + h) {
            ++hot_hits;
        }
    }
    expect(r, hot_hits == kHot, "all 500 Zipfian hot tracks remained cached");
    RowMeta high_rm;
    expect(r, cache.peek("/music/cold_25000.flac", high_rm) && high_rm.duration_sec == 25200.0,
           "track well beyond index 4096 resolved accurately");
}

void run_ki12(TestResult& r) {
    // 1. Registry uniqueness and strict ^MSK-[A-Z]{3}[0-9]{3}$ format.
    static const std::regex kCodeRe("^MSK-[A-Z]{3}[0-9]{3}$");
    std::set<std::string> seen;
    for (const auto& entry : kErrorRegistry) {
        std::string code = entry.code;
        expect(r, std::regex_match(code, kCodeRe), "valid code format: " + code);
        expect(r, seen.insert(code).second, "unique code: " + code);
        expect(r, entry.default_message && entry.default_message[0] != '\0',
               "non-empty default message for " + code);
    }

    // 2. Real fault-injection across subsystems.
    IsolatedEnv env("ki12_");
    {
        App app;
        std::string msg = AppTestAccess::trigger_missing_handoff(app, "MissingSong");
        expect(r, msg.rfind("MSK-PLY005:", 0) == 0, "missing handoff emits MSK-PLY005");
    }
    {
        fs::path bad_audio = env.path() / "corrupt.mp3";
        write_file(bad_audio, "");
        StreamingPcm pcm;
        stream_decode_ffmpeg(bad_audio, pcm);
        expect(r, pcm.decode_failed.load(), "empty mp3 fails decode");
        expect(r, pcm.error_code.load() == ErrorCode::DEC200, "corrupt/empty decode sets MSK-DEC200");
        expect(r, pcm.last_error().rfind("MSK-DEC200:", 0) == 0, "MSK-DEC200 message non-empty");
    }
    {
        StreamingPcm capped(1024);
        std::vector<float> big(2048, 0.1f);
        capped.append(big.data(), big.size());
        expect(r, capped.last_error().rfind("MSK-DEC203:", 0) == 0, "PCM ceiling emits MSK-DEC203");
    }
    {
        write_file(config_path(), "not_a_section_or_kv\n{{{{");
        Settings bad_cfg = load_settings();
        bool has_cfg100 = false;
        for (const auto& w : bad_cfg.load_warnings) {
            if (w.rfind("MSK-CFG100:", 0) == 0) has_cfg100 = true;
        }
        expect(r, has_cfg100, "malformed config.toml emits MSK-CFG100");
    }
    {
        write_file(config_path(), "[animation]\nunknown_setting = 42\n");
        Settings unk_cfg = load_settings();
        bool has_cfg101 = false;
        for (const auto& w : unk_cfg.load_warnings) {
            if (w.rfind("MSK-CFG101:", 0) == 0) has_cfg101 = true;
        }
        expect(r, has_cfg101, "unknown config key emits MSK-CFG101");
    }
    {
        write_file(quickstart_clip_path(), "BADMAGIC12345678");
        QuickstartClip clip;
        expect(r, !load_quickstart_clip(clip), "corrupt clip rejected");
        expect(r, last_quickstart_error().rfind("MSK-DEC200:", 0) == 0,
               "corrupt clip emits MSK-DEC200");
    }
    if (geteuid() != 0) {
        fs::path ro_parent = env.path() / "ro_cache_parent";
        fs::create_directories(ro_parent);
        chmod(ro_parent.c_str(), 0500);
        EnvGuard ro_xdg("XDG_CACHE_HOME", ro_parent.string());
        CacheManager cm;
        expect(r, cm.last_error().rfind("MSK-FIL100:", 0) == 0,
               "unwritable cache dir emits MSK-FIL100");
        expect(r, !save_quickstart_cache({{"/a.wav", "t", "f", "a", 1.0, 1, 1}}),
               "save_quickstart_cache fails on unwritable dir");
        expect(r, last_quickstart_error().rfind("MSK-FIL100:", 0) == 0,
               "quickstart cache unwritable dir emits MSK-FIL100");
        chmod(ro_parent.c_str(), 0700);
    }
    {
        std::atomic<bool> already_cancelled{true};
        LyricsResult lr = fetch_synced_lyrics("NoSong", "NoArtist", {}, true, &already_cancelled);
        expect(r, lr.status == LyricsStatus::Error && lr.message.rfind("MSK-NET003:", 0) == 0,
               "cancelled lyrics fetch emits MSK-NET003");
        std::string body, err;
        bool ok = http_get("https://127.0.0.1:1/fail", {}, body, err, 2);
        expect(r, !ok && (err.rfind("MSK-NET001:", 0) == 0 || err.rfind("MSK-NET003:", 0) == 0),
               "unreachable HTTP endpoint emits MSK-NET001/003 (got '" + err + "')");
    }
}

void run_housekeeping(TestResult& r) {
    // KI-04: case-insensitive audio extensions including double dots (via public scan() API).
    {
        TempDir ext_td("ki04_ext_");
        for (const char* name : {"song.MP3", "song.FLAC", "song.OpUs", "song.m4A", "track.v2.WAV",
                                 "notes.txt", "track.mp3.bak"}) {
            write_file(ext_td.path() / name, "x");
        }
        LocalSource src;
        auto found = src.scan({ext_td.path().string()});
        std::set<std::string> names;
        for (const auto& t : found) names.insert(t.path.filename().string());
        expect(r, names.count("song.MP3") == 1, "accepts .MP3");
        expect(r, names.count("song.FLAC") == 1, "accepts .FLAC");
        expect(r, names.count("song.OpUs") == 1, "accepts .OpUs");
        expect(r, names.count("song.m4A") == 1, "accepts .m4A");
        expect(r, names.count("track.v2.WAV") == 1, "accepts track.v2.WAV");
        expect(r, names.count("notes.txt") == 0, "rejects .txt");
        expect(r, names.count("track.mp3.bak") == 0, "rejects .mp3.bak");
    }

    // KI-10: shell_quote neutralizes adversarial payloads.
    for (const std::string& payload : {
             std::string("'; rm -rf / #'"),
             std::string("$(whoami)"),
             std::string("`id`"),
             std::string("a'b\"c\\d"),
             std::string("line1\nline2"),
             std::string("trailing_nul_adj"),
         }) {
        ProcResult pr = run_capture("printf '%s' " + shell_quote(payload));
        expect(r, pr.ok() && pr.out == payload, "shell_quote neutralized payload: " + payload);
    }

    fs::path root = MOUSIKI_SOURCE_DIR;

    // KI-16: audio_backend.h has no ffplay/SDL references.
    std::string ab = read_file(root / "src/backend/audio_pipeline/audio_backend.h");
    expect(r, ab.find("ffplay") == std::string::npos && ab.find("SDL") == std::string::npos,
           "audio_backend.h free of stale ffplay/SDL comment");

    // KI-18: CMake defaults CMAKE_BUILD_TYPE to Release when omitted.
    TempDir bt_dir("ki18_cmake_");
    ProcResult cr = run_capture("cmake -S " + shell_quote(root.string()) +
                                " -B " + shell_quote(bt_dir.path().string()) + " >/dev/null 2>&1");
    expect(r, cr.ok(), "cmake configure without CMAKE_BUILD_TYPE succeeded");
    std::string cache_txt = read_file(bt_dir.path() / "CMakeCache.txt");
    expect(r, cache_txt.find("CMAKE_BUILD_TYPE:STRING=Release") != std::string::npos,
           "default CMAKE_BUILD_TYPE is Release");

    // KI-20: deleted empty placeholders stay gone.
    for (const char* rel : {
             "src/backend/online_music/source.h",
             "src/common/console/tty_control.cpp",
             "src/common/console/tty_control.h",
             "src/common/core_maths/math_util.h",
             "src/frontend/settings_ui/settings_overlay.cpp",
             "src/frontend/settings_ui/settings_overlay.h",
             "src/frontend/visualizer/oscilloscope_visualizer.cpp",
             "src/frontend/visualizer/oscilloscope_visualizer.h",
             "src/frontend/visualizer/visualizer.h",
             "tests/broken_audio.cpp",
             "tests/stub_pcm.cpp",
         }) {
        expect(r, !fs::exists(root / rel), std::string("placeholder deleted: ") + rel);
    }

    // KI-22: CMakeLists.txt has no WIN32 branch.
    std::string cmake_txt = read_file(root / "CMakeLists.txt");
    expect(r, cmake_txt.find("WIN32") == std::string::npos, "CMakeLists.txt has no WIN32 branch");

    // KI-23: NOTICE contains miniaudio attribution.
    std::string notice = read_file(root / "NOTICE");
    expect(r, notice.find("miniaudio") != std::string::npos &&
                  notice.find("MIT-0") != std::string::npos,
           "NOTICE includes miniaudio MIT-0 / Public Domain attribution");
}

} // namespace

int main(int argc, char** argv) {
    if (!std::setlocale(LC_ALL, "C.UTF-8")) {
        std::setlocale(LC_ALL, "C");
    }
    std::setlocale(LC_NUMERIC, "C");
    http_client_global_init();

    const std::string filter = (argc > 1) ? argv[1] : "";
    Suite suite("KIExtreme");
    auto maybe_run = [&](const std::string& name, const std::function<void(TestResult&)>& fn) {
        if (filter.empty() || filter == name) suite.run(name, fn);
    };

    maybe_run("test_ki15_thread_lifecycle_and_reaping", run_ki15);
    maybe_run("test_ki07_settings_dirty_and_rollback", run_ki07);
    maybe_run("test_ki11_https_enforcement", run_ki11);
    maybe_run("test_ki17_cache_path_isolation", run_ki17);
    maybe_run("test_ki08_hotkey_defaults_parity", run_ki08);
    maybe_run("test_ki19_xdg_resolution_matrix", run_ki19);
    maybe_run("test_ki13_streaming_pcm_overshoot", run_ki13);
    maybe_run("test_ki14_row_meta_cache_scale", run_ki14);
    maybe_run("test_ki12_error_code_coverage", run_ki12);
    maybe_run("test_housekeeping_and_regressions", run_housekeeping);

    return suite.summary();
}
