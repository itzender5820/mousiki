#include "common/settings.h"
#include "common/tiny_toml.h"
#include "test_harness.h"
#include <chrono>
#include <climits>
#include <clocale>
#include <cmath>
#include <limits>
#include <sys/stat.h>

using namespace muisc;
using namespace mousiki_test;

int main() {
    std::setlocale(LC_ALL, "C");
    std::setlocale(LC_NUMERIC, "C");
    EnvUnsetGuard xdg_cfg("XDG_CONFIG_HOME");
    EnvUnsetGuard xdg_cache("XDG_CACHE_HOME");
    EnvUnsetGuard xdg_data("XDG_DATA_HOME");

    Suite suite("ConfigTOML");

    suite.run("empty_whitespace_comment_only", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        fs::path cfg = config_path();

        write_file(cfg, "");
        Settings s1 = load_settings();
        expect(r, s1.listing_style == 1, "empty file keeps default listing_style");
        expect(r, !s1.hotkeys.empty(), "empty file fills default hotkeys");

        write_file(cfg, "   \t\r\n\n   \t ");
        Settings s2 = load_settings();
        expect(r, s2.border_color == "90", "whitespace-only keeps default border_color");

        write_file(cfg, "# only comment\n   # indented comment\n# no trailing newline");
        Settings s3 = load_settings();
        expect(r, s3.play_mode == 0, "comment-only keeps default play_mode");
        expect(r, !s3.about_app_lines.empty(), "comment-only keeps default about_app_lines");
    });

    suite.run("massive_10mb_config_performance_and_stability", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        fs::path cfg = config_path();

        std::string payload;
        payload.reserve(10 * 1024 * 1024 + 4096);
        payload += "[colors.frame]\nborder_top = 123\n";
        const std::string line = "# padding comment line for 10MB stress test 0123456789abcdef\n";
        while (payload.size() < 10 * 1024 * 1024) {
            payload += line;
        }
        payload += "[animation]\nlisting_style = 2\nsort_as = \"za\"\n";
        write_file(cfg, payload);

        auto t0 = std::chrono::steady_clock::now();
        Settings s = load_settings();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0)
                      .count();
        expect(r, s.border_color == "123", "border_top parsed from 10MB config");
        expect(r, s.listing_style == 2, "trailing listing_style parsed after 10MB comments");
        expect(r, s.sort_as == 1, "trailing sort_as parsed after 10MB comments");
        expect(r, ms < 10000, "10MB config parsed in <10s (got " + std::to_string(ms) + "ms)");
    });

    suite.run("missing_duplicate_unknown_legacy_keys", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        write_file(config_path(),
                   "[unknown.section]\n"
                   "foo = \"bar\"\n"
                   "[colors.frame]\n"
                   "border_top = 10\n"
                   "border_top = 20\n"
                   "nonexistent_color = 99\n"
                   "[hotkeys]\n"
                   "HKeyCustomDirect = \"G\"\n"
                   "volume_up = \"+\"\n"
                   "volume_up = \"=\"\n");
        Settings s = load_settings();
        expect(r, s.border_color == "20", "duplicate key last-value-wins (expected 20, got " + s.border_color + ")");
        expect(r, s.hotkeys["HKeyCustomDirect"] == "G", "direct HKey preserved");
        expect(r, s.hotkeys["HKeyIncreaseVolume"] == "=", "duplicate hotkey last-value-wins");
        expect(r, s.hotkeys.count("HKeyQuit") == 1, "missing required hotkey filled by default");
    });

    suite.run("wrong_data_types_do_not_crash_or_corrupt", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        write_file(config_path(),
                   "[colors.frame]\n"
                   "border_top = true\n"
                   "disk_top = [1, 2, 3]\n"
                   "[element.ui]\n"
                   "disk = 1.5\n"
                   "queue = \"true\"\n"
                   "waveform = 1\n"
                   "[animation]\n"
                   "visualizer_fluidity = \"fast\"\n"
                   "visualizer_degradation_speed = 3.14\n"
                   "disk_rotation_speed = \"slow\"\n"
                   "playback_mode = 999\n"
                   "listing_style = true\n"
                   "sort_as = 42\n"
                   "[autosave]\n"
                   "delay_in_sec = \"thirty\"\n"
                   "enabled = 0\n"
                   "[paths]\n"
                   "local_music = [123, true, \"/valid/path\"]\n"
                   "[hotkeys]\n"
                   "quit = 123\n");
        Settings s = load_settings();
        expect(r, s.border_color == "90", "bool rejected for border_color");
        expect(r, s.disk_color == "36", "array rejected for disk_color");
        expect(r, s.element_disk == true, "float rejected for bool element_disk");
        expect(r, s.element_queue == true, "string rejected for bool element_queue");
        expect(r, s.element_waveform == true, "int rejected for bool element_waveform");
        expect(r, s.visualizer_fluidity == 1, "string rejected for int fluidity");
        expect(r, s.disk_rotation_speed == 1.0, "string rejected for double disk_rotation_speed");
        expect(r, s.autosave_delay_sec == 30, "string rejected for int delay_in_sec");
        expect(r, s.local_music_paths.size() == 1 && s.local_music_paths[0] == "/valid/path",
               "non-string array elements ignored");
        expect(r, s.hotkeys["HKeyQuit"] == "q", "int rejected for hotkey, default kept");
    });

    suite.run("malformed_utf8_embedded_null_unclosed_and_deep_tables", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        std::string nasty;
        nasty += "[ui.borders]\n";
        static constexpr char kEmbeddedNull[] = "separator = \"a" "\0" "b\"\n";
        nasty.append(kEmbeddedNull, sizeof(kEmbeddedNull) - 1);
        nasty += "list_separator = \"\xFF\xFE\xC0\xAF\"\n";
        nasty += "upper_left = \"unclosed\n";
        nasty += "[paths]\nlocal_music = [\"a\", \"b\"\n";
        nasty += "[";
        for (int i = 0; i < 200; ++i) nasty += "a.";
        nasty += "leaf]\n";
        nasty += "k = 1\n";
        nasty += "[animation]\nlisting_style = 2\n";
        write_file(config_path(), nasty);

        Settings s = load_settings();
        expect(r, s.listing_style == 2, "parser recovers after unclosed quote/array/deep table");
        expect(r, s.meta_separator.size() == 3 && s.meta_separator[1] == '\0',
               "embedded NUL byte preserved in parsed string (size=" + std::to_string(s.meta_separator.size()) + ")");
        // Verify save_settings escapes embedded NUL properly (no raw NUL in TOML output)
        save_settings(s);
        std::string saved = read_file(config_path());
        expect(r, saved.find('\0') == std::string::npos, "save_settings escapes embedded NUL");
        expect(r, saved.find("\\u0000") != std::string::npos, "save_settings emits \\u0000 for embedded NUL");
    });

    suite.run("tiny_toml_inline_table_and_unclosed_multiline_array", [](TestResult& r) {
        std::string src =
            "[a]\n"
            "inline = { x = 1, y = 2 }\n"
            "trailing_ok = 7 # comment\n"
            "bad_esc = \"\\uZZZZ\"\n"
            "bad_num = 123abc\n"
            "overflow = 99999999999999999999999999999999\n"
            "nan_like = nan\n"
            "inf_like = inf\n"
            "after = 42\n"
            "multiline_arr = [\n"
            "  \"one\",\n"
            "  \"two\",\n"; // unclosed!
        auto doc = tinytoml::parse(src);
        expect(r, doc.find("a", "inline") == nullptr, "inline table safely skipped");
        expect(r, doc.find("a", "trailing_ok") && doc.find("a", "trailing_ok")->as_int() == 7,
               "valid key after inline table parsed");
        expect(r, doc.find("a", "bad_esc") == nullptr, "invalid \\uZZZZ rejected");
        expect(r, doc.find("a", "bad_num") == nullptr, "trailing junk numeric 123abc rejected");
        expect(r, doc.find("a", "overflow") == nullptr, "int64 overflow rejected");
        expect(r, doc.find("a", "after") && doc.find("a", "after")->as_int() == 42,
               "parser recovers after bad values");
        expect(r, doc.find("a", "multiline_arr") == nullptr, "unclosed multiline array rejected");
    });

    suite.run("tiny_toml_dotted_keys_and_surrogates", [](TestResult& r) {
        std::string src =
            "colors.frame.border_top = 77\n"
            "[font.map]\n"
            "\"U+D800\" = \"x\"\n"
            "\"U+110000\" = \"y\"\n"
            "\"0x0041\" = \"\\U0001F3B5\"\n";
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        write_file(config_path(), src);
        Settings s = load_settings();
        expect(r, s.border_color == "77", "root dotted key parsed");
        expect(r, s.unicode_glyph_map.count(0x0041) && s.unicode_glyph_map[0x0041] == "🎵",
               "\\U0001F3B5 decoded cleanly");
        expect(r, s.unicode_glyph_map.count(0xD800) == 0, "surrogate U+D800 rejected");
        expect(r, s.unicode_glyph_map.count(0x110000) == 0, "out-of-range U+110000 rejected");
    });

    suite.run("extreme_numeric_color_and_ansi_values", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        write_file(config_path(),
                   "[colors.frame]\n"
                   "border_top = " + std::to_string(INT_MIN) + "\n"
                   "border_bottom = " + std::to_string(INT_MAX) + "\n"
                   "disk_top = 0\n"
                   "disk_bottom = -999\n"
                   "metadata_key = 256\n"
                   "metadata_val = \"#FF00AA\"\n"
                   "viz_left = \"999999\"\n"
                   "viz_right = \"not_a_color\"\n"
                   "[animation]\n"
                   "visualizer_fluidity = -100\n"
                   "visualizer_degradation_speed = 9999\n"
                   "visualizer_viscosity = -5\n"
                   "disk_rotation_speed = -10.5\n"
                   "viz_bands = 1000000\n"
                   "viz_density = -99\n"
                   "[autosave]\n"
                   "delay_in_sec = -5\n");
        Settings s = load_settings();
        expect(r, s.border_color.empty(), "INT_MIN color maps to empty/default");
        expect(r, s.border_color_bottom == "255", "INT_MAX color clamped to 255");
        expect(r, s.disk_color.empty(), "0 color maps to empty/default");
        expect(r, s.disk_color_end.empty(), "-999 color maps to empty/default");
        expect(r, s.meta_key_color == "255", "256 clamped to 255");
        expect(r, s.visualizer_fluidity == 1, "fluidity clamped >= 1");
        expect(r, s.visualizer_degradation_speed == 10, "degradation clamped <= 10");
        expect(r, s.visualizer_viscosity == 0, "viscosity clamped >= 0");
        expect(r, s.disk_rotation_speed == 0.01, "disk_rotation_speed clamped >= 0.01");
        expect(r, s.viz_bands == 64, "viz_bands clamped <= 64");
        expect(r, s.viz_density == 1, "viz_density clamped >= 1");
        expect(r, s.autosave_delay_sec == 1, "delay_in_sec clamped >= 1");

        // Check ansi_for / try_parse_rgb behavior on invalid/out-of-range strings
        expect(r, ansi_for("not_a_color").empty(), "ansi_for rejects non-numeric");
        expect(r, ansi_for("-5").empty(), "ansi_for rejects negative");
        expect(r, ansi_for("0").empty(), "ansi_for treats 0 as none");
        expect(r, ansi_for("#FF00AA").empty(), "ansi_for rejects hex RGB");
        expect(r, ansi_for("999999").empty(), "ansi_for out-of-range 999999 should be rejected (got '" + ansi_for("999999") + "')");
        int rv = 0, gv = 0, bv = 0;
        expect(r, !try_parse_rgb("256", rv, gv, bv), "try_parse_rgb rejects 256");
        expect(r, !try_parse_rgb("#FF00AA", rv, gv, bv), "try_parse_rgb rejects #FF00AA");
        expect(r, brightness_percent("0") == -1, "brightness_percent returns -1 for 0");
    });

    suite.run("readonly_config_broken_symlink_and_dir_as_config", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        fs::path cfg = config_path();

        // 1. Read-only config file
        write_file(cfg, "[animation]\nlisting_style = 2\n");
        chmod(cfg.c_str(), 0400);
        Settings ro = load_settings();
        expect(r, ro.listing_style == 2, "read-only config still loads");
        ro.listing_style = 1;
        // Note: on POSIX rename() replaces a read-only file if parent dir is writable.
        save_settings(ro);
        Settings after_ro = load_settings();
        expect(r, after_ro.listing_style == 1, "atomic rename replaces read-only file in writable dir");

        // 2. Broken symlink
        fs::remove(cfg);
        fs::create_symlink(td.path() / "does_not_exist.toml", cfg);
        Settings sym = load_settings();
        expect(r, sym.listing_style == 1, "broken symlink falls back to defaults without crash");
        save_settings(sym);
        expect(r, fs::exists(cfg), "save_settings atomically replaces broken symlink");

        // 3. Config path is a directory
        fs::remove(cfg);
        fs::create_directories(cfg);
        Settings dir_cfg = load_settings();
        expect(r, dir_cfg.listing_style == 1, "directory at config_path falls back to defaults");
        save_settings(dir_cfg); // must not crash or leave .tmp behind
        expect(r, !fs::exists(cfg.string() + ".tmp"), "no stale .tmp left when config_path is a directory");
    });

    suite.run("legacy_config_txt_and_settings_txt_edge_cases", [](TestResult& r) {
        TempDir td;
        EnvGuard home("HOME", td.path().string());
        fs::path cfg_dir = td.path() / ".config" / "mousiki";
        write_file(cfg_dir / "config.txt",
                   "ColorBorderTop=cyan\n"
                   "Eliment_disk : yes\n"
                   "AutoSaveChr=\"\u266bextra\"\n"
                   "HKeyIncreaseVolume == \"+\"\n"
                   "LocalMusicPath=~/A\n"
                   "LocalMusicPath=~/A\n"
                   "LocalMusicPath=\n"
                   "font_en={\n"
                   "  A={𝓐,𝓪},\n"
                   "};\n"
                   "ClassTextAboutApp= {\n"
                   "Hello Legacy\n"
                   "};\n");
        Settings s = load_settings();
        expect(r, s.border_color == "14", "legacy named color cyan -> 14");
        expect(r, s.element_disk == true, "legacy 'yes' -> true");
        expect(r, s.autosave_chr == "♫", "AutoSaveChr keeps first UTF-8 codepoint only");
        expect(r, s.hotkeys["HKeyIncreaseVolume"] == "+", "legacy '==' hotkey parsed");
        expect(r, s.local_music_paths.size() == 1, "duplicate LocalMusicPath deduped");
        expect(r, s.font_map['A'].first == "𝓐", "legacy font_en block parsed");
        expect(r, s.about_app_lines.size() == 1 && s.about_app_lines[0] == "Hello Legacy",
               "legacy ClassTextAboutApp parsed");
    });

    suite.run("no_color_and_ansi_overflow_validation", [](TestResult& r) {
        expect(r, ansi_for("9999999999999999999999999").empty(), "huge overflow index rejected");
        expect(r, ansi_for("12abc").empty(), "trailing junk index rejected");
        expect(r, bg_ansi_for("256").empty(), "bg_ansi_for rejects 256");
        expect(r, sgr_params_for("300").empty(), "sgr_params_for rejects 300");

        {
            EnvGuard nc("NO_COLOR", "");
            expect(r, !no_color_enabled(), "empty NO_COLOR does not disable color");
            expect(r, !ansi_for("144").empty(), "empty NO_COLOR keeps ANSI output");
        }
        {
            EnvGuard nc("NO_COLOR", "1");
            expect(r, no_color_enabled(), "NO_COLOR=1 enables suppression");
            expect(r, ansi_for("144").empty(), "ansi_for suppressed under NO_COLOR");
            expect(r, bg_ansi_for("144").empty(), "bg_ansi_for suppressed under NO_COLOR");
            expect(r, sgr_params_for("144").empty(), "sgr_params_for suppressed under NO_COLOR");
            expect(r, gradient_ansi("36", "34", 0.5f).empty(), "gradient_ansi suppressed under NO_COLOR");
            std::string bar = gradient_preview_bar("36", "34", 5);
            expect(r, bar.find('\x1b') == std::string::npos && !bar.empty(),
                   "gradient_preview_bar emits plain blocks under NO_COLOR");
        }
    });

    return suite.summary();
}
