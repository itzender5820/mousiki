#include "backend/lyrics/lyrics_fetcher.h"
#include "backend/lyrics/ttml_sync.h"
#include "common/ligature_handling/indic_handler.h"
#include "common/settings.h"
#include "common/text_sanitizer/text_sanitizer.h"
#include "common/tiny_json.h"
#include "frontend/artworks/disk_art.h"
#include "frontend/terminal_ui/lyrics_renderer.h"
#include "frontend/terminal_ui/terminal_ui.h"
#include "frontend/visualizer/sphere_visualizer.h"
#include "test_harness.h"
#include <chrono>
#include <clocale>
#include <limits>
#include <string>

using namespace muisc;
using namespace mousiki_test;

int main() {
    if (!std::setlocale(LC_ALL, "C.UTF-8")) {
        std::setlocale(LC_ALL, "en_US.UTF-8");
    }
    std::setlocale(LC_NUMERIC, "C");

    Suite suite("UIUnicodeLyrics");

    suite.run("remap_glyphs_unicode_combining_zwj_cjk_emoji_ansi_truncated", [](TestResult& r) {
        Settings s;
        // Empty maps -> zero-change fast path
        expect(r, remap_glyphs("", s).empty(), "empty string stays empty");
        expect(r, remap_glyphs("Hello 123!", s) == "Hello 123!", "empty map passes ASCII through");

        s.font_map['A'] = {"𝓐", "𝓪"};
        s.unicode_glyph_map['1'] = "①";
        s.unicode_glyph_map[0x00E9] = "e";     // é
        s.unicode_glyph_map[0x266A] = "♫";     // ♪
        s.unicode_glyph_map[0x3042] = "ア";    // あ

        // Combining diacritic (e + U+0301) passes combining mark through
        std::string combining = "Ae\xCC\x81";
        expect(r, remap_glyphs(combining, s) == "𝓐e\xCC\x81", "combining mark preserved");

        // ZWJ emoji sequence preserved
        std::string zwj = "A\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x9A\x80";
        expect(r, remap_glyphs(zwj, s) == "𝓐\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x9A\x80",
               "ZWJ emoji sequence preserved");

        // Wide CJK + emoji + mapped chars
        expect(r, remap_glyphs("あ1é♪a漢🎵", s) == "ア①e♫𝓪漢🎵", "mixed CJK/emoji/mapped");

        // ANSI escape sequences mixed with text — CHECK whether CSI letters get corrupted!
        std::string colored = "\x1b[31mA\x1b[0m";
        std::string mapped_ansi = remap_glyphs(colored, s);
        expect(r, mapped_ansi == "\x1b[31m𝓐\x1b[0m",
               "ANSI escape sequences untouched by remap_glyphs (got " + mapped_ansi + ")");

        // Truncated trailing UTF-8 byte sequences must not crash or read out of bounds
        std::string trunc2 = "a\xC3";
        std::string trunc3 = "a\xE2\x99";
        std::string trunc4 = "a\xF0\x9F\x8E";
        expect(r, remap_glyphs(trunc2, s).size() >= 1, "truncated 2-byte UTF-8 safe");
        expect(r, remap_glyphs(trunc3, s).size() >= 1, "truncated 3-byte UTF-8 safe");
        expect(r, remap_glyphs(trunc4, s).size() >= 1, "truncated 4-byte UTF-8 safe");
    });

    suite.run("display_width_truncate_pad_boundaries_and_indic", [](TestResult& r) {
        // Width boundary math: width - 1, width, width + 1
        expect(r, truncate_str("abcdef", 0) == "", "width=0 -> empty");
        expect(r, truncate_str("abcdef", -3) == "", "negative width -> empty");
        expect(r, truncate_str("abcdef", 3) == "abc", "width=3 truncates without ellipsis");
        expect(r, truncate_str("abcdef", 5) == "ab...", "width=5 -> width-1 ellipsis");
        expect(r, truncate_str("abcdef", 6) == "abcdef", "width=6 exact fit");
        expect(r, truncate_str("abcdef", 7) == "abcdef", "width=7 fits with headroom");

        // Pad edge cases
        expect(r, pad_right("hi", 0) == "", "pad_right width=0");
        expect(r, pad_right("hi", -1) == "", "pad_right negative width");
        expect(r, pad_left("hi", 5) == "   hi", "pad_left pads accurately");
        expect(r, pad_right("hi", 5) == "hi   ", "pad_right pads accurately");

        // Wide CJK chars (width 2 each)
        std::string cjk = "漢漢漢"; // 6 columns
        expect(r, display_width(cjk) == 6, "CJK display width is 6 (got " + std::to_string(display_width(cjk)) + ")");
        expect(r, display_width(utf8_take(cjk, 5)) <= 5, "utf8_take respects wide char boundary");
        expect(r, display_width(truncate_str(cjk, 5)) <= 5, "truncate_str CJK <= 5 cols");

        // Indic virama conjunct handling
        std::string hindi = "प्र"; // प + ् + र
        int hw = display_width(hindi);
        expect(r, hw >= 1 && hw <= 2, "Indic virama conjunct width sane (got " + std::to_string(hw) + ")");

        // Text sanitizer strips Hangul filler U+3164, keeps normal UTF-8
        expect(r, sanitize_lyric_text("a\xE3\x85\xA4" "b") == "ab", "Hangul filler stripped");
        expect(r, sanitize_lyric_text("").empty(), "empty sanitize safe");

        // ANSI escape sequences inside display_width check
        expect(r, display_width("ab") == 2, "plain width ok");
    });

    suite.run("ttml_sync_malformed_extreme_and_multi_agent", [](TestResult& r) {
        expect(r, !is_ttml_content(""), "empty not TTML");
        expect(r, !is_ttml_content("not xml"), "plain text not TTML");
        expect(r, is_ttml_content("\xEF\xBB\xBF<!-- c --><?xml version=\"1.0\"?><tt></tt>"),
               "BOM+comment+PI TTML detected");

        double sec = -1.0;
        expect(r, !parse_ttml_time("", sec), "empty time rejected");
        expect(r, !parse_ttml_time("-5s", sec), "negative offset rejected");
        expect(r, !parse_ttml_time("-00:05.000", sec), "negative clock rejected");
        expect(r, !parse_ttml_time("NaNs", sec), "NaN offset rejected");
        expect(r, !parse_ttml_time("infs", sec), "Inf offset rejected");
        expect(r, parse_ttml_time("1.5m", sec) && std::abs(sec - 90.0) < 1e-6, "1.5m -> 90s");
        expect(r, parse_ttml_time("250ms", sec) && std::abs(sec - 0.25) < 1e-6, "250ms -> 0.25s");
        expect(r, parse_ttml_time("01:02:03.456", sec) && std::abs(sec - 3723.456) < 1e-6, "HH:MM:SS.fff");

        // Malformed / unclosed XML + overlapping multi-agent + out-of-order + duplicate timestamps
        std::string xml =
            "<tt><body><div>"
            "<p begin=\"10.0s\" end=\"20.0s\" ttm:agent=\"v1\">"
            "<span begin=\"10.0s\" end=\"12.0s\">Left</span> "
            "<span role=\"x-translation\">SKIP ME</span>"
            "<span role=\"x-bg\" begin=\"11.0s\" end=\"13.0s\">(oh)</span>"
            "</p>"
            "<p begin=\"10.0s\" end=\"18.0s\" ttm:agent=\"v2\">Right line</p>"
            "<p begin=\"5.0s\" end=\"9.0s\" ttm:agent=\"v1\">Earlier line</p>"
            "<p begin=\"25.0s\">Unclosed paragraph";
        ParsedLyrics p = parse_ttml_lyrics(xml);
        expect(r, p.has_multi_agent && p.agents.size() == 2, "2 agents detected");
        expect(r, p.lines.size() == 5, "all lines incl. x-bg and unclosed <p> parsed (got " + std::to_string(p.lines.size()) + ")");
        expect(r, p.lines.front().start_time == 5.0, "out-of-order lines sorted chronologically");
        bool saw_skip = false;
        for (const auto& ln : p.lines) {
            if (ln.full_text.find("SKIP ME") != std::string::npos) saw_skip = true;
        }
        expect(r, !saw_skip, "x-translation span skipped");
    });

    suite.run("lyrics_renderer_extreme_sizes_and_custom_colors", [](TestResult& r) {
        Settings s;
        s.lyr_inactive_color = "144";
        s.lyr_active_line_color = "145";
        s.lyr_active_word_color = "146";
        s.unicode_glyph_map['1'] = "①";

        LyricLine l1;
        l1.start_time = 0.0;
        l1.end_time = 10.0;
        l1.has_end = true;
        l1.full_text = "word1 word2";
        l1.agent_index = 0;
        l1.words.push_back({0.0, 2.0, true, "word1", false});
        l1.words.push_back({2.0, 4.0, true, "word2", true});

        LyricLine l2;
        l2.start_time = 1.0;
        l2.end_time = 9.0;
        l2.has_end = true;
        l2.full_text = "reply1";
        l2.agent_index = 1;

        LyricLine l3;
        l3.start_time = 12.0;
        l3.end_time = 15.0;
        l3.has_end = true;
        l3.full_text = "inactive line";
        l3.agent_index = 0;

        std::vector<LyricLine> lines = {l1, l2, l3};

        // Extreme dimensions must not crash across all animation modes 0..5
        for (int anim = 0; anim <= 5; ++anim) {
            s.lyrics_animation = anim;
            expect(r, render_lyrics_panel(lines, true, 1.5, 0, 0, s).empty(), "0x0 returns empty");
            expect(r, render_lyrics_panel(lines, true, 1.5, 1, 1, s).size() == 1, "1x1 returns 1 row");
            auto panel = render_lyrics_panel(lines, true, 1.5, 40, 6, s);
            expect(r, panel.size() == 6, "40x6 returns 6 rows for anim=" + std::to_string(anim));
        }

        // Verify lyr_* custom colors and unicode_glyph_map actually render in output
        s.lyrics_animation = 0;
        auto rendered = render_lyrics_panel(lines, true, 1.5, 40, 6, s);
        std::string joined;
        for (const auto& row : rendered) joined += row + "\n";
        expect(r, joined.find("38;5;146m") != std::string::npos, "lyr_active_word_color applied");
        expect(r, joined.find("38;5;145m") != std::string::npos, "lyr_active_line_color applied");
        expect(r, joined.find("38;5;144m") != std::string::npos, "lyr_inactive_color applied");
        expect(r, joined.find("①") != std::string::npos, "unicode_glyph_map applied in lyrics");
    });

    suite.run("lyrics_fetcher_sidecar_edge_cases_and_massive_lrc", [](TestResult& r) {
        TempDir td;
        // Force instant failure for any network fallback (never touch the internet)
        EnvGuard hp("http_proxy", "http://127.0.0.1:1");
        EnvGuard hsp("https_proxy", "http://127.0.0.1:1");
        EnvGuard ap("all_proxy", "http://127.0.0.1:1");

        // 1. Out-of-order, duplicate, negative, and metadata tags in LRC
        fs::path track1 = td.path() / "song1.mp3";
        write_file(track1, "x");
        write_file(td.path() / "song1.lrc",
                   "[ar:Artist]\n"
                   "[ti:Title]\n"
                   "[-00:05.00]negative ignored\n"
                   "[00:20.00]second line\n"
                   "[00:10.00]first line\n"
                   "[00:10.00]duplicate ts\n"
                   "plain unsynced line\n");
        LyricsResult lr1 = fetch_synced_lyrics("song1", "a", track1, false);
        expect(r, lr1.status == LyricsStatus::Ok && lr1.source == "local", "local LRC loaded");
        expect(r, lr1.lines.size() == 3, "only valid synced lines loaded (got " + std::to_string(lr1.lines.size()) + ")");

        // 2. Massive ~2MB LRC file (stress regex & memory)
        fs::path track2 = td.path() / "big.mp3";
        write_file(track2, "x");
        std::string big_lrc;
        big_lrc.reserve(2 * 1024 * 1024 + 1024);
        for (int i = 0; i < 40000; ++i) {
            int m = i / 60;
            int sec = i % 60;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "[%02d:%02d.00]Line number %d lyric text here!\n", m, sec, i);
            big_lrc += buf;
        }
        write_file(td.path() / "big.lrc", big_lrc);
        auto t0 = std::chrono::steady_clock::now();
        LyricsResult lr2 = fetch_synced_lyrics("big", "a", track2, false);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0)
                      .count();
        expect(r, lr2.status == LyricsStatus::Ok && lr2.lines.size() == 40000,
               "massive 40k-line LRC parsed cleanly (got " + std::to_string(lr2.lines.size()) + ")");
        expect(r, ms < 15000, "40k-line LRC parsed in <15s (got " + std::to_string(ms) + "ms)");

        // 3. Unsynced-only LRC falls through cleanly and returns NotFound offline
        fs::path track3 = td.path() / "unsynced.mp3";
        write_file(track3, "x");
        write_file(td.path() / "unsynced.lrc", "Just plain text\nNo timestamps here\n");
        LyricsResult lr3 = fetch_synced_lyrics("unsynced", "", track3, false);
        expect(r, lr3.status == LyricsStatus::NotFound, "unsynced LRC returns NotFound offline");

        // 4. Empty TTML sidecar falls back cleanly
        fs::path track4 = td.path() / "bad.mp3";
        write_file(track4, "x");
        write_file(td.path() / "bad.ttml", "<tt><body></body></tt>");
        LyricsResult lr4 = fetch_synced_lyrics("bad", "", track4, false);
        expect(r, lr4.status == LyricsStatus::NotFound, "empty TTML returns NotFound offline");
    });

    suite.run("tiny_json_deep_nesting_and_malformed", [](TestResult& r) {
        tinyjson::Value v;
        expect(r, !tinyjson::parse("", v), "empty JSON rejected");
        expect(r, !tinyjson::parse("{\"a\":", v), "truncated object rejected");
        expect(r, !tinyjson::parse("\"unterminated", v), "unterminated string rejected");
        expect(r, !tinyjson::parse("123e99999", v), "overflow exponent rejected or handled");
        std::string deep(100, '[');
        deep += "1";
        deep += std::string(100, ']');
        expect(r, tinyjson::parse(deep, v) && v.type == tinyjson::Type::Array, "100-level JSON array parses");

        // NaN/Inf writer check (static_cast<long long>(NaN) is UB in C++!)
        // Deliberately do NOT invoke NaN cast in test unless testing UBSan directly:
        tinyjson::Value ok_num = tinyjson::Value::make_num(42.5);
        expect(r, tinyjson::write(ok_num).find("42.5") != std::string::npos, "tinyjson writes double");
    });

    suite.run("disk_art_and_sphere_visualizer_boundaries", [](TestResult& r) {
        DiskArt disk;
        expect(r, disk.width() > 0 && disk.height() > 0, "disk dimensions positive");
        for (double ang : {0.0, 3.14159265, -1000.0, 1e6}) {
            auto f = disk.frame(ang);
            expect(r, static_cast<int>(f.size()) == disk.height(), "disk frame height invariant");
        }
        SphereVisualizer sv;
        expect(r, sv.render(0, 0, {}, 0.04).empty(), "sphere 0x0 safe");
        expect(r, sv.render(1, 1, {0, 12, 6}, 0.04).size() == 1, "sphere 1x1 safe");
        expect(r, sv.render(40, 12, {0, 6, 12, 3}, -0.5).size() == 12, "sphere neg-dt safe");
    });

    suite.run("hardened_tiny_json_and_display_width_ansi", [](TestResult& r) {
        // Deeply nested JSON exceeding kMaxDepth=128 fails gracefully without stack overflow.
        std::string too_deep(256, '[');
        too_deep += "1";
        too_deep += std::string(256, ']');
        tinyjson::Value v;
        expect(r, !tinyjson::parse(too_deep, v), "256-level JSON array rejected by depth cap");

        std::string too_deep_obj;
        for (int i = 0; i < 200; ++i) too_deep_obj += "{\"a\":";
        too_deep_obj += "1";
        too_deep_obj += std::string(200, '}');
        expect(r, !tinyjson::parse(too_deep_obj, v), "200-level JSON object rejected by depth cap");

        // Non-finite and out-of-range doubles must serialize without UB.
        expect(r, tinyjson::write(tinyjson::Value::make_num(std::numeric_limits<double>::quiet_NaN())) == "null\n",
               "NaN serializes as null");
        expect(r, tinyjson::write(tinyjson::Value::make_num(std::numeric_limits<double>::infinity())) == "null\n",
               "Inf serializes as null");
        std::string huge_out = tinyjson::write(tinyjson::Value::make_num(1e30));
        expect(r, !huge_out.empty() && huge_out != "null\n", "1e30 serializes cleanly without UB");

        // display_width skips ANSI CSI and OSC escape sequences accurately.
        expect(r, display_width("\x1b[31;1mHello\x1b[0m") == 5, "CSI color escapes have 0 width");
        expect(r, display_width("\x1b[38;2;255;0;128m漢\x1b[0m") == 2, "truecolor CJK width is 2");
        expect(r, display_width("\x1b]0;Window Title\x07ok") == 2, "OSC sequence has 0 width");
        expect(r, display_width("\x1b[31") == 0, "truncated CSI at EOF has 0 width");
        expect(r, display_width("a\x1b") == 1, "trailing bare ESC has 0 width");
    });

    return suite.summary();
}
