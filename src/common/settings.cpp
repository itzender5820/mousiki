#include "settings.h"
#include "error_codes.h"
#include "text_sanitizer/utf8_util.h"
#include "tiny_toml.h"
#include "xdg_paths.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <unordered_map>

namespace muisc {

// =====================================================================
// Preset ANSI codes
// =====================================================================

// Migrates a color value from the old named-preset scheme ("cyan",
// "white", ...) to the new bare-number scheme, so a config.txt saved by
// an older build keeps working (and importantly, keeps *displaying* as a
// number in the settings panel) instead of silently going colorless the
// first time ansi_for() can't std::stoi() it. Anything already numeric,
// empty, or unrecognized passes through unchanged.
std::string normalize_color_value(const std::string& value) {
    static const std::unordered_map<std::string, std::string> legacy = {
        {"black", "0"}, {"red", "9"}, {"green", "10"}, {"yellow", "11"},
        {"blue", "12"}, {"magenta", "13"}, {"cyan", "14"}, {"white", "15"}, {"gray", "8"}, {"grey", "8"},
    };
    auto it = legacy.find(value);
    return (it != legacy.end()) ? it->second : value;
}

bool no_color_enabled() {
    const char* v = std::getenv("NO_COLOR");
    return v != nullptr && v[0] != '\0';
}

static bool parse_color_index(const std::string& color_name, int& out) {
    if (color_name.empty()) return false;
    int v = 0;
    for (char ch : color_name) {
        if (ch < '0' || ch > '9') return false;
        v = v * 10 + (ch - '0');
        if (v > 255) return false;
    }
    if (v <= 0) return false;
    out = v;
    return true;
}

// Preserves the reference direct-SGR mapping for 30-47 and 90-107 so built-in
// defaults ("90", "36", "34", "32", "33") keep their exact terminal colors,
// while strictly rejecting 0, negatives, non-digits, overflow, and > 255.
std::string ansi_for(const std::string& color_name, bool /*bold*/) {
    if (no_color_enabled()) return "";
    int v = 0;
    if (!parse_color_index(color_name, v)) return "";
    if (v >= 30 && v <= 47) return "\x1b[" + std::to_string(v) + "m";
    if (v >= 90 && v <= 107) return "\x1b[" + std::to_string(v) + "m";
    return "\x1b[38;5;" + std::to_string(v) + "m";
}

std::string bg_ansi_for(const std::string& color_name) {
    if (no_color_enabled()) return "";
    int v = 0;
    if (!parse_color_index(color_name, v)) return "";
    if (v >= 30 && v <= 47) return "\x1b[" + std::to_string(v) + "m";
    if (v >= 90 && v <= 107) return "\x1b[" + std::to_string(v) + "m";
    return "\x1b[48;5;" + std::to_string(v) + "m";
}

std::string sgr_params_for(const std::string& color_name) {
    if (no_color_enabled()) return "";
    int v = 0;
    if (!parse_color_index(color_name, v)) return "";
    if ((v >= 30 && v <= 47) || (v >= 90 && v <= 107)) return std::to_string(v);
    return "38;5;" + std::to_string(v);
}

// =====================================================================
// RGB extraction & brightness
// =====================================================================

// Approximate RGB table for ANSI 256-color indices 0-255.
namespace {
struct RGB { int r, g, b; };

RGB ansi256_to_rgb(int idx) {
    // Standard 16 colors (0-15)
    static const RGB basic16[16] = {
        {0,0,0}, {128,0,0}, {0,128,0}, {128,128,0},
        {0,0,128}, {128,0,128}, {0,128,128}, {192,192,192},
        {128,128,128}, {255,0,0}, {0,255,0}, {255,255,0},
        {0,0,255}, {255,0,255}, {0,255,255}, {255,255,255}
    };
    if (idx >= 0 && idx < 16) return basic16[idx];
    // 216-color cube (indices 16-231): 6×6×6
    if (idx >= 16 && idx <= 231) {
        int ci = idx - 16;
        int bi = ci % 6;
        int gi = (ci / 6) % 6;
        int ri = ci / 36;
        auto v = [](int c) -> int { return c == 0 ? 0 : 55 + 40 * c; };
        return {v(ri), v(gi), v(bi)};
    }
    // Grayscale (indices 232-255)
    if (idx >= 232 && idx <= 255) {
        int g = 8 + (idx - 232) * 10;
        return {g, g, g};
    }
    return {255, 255, 255};
}
} // namespace

bool try_parse_rgb(const std::string& color_value, int& r, int& g, int& b) {
    int idx = 0;
    if (!parse_color_index(color_value, idx)) return false;
    RGB c = ansi256_to_rgb(idx);
    r = c.r; g = c.g; b = c.b;
    return true;
}

int brightness_percent(const std::string& color_value) {
    int r, g, b;
    if (!try_parse_rgb(color_value, r, g, b)) return -1;
    double lum = 0.299 * r + 0.587 * g + 0.114 * b;
    return static_cast<int>(std::clamp(lum / 255.0 * 100.0, 0.0, 100.0));
}

// =====================================================================
// Gradient interpolation
// =====================================================================

std::string gradient_ansi(const std::string& start, const std::string& end, float t, bool bold) {
    if (no_color_enabled()) return "";
    if (end.empty()) return ansi_for(start, bold);
    int r0, g0, b0, r1, g1, b1;
    if (!try_parse_rgb(start, r0, g0, b0) || !try_parse_rgb(end, r1, g1, b1)) {
        return ansi_for(start, bold);
    }
    t = std::clamp(t, 0.0f, 1.0f);
    int r = static_cast<int>(r0 + (r1 - r0) * t);
    int g = static_cast<int>(g0 + (g1 - g0) * t);
    int b = static_cast<int>(b0 + (b1 - b0) * t);
    return "\x1b[38;2;" + std::to_string(r) + ";" + std::to_string(g) + ";" + std::to_string(b) + "m";
}

std::string multi_stop_gradient_ansi(const std::string& left, const std::string& center,
                                      const std::string& right, float t) {
    if (center.empty()) return gradient_ansi(left, right, t);
    t = std::clamp(t, 0.0f, 1.0f);
    if (t <= 0.5f) {
        return gradient_ansi(left, center, t * 2.0f);
    } else {
        return gradient_ansi(center, right, (t - 0.5f) * 2.0f);
    }
}

// A horizontal strip of `width` filled blocks, smoothly interpolated
// between `start` and `end` -- used for the small preview swatches in the
// settings panel (e.g. Border/Disk/Viz's Top-Bottom color pair).
std::string gradient_preview_bar(const std::string& start, const std::string& end, int width) {
    if (width <= 0) return "";
    if (no_color_enabled()) {
        std::string plain;
        for (int i = 0; i < width; ++i) plain += "\u2588";
        return plain;
    }
    std::string out;
    for (int i = 0; i < width; ++i) {
        float t = (width > 1) ? static_cast<float>(i) / (width - 1) : 0.0f;
        out += gradient_ansi(start, end, t, false) + "\u2588";
    }
    return out + "\x1b[0m";
}

// =====================================================================
// ANSI 256-color + brightness parsing
// =====================================================================

std::string parse_ansi256_brightness(const std::string& value) {
    // Legacy-settings.txt-migration format: "index,brightness" (e.g.
    // "39,100"). The rest of the app now only understands bare 256-color
    // indices ("0".."255"), so brightness scaling can't be preserved here
    // the way it used to (that required emitting a truecolor SGR string,
    // which is no longer a valid stored value) -- this just recovers the
    // base index and drops the brightness scaling.
    auto comma = value.find(',');
    if (comma == std::string::npos) return value;
    try {
        int idx = std::stoi(value.substr(0, comma));
        if (idx >= 0 && idx <= 255) return std::to_string(idx);
    } catch (...) {}
    return value;
}

// =====================================================================
// Font map
// =====================================================================

std::string apply_font_map(const std::string& text,
                            const std::unordered_map<char, std::pair<std::string, std::string>>& font_map) {
    if (font_map.empty()) return text;
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (static_cast<unsigned char>(c) >= 0x80) { 
            out += c; 
            continue; 
        } // pass multi-byte UTF-8 through untouched
        
        char key = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        auto it = font_map.find(key);
        if (it != font_map.end()) {
            bool upper = std::isupper(static_cast<unsigned char>(c));
            out += upper ? it->second.first : it->second.second;
        } else {
            out += c;
        }
    }
    return out;
}

static void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

static bool parse_codepoint_spec(const std::string& raw, uint32_t& out) {
    if (raw.size() < 3) return false;
    size_t pos = 0;
    if ((raw[0] == 'U' || raw[0] == 'u') && raw[1] == '+') {
        pos = 2;
    } else if (raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X')) {
        pos = 2;
    } else {
        return false;
    }
    if (raw.size() - pos > 8) return false;
    uint32_t v = 0;
    for (size_t i = pos; i < raw.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        int h = -1;
        if (c >= '0' && c <= '9') h = c - '0';
        else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
        if (h < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(h);
    }
    if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return false;
    out = v;
    return true;
}

static bool parse_unicode_key(const std::string& key, uint32_t& out) {
    if (key.empty()) return false;
    if (parse_codepoint_spec(key, out)) return true;
    int expected = utf8_seq_len(static_cast<unsigned char>(key[0]));
    if (static_cast<size_t>(expected) != key.size()) return false;
    if (expected > 1) {
        for (int k = 1; k < expected; ++k) {
            if ((static_cast<unsigned char>(key[k]) & 0xC0) != 0x80) return false;
        }
    }
    size_t idx = 0;
    uint32_t cp = utf8_decode(key, idx);
    if (idx != key.size() || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    out = cp;
    return true;
}

static std::string parse_unicode_replacement(const std::string& raw) {
    uint32_t cp = 0;
    if (parse_codepoint_spec(raw, cp)) {
        std::string encoded;
        append_utf8_cp(encoded, cp);
        return encoded;
    }
    return raw;
}

static std::string format_unicode_map_key(uint32_t cp) {
    if (cp < 0x20 || cp == 0x7F) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "U+%04X", cp);
        return tinytoml::quote_string(buf);
    }
    std::string utf8;
    append_utf8_cp(utf8, cp);
    return tinytoml::quote_string(utf8);
}

static size_t skip_ansi_escape(const std::string& text, size_t i) {
    const size_t n = text.size();
    if (i >= n || text[i] != '\x1b') return i;
    ++i;
    if (i >= n) return n;
    unsigned char next = static_cast<unsigned char>(text[i]);
    if (next == '[') {
        // CSI sequence: ESC [ <param/intermediate 0x20..0x3F>* <final 0x40..0x7E>
        ++i;
        while (i < n) {
            unsigned char b = static_cast<unsigned char>(text[i]);
            if (b >= 0x40 && b <= 0x7E) return i + 1;
            if (b < 0x20 || b > 0x3F) return i;
            ++i;
        }
        return n;
    }
    if (next == ']') {
        // OSC sequence: ESC ] ... (BEL or ESC \)
        ++i;
        while (i < n) {
            if (text[i] == '\x07') return i + 1;
            if (text[i] == '\x1b' && i + 1 < n && text[i + 1] == '\\') return i + 2;
            ++i;
        }
        return n;
    }
    // Standard 2-byte escape sequence (ESC + 0x20..0x7E).
    if (next >= 0x20 && next <= 0x7E) return i + 1;
    return i;
}

std::string remap_glyphs(const std::string& text, const Settings& settings) {
    if (settings.font_map.empty() && settings.unicode_glyph_map.empty()) return text;
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\x1b') {
            size_t end = skip_ansi_escape(text, i);
            out.append(text, i, end - i);
            i = end;
            continue;
        }
        size_t start = i;
        uint32_t cp = utf8_decode(text, i);
        if (!settings.unicode_glyph_map.empty()) {
            auto uit = settings.unicode_glyph_map.find(cp);
            if (uit != settings.unicode_glyph_map.end()) {
                out += uit->second;
                continue;
            }
        }
        if (cp < 0x80 && !settings.font_map.empty()) {
            unsigned char c = static_cast<unsigned char>(cp);
            if (std::isalpha(c)) {
                char key = static_cast<char>(std::toupper(c));
                auto it = settings.font_map.find(key);
                if (it != settings.font_map.end()) {
                    out += std::isupper(c) ? it->second.first : it->second.second;
                    continue;
                }
            }
        }
        out.append(text, start, i - start);
    }
    return out;
}

// =====================================================================
// Play mode
// =====================================================================

const char* play_mode_name(int mode) {
    switch (mode) {
        case 1: return "loop";
        case 2: return "shuffle";
        case 3: return "stop";
        case 4: return "repeat queue";
        default: return "list";
    }
}

// =====================================================================
// Themes
// =====================================================================

const std::vector<std::string>& theme_names() {
    static const std::vector<std::string> names = {"default", "neon", "mono", "sunset", "forest"};
    return names;
}

void apply_theme(Settings& s, const std::string& theme_name) {
    if (theme_name == "neon") {
        s.disk_color = "13"; s.disk_color_end = "14";
        s.border_color = "13";
        s.active_line_color = "15"; s.active_word_color = "10"; s.inactive_line_color = "8";
        s.progress_remaining_color = "8"; s.progress_played_color = "10";
        s.list_color = "15"; s.list_playing_color = "10"; s.list_cursor_color = "13";
        s.queue_color = "15"; s.queue_playing_color = "10";
        s.button_color = "13";
        s.visualizer_color = "13"; s.visualizer_color_end = "10";
    } else if (theme_name == "mono") {
        s.disk_color = "15"; s.disk_color_end.clear();
        s.border_color = "8";
        s.active_line_color = "15"; s.active_word_color = "15"; s.inactive_line_color = "8";
        s.progress_remaining_color = "8"; s.progress_played_color = "15";
        s.list_color = "15"; s.list_playing_color = "15"; s.list_cursor_color = "8";
        s.queue_color = "15"; s.queue_playing_color = "15";
        s.button_color = "15";
        s.visualizer_color = "15"; s.visualizer_color_end.clear();
    } else if (theme_name == "sunset") {
        s.disk_color = "11"; s.disk_color_end = "9";
        s.border_color = "9";
        s.active_line_color = "11"; s.active_word_color = "9"; s.inactive_line_color = "8";
        s.progress_remaining_color = "8"; s.progress_played_color = "11";
        s.list_color = "15"; s.list_playing_color = "11"; s.list_cursor_color = "9";
        s.queue_color = "15"; s.queue_playing_color = "11";
        s.button_color = "9";
        s.visualizer_color = "11"; s.visualizer_color_end = "9";
    } else if (theme_name == "forest") {
        s.disk_color = "10"; s.disk_color_end = "11";
        s.border_color = "10";
        s.active_line_color = "15"; s.active_word_color = "10"; s.inactive_line_color = "8";
        s.progress_remaining_color = "8"; s.progress_played_color = "10";
        s.list_color = "15"; s.list_playing_color = "10"; s.list_cursor_color = "10";
        s.queue_color = "15"; s.queue_playing_color = "10";
        s.button_color = "10";
        s.visualizer_color = "10"; s.visualizer_color_end = "11";
    } else { // "default"
        s.disk_color = "14"; s.disk_color_end = "12";
        s.border_color = "8";
        s.active_line_color = "15"; s.active_word_color = "14"; s.inactive_line_color = "8";
        s.progress_remaining_color = "8"; s.progress_played_color = "14";
        s.list_color = "15"; s.list_playing_color = "14"; s.list_cursor_color = "14";
        s.queue_color = "15"; s.queue_playing_color = "14";
        s.button_color = "15";
        s.visualizer_color = "14"; s.visualizer_color_end = "13";
    }
    s.theme_name = theme_name;
}

// =====================================================================
// Default hotkeys
// =====================================================================

void apply_default_hotkeys(Settings& s) {
    // Merged per-key (not "only if the whole map is empty") so that a
    // config.txt which only sets SOME hotkeys -- e.g. an older config
    // saved before new actions like HKeyConsole/HKeyToggleMute existed,
    // or one where the user deliberately left a line out/blank -- still
    // gets sane defaults for whatever it didn't specify, instead of
    // those actions silently having no key bound at all.
    {
        static const std::unordered_map<std::string, std::string> defaults = {
            {"HKeySetting",                     "s"},
            {"HKeyNavigateUp",                  "ARROW_KEY_UP"},
            {"HKeyNavigateDown",                "ARROW_KEY_DOWN"},
            {"HKeyPlay",                        "ENTER"},
            {"HKeySearch",                      "/"},
            {"HKeySearchOnline",                "/s:"},
            {"HKeyPlayNextSong",                "n"},
            {"HKeyPlayPreviousSong",            "b"},
            {"HKeySeekForward",                 "ARROW_KEY_RIGHT"},
            {"HKeySeekBackward",                "ARROW_KEY_LEFT"},
            {"HKeyIncreaseVolume",              "+"},
            {"HKeyDecreaseVolume",              "-"},
            {"HKeyToggleRepeat",                "r"},
            {"HKeyToggleShuffle",               "z"},
            {"HKeyAddHoveringSongToQueue",      "a"},
            {"HKeyRemoveHoveringSongFromQueue", "d"},
            {"HKeySwitchBetweenCards",          "TAB"},
            {"HKeyTogglePlayPause",             "p"},
            {"HKeyCyclePlayMode",               "m"},
            {"HKeyFilterForFolder",             "f"},
            {"HKeyClearFilter",                 "c"},
            {"HKeyQuit",                        "q"},
            {"HKeyResetPreference",             "e"},
            {"HKeyDownloadStream",              "y"},
            {"HKeyRefreshUi",                   "k"},
            {"HKeyConsole",                     "t"},
            {"HKeyToggleMute",                  "x"},
            {"HKeyCheatsheet",                  "?"},
            {"HKeyRetryLyrics",                 "l"},
        };
        for (const auto& [action, key] : defaults) {
            // Only fill actions that are entirely absent from the config.
            // A key explicitly set to "" (user unbound it on purpose) is
            // left alone rather than silently re-bound.
            if (s.hotkeys.find(action) == s.hotkeys.end()) s.hotkeys[action] = key;
        }
    }
}

// =====================================================================
// Config file path
// =====================================================================

fs::path config_path() {
    return xdg_config_dir() / "config.toml";
}

// Legacy paths for migration
static fs::path legacy_config_txt_path() {
    return xdg_config_dir() / "config.txt";
}

static fs::path legacy_settings_path() {
    return xdg_config_dir() / "settings.txt";
}

// =====================================================================
// Parsing helpers
// =====================================================================

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// Strip surrounding quotes: "value" -> value
static std::string unquote(const std::string& s) {
    std::string t = trim(s);
    if (!t.empty() && t.back() == ';') {
        t.pop_back();
        t = trim(t);
    }
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        return t.substr(1, t.size() - 2);
    }
    return t;
}

static bool parse_bool(const std::string& v) {
    std::string s = trim(v);
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s == "yes" || s == "true" || s == "1";
}

static std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string first_utf8_char(const std::string& v) {
    if (v.empty()) return "";
    unsigned char c0 = static_cast<unsigned char>(v[0]);
    size_t len = 1;
    if ((c0 & 0x80) == 0x00) len = 1;
    else if ((c0 & 0xE0) == 0xC0) len = 2;
    else if ((c0 & 0xF0) == 0xE0) len = 3;
    else if ((c0 & 0xF8) == 0xF0) len = 4;
    return v.substr(0, std::min(len, v.size()));
}

static std::string expand_tilde_path(std::string path) {
    path = trim(path);
    if (!path.empty() && path[0] == '~') {
        const char* home = std::getenv("HOME");
        if (home) path = std::string(home) + path.substr(1);
    }
    return path;
}

static int parse_play_mode_str(const std::string& raw) {
    std::string v = to_lower_str(trim(raw));
    if (v == "loop") return 1;
    if (v == "shuffle") return 2;
    if (v == "stop") return 3;
    if (v == "repeat queue") return 4;
    return 0;
}

static int parse_lyrics_alignment_str(const std::string& raw) {
    std::string v = to_lower_str(trim(raw));
    if (v == "left") return 1;
    if (v == "right") return 2;
    return 0;
}

static int parse_lyrics_animation_str(const std::string& raw) {
    std::string v = to_lower_str(trim(raw));
    if (v == "word_by_word" || v == "word by word") return 1;
    if (v == "letter_by_letter" || v == "letter by letter") return 2;
    if (v == "only_active_line" || v == "active line only") return 3;
    if (v == "only_active_word" || v == "active word only") return 4;
    if (v == "line_by_line" || v == "line by line") return 5;
    return 0;
}

static const char* lyrics_animation_name(int anim) {
    switch (anim) {
        case 1: return "word by word";
        case 2: return "letter by letter";
        case 3: return "active line only";
        case 4: return "active word only";
        case 5: return "line by line";
        default: return "full";
    }
}

struct HotkeyMapEntry {
    const char* toml_key;
    const char* action_name;
};

static constexpr HotkeyMapEntry kHotkeyTomlMap[] = {
    {"setting",           "HKeySetting"},
    {"navigate_up",       "HKeyNavigateUp"},
    {"navigate_down",     "HKeyNavigateDown"},
    {"play",              "HKeyPlay"},
    {"play_next",         "HKeyPlayNextSong"},
    {"play_prev",         "HKeyPlayPreviousSong"},
    {"toggle_play_pause", "HKeyTogglePlayPause"},
    {"cycle_play_mode",   "HKeyCyclePlayMode"},
    {"toggle_repeat",     "HKeyToggleRepeat"},
    {"toggle_shuffle",    "HKeyToggleShuffle"},
    {"search",            "HKeySearch"},
    {"search_online",     "HKeySearchOnline"},
    {"seek_forward",      "HKeySeekForward"},
    {"seek_backward",     "HKeySeekBackward"},
    {"volume_up",         "HKeyIncreaseVolume"},
    {"volume_down",       "HKeyDecreaseVolume"},
    {"queue_add",         "HKeyAddHoveringSongToQueue"},
    {"queue_remove",      "HKeyRemoveHoveringSongFromQueue"},
    {"switch_cards",      "HKeySwitchBetweenCards"},
    {"filter_folder",     "HKeyFilterForFolder"},
    {"clear_filter",      "HKeyClearFilter"},
    {"quit",              "HKeyQuit"},
    {"reset_preference",  "HKeyResetPreference"},
    {"download_stream",   "HKeyDownloadStream"},
    {"console",           "HKeyConsole"},
    {"refresh_ui",        "HKeyRefreshUi"},
    {"retry_lyrics",      "HKeyRetryLyrics"},
    {"toggle_mute",       "HKeyToggleMute"},
    {"cheatsheet",        "HKeyCheatsheet"},
};

static std::string toml_hotkey_to_action(const std::string& key) {
    for (const auto& m : kHotkeyTomlMap) {
        if (key == m.toml_key) return m.action_name;
    }
    return key;
}

static std::string action_to_toml_hotkey(const std::string& action) {
    for (const auto& m : kHotkeyTomlMap) {
        if (action == m.action_name) return m.toml_key;
    }
    return action;
}

static std::optional<std::string> toml_color_to_internal(const tinytoml::Value& v) {
    if (v.type == tinytoml::Type::Int) {
        if (v.i <= 0) return std::string("");
        return std::to_string(std::clamp<int64_t>(v.i, 1, 255));
    }
    if (v.type == tinytoml::Type::String) {
        std::string t = trim(v.str);
        if (t.empty() || t == "-1" || t == "0") return std::string("");
        return normalize_color_value(parse_ansi256_brightness(t));
    }
    return std::nullopt;
}

static int internal_color_to_toml(const std::string& c) {
    if (c.empty()) return -1;
    try {
        int v = std::stoi(c);
        return (v > 0 && v <= 255) ? v : -1;
    } catch (...) {
        return -1;
    }
}

// Parse font_en block: font_en={ A={A,a}, B={B,b}, ... };
static void parse_font_block(std::ifstream& in, Settings& s) {
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        if (t.find("};") != std::string::npos || t == "}") break;
        // Expected: A={A,a},  or  A={𝓐,𝓪},
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string letter_str = trim(t.substr(0, eq));
        if (letter_str.empty()) continue;
        char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(letter_str[0])));
        // Parse {upper,lower}
        size_t ob = t.find('{', eq);
        size_t cb = t.find('}', ob != std::string::npos ? ob : 0);
        if (ob == std::string::npos || cb == std::string::npos) continue;
        std::string inner = t.substr(ob + 1, cb - ob - 1);
        size_t comma = inner.find(',');
        if (comma == std::string::npos) continue;
        std::string upper_glyph = trim(inner.substr(0, comma));
        std::string lower_glyph = trim(inner.substr(comma + 1));
        if (!upper_glyph.empty() && !lower_glyph.empty()) {
            s.font_map[letter] = {upper_glyph, lower_glyph};
        }
    }
}

static void parse_about_app_block(std::ifstream& in, Settings& s) {
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t == "};" || t == "}") break;
        s.about_app_lines.push_back(line);
    }
    // Trim trailing blank lines so the About tab doesn't end in empty rows.
    while (!s.about_app_lines.empty() && trim(s.about_app_lines.back()).empty()) s.about_app_lines.pop_back();
}

// =====================================================================
// Load settings from config.txt
// =====================================================================

static Settings load_from_config(const fs::path& path) {
    Settings s;
    std::ifstream in(path);
    if (!in.is_open()) return s;

    std::string line;
    while (std::getline(in, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;

        // Font block
        if (t.find("font_en") != std::string::npos && t.find('{') != std::string::npos) {
            parse_font_block(in, s);
            continue;
        }
        // About App text block
        if (t.find("ClassTextAboutApp") != std::string::npos && t.find('{') != std::string::npos) {
            parse_about_app_block(in, s);
            continue;
        }

        // Try "key : value" (element toggles)
        size_t colon = t.find(':');
        // Try "key == value" (colors, hotkeys, viz)
        size_t eq2 = t.find("==");
        // Try 'key="value"' (border chars)
        size_t eq1 = t.find('=');

        std::string key, value;

        if (eq2 != std::string::npos && (colon == std::string::npos || eq2 < colon)) {
            // "key == value" format
            key = trim(t.substr(0, eq2));
            value = trim(t.substr(eq2 + 2));
        } else if (colon != std::string::npos && (eq1 == std::string::npos || colon < eq1)) {
            // "key : value" format
            key = trim(t.substr(0, colon));
            value = trim(t.substr(colon + 1));
        } else if (eq1 != std::string::npos) {
            // "key=value" or 'key="value"' format
            key = trim(t.substr(0, eq1));
            value = trim(t.substr(eq1 + 1));
        } else {
            continue;
        }

        // --- New CamelCase config key names (current config.txt format) --
        // map straight onto the existing internal keys below, so the rest
        // of this loop doesn't need to change at all. Old-format keys
        // (still handled further down) keep working too, for anyone with
        // an existing config file.
        static const std::unordered_map<std::string, std::string> kKeyAliases = {
            {"ColorBorderTop", "border_color"}, {"ColorBorderBottom", "border_color_bottom"},
            {"ColorDiskTop", "disk_color"}, {"ColorDiskBottom", "disk_color_end"},
            {"ColorMetadataKey", "meta_key_color"}, {"ColorMetadataVal", "meta_val_color"},
            {"ColorVizLeft", "visualizer_color"}, {"ColorVizRight", "visualizer_color_end"},
            {"ColorProgressBarPlayed", "progress_played_color"}, {"ColorProgressBarPending", "progress_remaining_color"},
            {"ColorListInactiveFg", "list_color"}, {"ColorListInactiveBg", "list_inactive_bg_color"},
            {"ColorListPlayingFg", "list_playing_color"}, {"ColorListPlayingBg", "list_playing_bg_color"},
            {"ColorListCursorFg", "list_cursor_color"}, {"ColorListCursorBg", "list_cursor_bg_color"},
            {"ColorQueueInactiveFg", "queue_color"}, {"ColorQueueInactiveBg", "queue_inactive_bg_color"},
            {"ColorQueuePlayingFg", "queue_playing_color"}, {"ColorQueuePlayingBg", "queue_playing_bg_color"},
            {"ColorQueueCursorFg", "queue_cursor_color"}, {"ColorQueueCursorBg", "queue_cursor_bg_color"},
            {"ColorLyricsInactiveFg", "inactive_line_color"}, {"ColorLyricsInactiveBg", "inactive_line_bg_color"},
            {"ColorLyricsActiveLineFg", "active_line_color"}, {"ColorLyricsActiveLineBg", "active_line_bg_color"},
            {"ColorLyricsActiveWordFg", "active_word_color"}, {"ColorLyricsActiveWordBg", "active_word_bg_color"},
            {"ElimentDisk", "Eliment_disk"}, {"ElimentDummyButtons", "Element_dummy_buttons"},
            {"ElimentQueue", "Eliment_queue"}, {"ElimentWaveForm", "Eliment_waveform_progress_bar"},
            {"ElimentLyrics", "Eliment_lyrics"}, {"LyricsPlaceholderBall", "Eliment_lyrics_placeholder_ball"},
            {"Visualizer", "Eliment_visualizer"},
            {"VisualizerFluidity", "visualizer_fluidity"}, {"DiskRotationSpeed", "disk_rotation_speed"},
            {"VisualizerDegradationSpeed", "visualizer_degradation_speed"}, {"VisualizerViscosity", "visualizer_viscosity"},
            {"LyricsAlignment", "lyrics_alignment"}, {"LyricsAnimation", "lyrics_animation"},
            {"UpperLeftCorner", "upper_left_corner"}, {"UpperRightCorner", "upper_right_corner"},
            {"BottomLeftCorner", "bottom_left_corner"}, {"LowerRightCorner", "lower_right_corner"},
            {"Vertical", "vertical"}, {"Horizontal", "horizontal"},
            {"Seprator", "seprator"}, {"ListSeparator", "list_separator"},
        };
        {
            auto it = kKeyAliases.find(key);
            if (it != kKeyAliases.end()) key = it->second;
        }
        // These two don't map onto an existing key 1:1 (string enum ->
        // bool / int), so they're handled directly instead of aliased.
        if (key == "WaveformStyle") { s.waveform_smooth = (value == "smooth"); continue; }
        if (key == "PlaybackMode") {
            std::string v = value;
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (v == "loop") s.play_mode = 1;
            else if (v == "shuffle") s.play_mode = 2;
            else if (v == "stop") s.play_mode = 3;
            else if (v == "repeat queue") s.play_mode = 4;
            else s.play_mode = 0; // "list" or anything unrecognized
            continue;
        }
        if (key == "ListingStyle" || key == "Listing style" || key == "listing_style") {
            std::string v = unquote(value);
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (v == "2" || v == "new") s.listing_style = 2;
            else if (v == "1" || v == "legacy") s.listing_style = 1;
            continue;
        }
        if (key == "SortAs" || key == "sort_as") {
            std::string v = unquote(value);
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (v == "az" || v == "a-z") s.sort_as = 0;
            else if (v == "za" || v == "z-a") s.sort_as = 1;
            else if (v == "abc" || v == "discovery") s.sort_as = 2;
            continue;
        }

        // --- Element toggles ---
        if (key == "Eliment_disk" || key == "Element_disk") { s.element_disk = parse_bool(value); continue; }
        if (key == "Element_dummy_buttons") { s.element_dummy_buttons = parse_bool(value); continue; }
        if (key == "Eliment_queue" || key == "Element_queue") { s.element_queue = parse_bool(value); continue; }
        if (key == "Eliment_waveform_progress_bar" || key == "Element_waveform") { s.element_waveform = parse_bool(value); continue; }
        if (key == "Eliment_lyrics" || key == "Element_lyrics") { s.element_lyrics = parse_bool(value); continue; }
        if (key == "Eliment_lyrics_placeholder_ball" || key == "Element_lyrics_placeholder_ball") { s.element_lyrics_placeholder_ball = parse_bool(value); continue; }
        if (key == "lyrics_alignment") {
            std::string v = value;
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (v == "left") s.lyrics_alignment = 1;
            else if (v == "right") s.lyrics_alignment = 2;
            else s.lyrics_alignment = 0; // "center" or anything unrecognized
            continue;
        }
        if (key == "lyrics_animation") {
            std::string v = value;
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (v == "word_by_word" || v == "word by word") s.lyrics_animation = 1;
            else if (v == "letter_by_letter" || v == "letter by letter") s.lyrics_animation = 2;
            else if (v == "only_active_line" || v == "active line only") s.lyrics_animation = 3;
            else if (v == "only_active_word" || v == "active word only") s.lyrics_animation = 4;
            else if (v == "line_by_line" || v == "line by line") s.lyrics_animation = 5;
            else s.lyrics_animation = 0; // "full" or anything unrecognized
            continue;
        }
        if (key == "Eliment_visualizer" || key == "Element_visualizer") { s.element_visualizer = parse_bool(value); continue; }

        // --- Border characters ---
        if (key == "upper_left_corner") { s.box_upper_left = unquote(value); continue; }
        if (key == "upper_right_corner") { s.box_upper_right = unquote(value); continue; }
        if (key == "bottom_left_corner") { s.box_lower_left = unquote(value); continue; }
        if (key == "lower_right_corner") { s.box_lower_right = unquote(value); continue; }
        if (key == "vertical") { s.box_vertical = unquote(value); continue; }
        if (key == "horizontal") { s.box_horizontal = unquote(value); continue; }
        if (key == "seprator" || key == "separator") { s.meta_separator = unquote(value); continue; }
        if (key == "list_separator") { s.list_separator = unquote(value); continue; }

        // --- Visualizer tuning ---
        if (key == "viz_style") { try { s.viz_style = std::stoi(value); } catch (...) {} continue; }
        if (key == "viz_bands") { try { s.viz_bands = std::clamp(std::stoi(value), 8, 64); } catch (...) {} continue; }
        if (key == "viz_density") { try { s.viz_density = std::clamp(std::stoi(value), 1, 5); } catch (...) {} continue; }

        // --- Colors (ANSI 256,brightness format) ---
        auto set_color = [&](const std::string& k, const std::string& v, std::string& field) {
            if (key == k) { field = parse_ansi256_brightness(unquote(v)); return true; }
            return false;
        };
        if (set_color("border", value, s.border_color)) continue;
        if (set_color("title", value, s.meta_val_color)) continue;
        if (set_color("meta_key", value, s.meta_key_color)) continue;
        if (set_color("meta_val", value, s.meta_val_color)) continue;
        if (set_color("progress", value, s.progress_played_color)) continue;
        if (set_color("progress_bg", value, s.progress_remaining_color)) continue;
        if (set_color("status", value, s.status_color)) continue;
        if (set_color("playlist", value, s.list_color)) continue;
        if (set_color("pl_active_fg", value, s.list_cursor_color)) continue;
        if (set_color("pl_active_bg", value, s.pl_active_bg_color)) continue;
        if (set_color("viz", value, s.visualizer_color)) continue;
        if (set_color("viz_left", value, s.viz_left_color)) continue;
        if (set_color("viz_center", value, s.viz_center_color)) continue;
        if (set_color("viz_right", value, s.viz_right_color)) continue;
        if (set_color("lyr_inactive", value, s.lyr_inactive_color)) continue;
        if (set_color("lyr_active_line", value, s.lyr_active_line_color)) continue;
        if (set_color("lyr_active_word", value, s.lyr_active_word_color)) continue;

        // --- Extended color fields (direct name=value for compatibility) ---
        if (key == "disk_color") { if (!value.empty()) s.disk_color = normalize_color_value(value); continue; }
        if (key == "disk_color_end") { if (!value.empty()) s.disk_color_end = normalize_color_value(value); continue; }
        if (key == "disk_color_gradient") { s.disk_color_gradient = parse_bool(value); continue; }
        if (key == "disk_rotation_speed") { try { s.disk_rotation_speed = std::clamp(std::stod(value), 0.01, 1.00); } catch (...) {} continue; }
        if (key == "border_color") { if (!value.empty()) s.border_color = normalize_color_value(value); continue; }
        if (key == "border_color_bottom") { if (!value.empty()) s.border_color_bottom = normalize_color_value(value); continue; }
        if (key == "active_line_color") { if (!value.empty()) s.active_line_color = normalize_color_value(value); continue; }
        if (key == "active_line_bg_color") { if (!value.empty()) s.active_line_bg_color = normalize_color_value(value); continue; }
        if (key == "active_word_color") { if (!value.empty()) s.active_word_color = normalize_color_value(value); continue; }
        if (key == "active_word_bg_color") { if (!value.empty()) s.active_word_bg_color = normalize_color_value(value); continue; }
        if (key == "inactive_line_color") { if (!value.empty()) s.inactive_line_color = normalize_color_value(value); continue; }
        if (key == "inactive_line_bg_color") { if (!value.empty()) s.inactive_line_bg_color = normalize_color_value(value); continue; }
        if (key == "progress_remaining_color") { if (!value.empty()) s.progress_remaining_color = normalize_color_value(value); continue; }
        if (key == "progress_played_color") { if (!value.empty()) s.progress_played_color = normalize_color_value(value); continue; }
        if (key == "progress_timestamp_color") { if (!value.empty()) s.progress_timestamp_color = normalize_color_value(value); continue; }
        if (key == "meta_key_color") { if (!value.empty()) s.meta_key_color = normalize_color_value(value); continue; }
        if (key == "meta_val_color") { if (!value.empty()) s.meta_val_color = normalize_color_value(value); continue; }
        if (key == "list_color") { if (!value.empty()) s.list_color = normalize_color_value(value); continue; }
        if (key == "list_inactive_bg_color") { if (!value.empty()) s.list_inactive_bg_color = normalize_color_value(value); continue; }
        if (key == "list_playing_color") { if (!value.empty()) s.list_playing_color = normalize_color_value(value); continue; }
        if (key == "list_cursor_color") { if (!value.empty()) s.list_cursor_color = normalize_color_value(value); continue; }
        if (key == "list_playing_bg_color") { if (!value.empty()) s.list_playing_bg_color = normalize_color_value(value); continue; }
        if (key == "list_cursor_bg_color") { if (!value.empty()) s.list_cursor_bg_color = normalize_color_value(value); continue; }
        if (key == "queue_color") { if (!value.empty()) s.queue_color = normalize_color_value(value); continue; }
        if (key == "queue_inactive_bg_color") { if (!value.empty()) s.queue_inactive_bg_color = normalize_color_value(value); continue; }
        if (key == "queue_playing_color") { if (!value.empty()) s.queue_playing_color = normalize_color_value(value); continue; }
        if (key == "queue_playing_bg_color") { if (!value.empty()) s.queue_playing_bg_color = normalize_color_value(value); continue; }
        if (key == "queue_cursor_color") { if (!value.empty()) s.queue_cursor_color = normalize_color_value(value); continue; }
        if (key == "queue_cursor_bg_color") { if (!value.empty()) s.queue_cursor_bg_color = normalize_color_value(value); continue; }
        if (key == "button_color") { if (!value.empty()) s.button_color = normalize_color_value(value); continue; }
        if (key == "visualizer_color") { if (!value.empty()) s.visualizer_color = normalize_color_value(value); continue; }
        if (key == "visualizer_color_end") { if (!value.empty()) s.visualizer_color_end = normalize_color_value(value); continue; }
        if (key == "visualizer_fluidity") { try { s.visualizer_fluidity = std::clamp(std::stoi(value), 1, 10); } catch (...) {} continue; }
        if (key == "visualizer_degradation_speed") { try { s.visualizer_degradation_speed = std::clamp(std::stoi(value), 1, 10); } catch (...) {} continue; }
        if (key == "visualizer_viscosity") { try { s.visualizer_viscosity = std::clamp(std::stoi(value), 0, 10); } catch (...) {} continue; }
        if (key == "theme_name") { s.theme_name = value; continue; }
        if (key == "play_mode") { try { s.play_mode = std::clamp(std::stoi(value), 0, 4); } catch (...) {} continue; }
        if (key == "waveform_smooth") { s.waveform_smooth = parse_bool(value); continue; }

        // --- Console logging -------------------------------------------
        if (key == "ConsoleVerbosity") {
            std::string v = unquote(value);
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            s.console_verbosity = (v == "verbose") ? 1 : 0;
            continue;
        }
        if (key == "ShowStatusMessages") { s.show_status_messages = parse_bool(value); continue; }

        // --- Autosave / session snapshot --------------------------------
        if (key == "AutoSave") { s.autosave_enabled = parse_bool(value); continue; }
        if (key == "AutoSaveIndicator") { s.autosave_indicator = parse_bool(value); continue; }
        if (key == "AutoSaveDelayInSec") { try { s.autosave_delay_sec = std::max(1, std::stoi(value)); } catch (...) {} continue; }
        if (key == "AutoSaveChr") {
            // Only one character allowed: keep just the first UTF-8 codepoint.
            std::string v = unquote(value);
            if (!v.empty()) s.autosave_chr = first_utf8_char(v);
            continue;
        }
        if (key == "AutoSaveIndicatorType") {
            std::string v = unquote(value);
            for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            s.autosave_indicator_type = (v == "color") ? 1 : 0; // "blink" or anything unrecognized
            continue;
        }
        if (key == "AutoSaveC1") { if (!unquote(value).empty()) s.autosave_c1 = normalize_color_value(unquote(value)); continue; }
        if (key == "AutoSaveC2") { if (!unquote(value).empty()) s.autosave_c2 = normalize_color_value(unquote(value)); continue; }

        // --- Local music library paths ---
        // Each LocalMusicPath= line appends one directory.
        // A leading ~ is expanded to $HOME so users can write:
        //   LocalMusicPath=~/Music/Rock
        if (key == "LocalMusicPath" || key == "local_music_path") {
            std::string path = trim(unquote(value));
            if (!path.empty()) {
                if (path[0] == '~') {
                    const char* home = std::getenv("HOME");
                    if (home) path = std::string(home) + path.substr(1);
                }
                s.local_music_paths.push_back(path);
            }
            continue;
        }

        // --- Hotkeys ---
        if (key.substr(0, 4) == "HKEY" || key.substr(0, 4) == "KHEY" || key.substr(0, 4) == "HKey") {
            s.hotkeys[key] = unquote(value);
            continue;
        }
    }

    return s;
}

// =====================================================================
// Legacy settings.txt loader (for migration)
// =====================================================================

static Settings load_from_legacy(const fs::path& path) {
    Settings s;
    std::ifstream in(path);
    if (!in.is_open()) return s;

    std::unordered_map<std::string, std::string> kv;
    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        kv[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }

    auto get = [&](const char* key, std::string& field) { if (kv.count(key)) field = kv[key]; };
    auto get_int = [&](const char* key, int& field) { if (kv.count(key)) { try { field = std::stoi(kv[key]); } catch (...) {} } };
    auto get_dbl = [&](const char* key, double& field) { if (kv.count(key)) { try { field = std::stod(kv[key]); } catch (...) {} } };

    get_int("visualizer_fluidity", s.visualizer_fluidity);
    get("disk_color", s.disk_color);
    get("disk_color_end", s.disk_color_end);
    get_dbl("disk_rotation_speed", s.disk_rotation_speed);
    get("border_color", s.border_color);
    get("active_line_color", s.active_line_color);
    get("active_word_color", s.active_word_color);
    get("inactive_line_color", s.inactive_line_color);
    get("progress_remaining_color", s.progress_remaining_color);
    get("progress_played_color", s.progress_played_color);
    get("list_color", s.list_color);
    get("list_playing_color", s.list_playing_color);
    get("list_cursor_color", s.list_cursor_color);
    get("queue_color", s.queue_color);
    get("queue_playing_color", s.queue_playing_color);
    get("button_color", s.button_color);
    get("visualizer_color", s.visualizer_color);
    get("visualizer_color_end", s.visualizer_color_end);
    get("theme_name", s.theme_name);
    get_int("play_mode", s.play_mode);
    if (kv.count("queue_visible")) s.element_queue = (kv["queue_visible"] == "1" || kv["queue_visible"] == "true");
    if (kv.count("waveform_smooth")) s.waveform_smooth = (kv["waveform_smooth"] == "1" || kv["waveform_smooth"] == "true");

    s.visualizer_fluidity = std::clamp(s.visualizer_fluidity, 1, 10);
    s.play_mode = std::clamp(s.play_mode, 0, 4);
    return s;
}

// =====================================================================
// Load settings from config.toml
// =====================================================================

static Settings load_from_toml(const fs::path& path) {
    Settings s;
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        s.load_warnings.push_back(format_error(ErrorCode::CFG100,
                                               "cannot open config file; defaults restored"));
        return s;
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    const std::string raw = oss.str();
    tinytoml::Document doc = tinytoml::parse(raw);

    // Detect non-empty, non-comment config files that yielded zero valid entries.
    if (doc.sections.empty()) {
        std::istringstream chk(raw);
        std::string line;
        bool has_content = false;
        while (std::getline(chk, line)) {
            std::string t = trim(line);
            if (!t.empty() && t[0] != '#') {
                has_content = true;
                break;
            }
        }
        if (has_content) {
            s.load_warnings.push_back(format_error(ErrorCode::CFG100,
                                                   "config file is invalid; defaults restored"));
        }
    }

    auto warn_cfg = [&](ErrorCode code, const std::string& detail) {
        if (s.load_warnings.size() < 32) {
            s.load_warnings.push_back(format_error(code, detail));
        }
    };

    auto is_known_key = [](const std::string& sec, const std::string& key) -> bool {
        if (sec == "hotkeys" || sec.rfind("font.", 0) == 0) return true;
        if (sec == "colors.frame") {
            return key == "border_top" || key == "border_bottom" || key == "disk_top" ||
                   key == "disk_bottom" || key == "disk_color_gradient" || key == "metadata_key" ||
                   key == "metadata_val" || key == "viz_left" || key == "viz_gradient_left" ||
                   key == "viz_center" || key == "viz_right" || key == "viz_gradient_right" ||
                   key == "progress_bar_played" || key == "progress_bar_pending" ||
                   key == "progress_timestamp" || key == "button" || key == "status";
        }
        if (sec == "colors.list") {
            return key == "inactive_fg" || key == "inactive_bg" || key == "playing_fg" ||
                   key == "playing_bg" || key == "cursor_fg" || key == "cursor_bg" ||
                   key == "pl_active_bg";
        }
        if (sec == "colors.queue") {
            return key == "inactive_fg" || key == "inactive_bg" || key == "playing_fg" ||
                   key == "playing_bg" || key == "cursor_fg" || key == "cursor_bg";
        }
        if (sec == "colors.lyrics") {
            return key == "inactive_fg" || key == "inactive_bg" || key == "active_line_fg" ||
                   key == "active_line_bg" || key == "active_word_fg" || key == "active_word_bg" ||
                   key == "lyr_inactive_fg" || key == "lyr_active_line_fg" ||
                   key == "lyr_active_word_fg";
        }
        if (sec == "element.ui") {
            return key == "disk" || key == "dummy_buttons" || key == "queue" ||
                   key == "waveform" || key == "lyrics" || key == "lyrics_placeholder_ball" ||
                   key == "visualizer";
        }
        if (sec == "ui.borders") {
            return key == "upper_left" || key == "upper_right" || key == "bottom_left" ||
                   key == "lower_right" || key == "vertical" || key == "horizontal" ||
                   key == "separator" || key == "list_separator";
        }
        if (sec == "animation") {
            return key == "visualizer_fluidity" || key == "visualizer_degradation_speed" ||
                   key == "visualizer_viscosity" || key == "waveform_style" ||
                   key == "disk_rotation_speed" || key == "playback_mode" ||
                   key == "lyrics_alignment" || key == "lyrics_animation" ||
                   key == "listing_style" || key == "sort_as" || key == "viz_style" ||
                   key == "viz_bands" || key == "viz_density" || key == "theme_name";
        }
        if (sec == "logging") {
            return key == "console_verbosity" || key == "show_status_messages";
        }
        if (sec == "autosave") {
            return key == "enabled" || key == "indicator" || key == "delay_in_sec" ||
                   key == "char" || key == "indicator_type" || key == "color_1" ||
                   key == "color_2";
        }
        if (sec == "paths") return key == "local_music";
        if (sec == "about") return key == "lines";
        return false;
    };

    for (const auto& sec : doc.sections) {
        for (const auto& e : sec.entries) {
            if (!is_known_key(sec.name, e.key)) {
                warn_cfg(ErrorCode::CFG101,
                         "unknown setting " + (sec.name.empty() ? e.key : (sec.name + "." + e.key)) + " ignored");
            }
        }
    }

    auto load_color = [&](const char* section, const char* key, std::string& field) {
        if (const auto* v = doc.find(section, key)) {
            if (auto parsed = toml_color_to_internal(*v)) field = *parsed;
        }
    };
    auto load_bool = [&](const char* section, const char* key, bool& field) {
        if (const auto* v = doc.find(section, key); v && v->type == tinytoml::Type::Bool) field = v->b;
    };
    auto load_str = [&](const char* section, const char* key, std::string& field) {
        if (const auto* v = doc.find(section, key); v && v->type == tinytoml::Type::String) field = v->str;
    };

    // [colors.frame]
    load_color("colors.frame", "border_top", s.border_color);
    load_color("colors.frame", "border_bottom", s.border_color_bottom);
    load_color("colors.frame", "disk_top", s.disk_color);
    load_color("colors.frame", "disk_bottom", s.disk_color_end);
    load_bool("colors.frame", "disk_color_gradient", s.disk_color_gradient);
    load_color("colors.frame", "metadata_key", s.meta_key_color);
    load_color("colors.frame", "metadata_val", s.meta_val_color);
    load_color("colors.frame", "viz_left", s.visualizer_color);
    load_color("colors.frame", "viz_gradient_left", s.viz_left_color);
    load_color("colors.frame", "viz_center", s.viz_center_color);
    load_color("colors.frame", "viz_right", s.visualizer_color_end);
    load_color("colors.frame", "viz_gradient_right", s.viz_right_color);
    load_color("colors.frame", "progress_bar_played", s.progress_played_color);
    load_color("colors.frame", "progress_bar_pending", s.progress_remaining_color);
    load_color("colors.frame", "progress_timestamp", s.progress_timestamp_color);
    load_color("colors.frame", "button", s.button_color);
    load_color("colors.frame", "status", s.status_color);

    // [colors.list]
    load_color("colors.list", "inactive_fg", s.list_color);
    load_color("colors.list", "inactive_bg", s.list_inactive_bg_color);
    load_color("colors.list", "playing_fg", s.list_playing_color);
    load_color("colors.list", "playing_bg", s.list_playing_bg_color);
    load_color("colors.list", "cursor_fg", s.list_cursor_color);
    load_color("colors.list", "cursor_bg", s.list_cursor_bg_color);
    load_color("colors.list", "pl_active_bg", s.pl_active_bg_color);

    // [colors.queue]
    load_color("colors.queue", "inactive_fg", s.queue_color);
    load_color("colors.queue", "inactive_bg", s.queue_inactive_bg_color);
    load_color("colors.queue", "playing_fg", s.queue_playing_color);
    load_color("colors.queue", "playing_bg", s.queue_playing_bg_color);
    load_color("colors.queue", "cursor_fg", s.queue_cursor_color);
    load_color("colors.queue", "cursor_bg", s.queue_cursor_bg_color);

    // [colors.lyrics]
    load_color("colors.lyrics", "inactive_fg", s.inactive_line_color);
    load_color("colors.lyrics", "inactive_bg", s.inactive_line_bg_color);
    load_color("colors.lyrics", "active_line_fg", s.active_line_color);
    load_color("colors.lyrics", "active_line_bg", s.active_line_bg_color);
    load_color("colors.lyrics", "active_word_fg", s.active_word_color);
    load_color("colors.lyrics", "active_word_bg", s.active_word_bg_color);
    load_color("colors.lyrics", "lyr_inactive_fg", s.lyr_inactive_color);
    load_color("colors.lyrics", "lyr_active_line_fg", s.lyr_active_line_color);
    load_color("colors.lyrics", "lyr_active_word_fg", s.lyr_active_word_color);

    // [element.ui]
    load_bool("element.ui", "disk", s.element_disk);
    load_bool("element.ui", "dummy_buttons", s.element_dummy_buttons);
    load_bool("element.ui", "queue", s.element_queue);
    load_bool("element.ui", "waveform", s.element_waveform);
    load_bool("element.ui", "lyrics", s.element_lyrics);
    load_bool("element.ui", "lyrics_placeholder_ball", s.element_lyrics_placeholder_ball);
    load_bool("element.ui", "visualizer", s.element_visualizer);

    // [ui.borders]
    load_str("ui.borders", "upper_left", s.box_upper_left);
    load_str("ui.borders", "upper_right", s.box_upper_right);
    load_str("ui.borders", "bottom_left", s.box_lower_left);
    load_str("ui.borders", "lower_right", s.box_lower_right);
    load_str("ui.borders", "vertical", s.box_vertical);
    load_str("ui.borders", "horizontal", s.box_horizontal);
    load_str("ui.borders", "separator", s.meta_separator);
    load_str("ui.borders", "list_separator", s.list_separator);

    // [animation]
    if (const auto* v = doc.find("animation", "visualizer_fluidity"); v && v->type == tinytoml::Type::Int) {
        s.visualizer_fluidity = std::clamp(static_cast<int>(v->i), 1, 10);
    }
    if (const auto* v = doc.find("animation", "visualizer_degradation_speed"); v && v->type == tinytoml::Type::Int) {
        s.visualizer_degradation_speed = std::clamp(static_cast<int>(v->i), 1, 10);
    }
    if (const auto* v = doc.find("animation", "visualizer_viscosity"); v && v->type == tinytoml::Type::Int) {
        s.visualizer_viscosity = std::clamp(static_cast<int>(v->i), 0, 10);
    }
    if (const auto* v = doc.find("animation", "waveform_style"); v && v->type == tinytoml::Type::String) {
        s.waveform_smooth = (to_lower_str(trim(v->str)) == "smooth");
    }
    if (const auto* v = doc.find("animation", "disk_rotation_speed");
        v && (v->type == tinytoml::Type::Double || v->type == tinytoml::Type::Int)) {
        s.disk_rotation_speed = std::clamp(v->as_double(s.disk_rotation_speed), 0.01, 1.00);
    }
    if (const auto* v = doc.find("animation", "playback_mode"); v && v->type == tinytoml::Type::String) {
        s.play_mode = parse_play_mode_str(v->str);
    }
    if (const auto* v = doc.find("animation", "lyrics_alignment"); v && v->type == tinytoml::Type::String) {
        s.lyrics_alignment = parse_lyrics_alignment_str(v->str);
    }
    if (const auto* v = doc.find("animation", "lyrics_animation"); v && v->type == tinytoml::Type::String) {
        s.lyrics_animation = parse_lyrics_animation_str(v->str);
    }
    if (const auto* v = doc.find("animation", "listing_style")) {
        if (v->type == tinytoml::Type::Int && (v->i == 1 || v->i == 2)) {
            s.listing_style = static_cast<int>(v->i);
        } else if (v->type == tinytoml::Type::String) {
            std::string ls = to_lower_str(trim(v->str));
            if (ls == "2" || ls == "new") s.listing_style = 2;
            else if (ls == "1" || ls == "legacy") s.listing_style = 1;
        }
    }
    if (const auto* v = doc.find("animation", "sort_as"); v && v->type == tinytoml::Type::String) {
        std::string sa = to_lower_str(trim(v->str));
        if (sa == "az" || sa == "a-z") s.sort_as = 0;
        else if (sa == "za" || sa == "z-a") s.sort_as = 1;
        else if (sa == "abc" || sa == "discovery") s.sort_as = 2;
    }
    if (const auto* v = doc.find("animation", "viz_style"); v && v->type == tinytoml::Type::Int) {
        s.viz_style = static_cast<int>(v->i);
    }
    if (const auto* v = doc.find("animation", "viz_bands"); v && v->type == tinytoml::Type::Int) {
        s.viz_bands = std::clamp(static_cast<int>(v->i), 8, 64);
    }
    if (const auto* v = doc.find("animation", "viz_density"); v && v->type == tinytoml::Type::Int) {
        s.viz_density = std::clamp(static_cast<int>(v->i), 1, 5);
    }
    load_str("animation", "theme_name", s.theme_name);

    // [logging]
    if (const auto* v = doc.find("logging", "console_verbosity"); v && v->type == tinytoml::Type::String) {
        s.console_verbosity = (to_lower_str(trim(v->str)) == "verbose") ? 1 : 0;
    }
    load_bool("logging", "show_status_messages", s.show_status_messages);

    // [autosave]
    load_bool("autosave", "enabled", s.autosave_enabled);
    load_bool("autosave", "indicator", s.autosave_indicator);
    if (const auto* v = doc.find("autosave", "delay_in_sec"); v && v->type == tinytoml::Type::Int) {
        s.autosave_delay_sec = std::max(1, static_cast<int>(v->i));
    }
    if (const auto* v = doc.find("autosave", "char"); v && v->type == tinytoml::Type::String && !v->str.empty()) {
        s.autosave_chr = first_utf8_char(v->str);
    }
    if (const auto* v = doc.find("autosave", "indicator_type"); v && v->type == tinytoml::Type::String) {
        s.autosave_indicator_type = (to_lower_str(trim(v->str)) == "color") ? 1 : 0;
    }
    load_color("autosave", "color_1", s.autosave_c1);
    load_color("autosave", "color_2", s.autosave_c2);

    // [paths]
    if (const auto* v = doc.find("paths", "local_music")) {
        if (v->type == tinytoml::Type::Array) {
            for (const auto& item : v->arr) {
                if (item.type != tinytoml::Type::String) continue;
                std::string p = expand_tilde_path(item.str);
                if (!p.empty()) s.local_music_paths.push_back(std::move(p));
            }
        } else if (v->type == tinytoml::Type::String) {
            std::string p = expand_tilde_path(v->str);
            if (!p.empty()) s.local_music_paths.push_back(std::move(p));
        }
    }

    // [hotkeys]
    if (const auto* sec = doc.find_section("hotkeys")) {
        for (const auto& e : sec->entries) {
            if (e.value.type != tinytoml::Type::String) continue;
            s.hotkeys[toml_hotkey_to_action(e.key)] = e.value.str;
        }
    }

    // [font.*] — file order preserved; first mapping per letter/codepoint wins.
    for (const auto& sec : doc.sections) {
        if (sec.name.rfind("font.", 0) != 0) continue;
        const bool is_num_or_map = (sec.name == "font.num" || sec.name == "font.map");
        for (const auto& e : sec.entries) {
            // Preserve legacy ASCII A-Z -> {upper, lower} pair mapping for font.* tables.
            if (!is_num_or_map && e.key.size() == 1 &&
                e.value.type == tinytoml::Type::Array && e.value.arr.size() >= 2) {
                unsigned char ch = static_cast<unsigned char>(e.key[0]);
                if (std::isalpha(ch)) {
                    char letter = static_cast<char>(std::toupper(ch));
                    if (s.font_map.count(letter)) continue;
                    const auto& u = e.value.arr[0];
                    const auto& l = e.value.arr[1];
                    if (u.type == tinytoml::Type::String && l.type == tinytoml::Type::String &&
                        !u.str.empty() && !l.str.empty()) {
                        s.font_map[letter] = {u.str, l.str};
                    }
                    continue;
                }
            }

            // General Unicode-to-Unicode glyph remapping ([font.num], [font.map],
            // codepoint keys like "U+266A"/"0x00E9", and non-ASCII source keys).
            uint32_t src_cp = 0;
            if (!parse_unicode_key(e.key, src_cp)) continue;
            if (s.unicode_glyph_map.count(src_cp)) continue;

            std::string raw_repl;
            if (e.value.type == tinytoml::Type::String) {
                raw_repl = e.value.str;
            } else if (e.value.type == tinytoml::Type::Array && !e.value.arr.empty() &&
                       e.value.arr[0].type == tinytoml::Type::String) {
                raw_repl = e.value.arr[0].str;
            } else {
                continue;
            }
            if (raw_repl.empty()) continue;
            s.unicode_glyph_map[src_cp] = parse_unicode_replacement(raw_repl);
        }
    }

    // [about]
    if (const auto* v = doc.find("about", "lines"); v && v->type == tinytoml::Type::Array) {
        for (const auto& item : v->arr) {
            if (item.type == tinytoml::Type::String) s.about_app_lines.push_back(item.str);
        }
        while (!s.about_app_lines.empty() && trim(s.about_app_lines.back()).empty()) {
            s.about_app_lines.pop_back();
        }
    }

    return s;
}

// =====================================================================
// Public load/save
// =====================================================================

Settings load_settings() {
    fs::path cfg = config_path();
    std::error_code ec;

    Settings s;
    if (fs::exists(cfg, ec)) {
        if (fs::is_directory(cfg, ec)) {
            s.load_warnings.push_back(format_error(ErrorCode::CFG100,
                                                   "config path is a directory; defaults restored"));
        } else {
            s = load_from_toml(cfg);
        }
    } else if (fs::exists(legacy_config_txt_path(), ec)) {
        s = load_from_config(legacy_config_txt_path());
    } else if (fs::exists(legacy_settings_path(), ec)) {
        // Migrate from legacy format
        s = load_from_legacy(legacy_settings_path());
    }
    // else: all defaults

    apply_default_hotkeys(s);
    if (s.about_app_lines.empty()) {
        s.about_app_lines = {
            "Devloper : ender                Github   : itzender5820",
            "Email    : itz.ender5820@gmail.com",
            "Version  : orignal and final v1.0        Licence  : Apache licence 2.0",
            "",
            "Mousiki",
            "A terminal music player built for people who prefer control.",
            "Zero external UI bloat: 100% native POSIX terminal runtime.",
        };
    }

    // Self-heals configs already duplicated by a past version of the
    // cache-dir injection bug (App::App() used to push_back() it
    // unconditionally every session, and save_settings() persists
    // whatever's in this vector -- so it kept compounding). Dedupes by
    // path string while keeping first-seen order.
    {
        std::vector<std::string> deduped;
        for (const auto& p : s.local_music_paths) {
            if (std::find(deduped.begin(), deduped.end(), p) == deduped.end()) deduped.push_back(p);
        }
        s.local_music_paths = std::move(deduped);
    }

    return s;
}

void save_settings(const Settings& s) {
    fs::path p = config_path();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);

    std::ostringstream out;
    auto tf = [](bool v) -> const char* { return v ? "true" : "false"; };
    auto qs = [](const std::string& v) -> std::string { return tinytoml::quote_string(v); };

    out << "# Mousiki Configuration File\n";
    out << "# Location: $HOME/.config/mousiki/config.toml\n";
    out << "# Colors use 256-color ANSI codes (1-255). Use -1 or \"\" for terminal default.\n\n";

    out << "[colors.frame]\n";
    out << "border_top = " << internal_color_to_toml(s.border_color) << "\n";
    out << "border_bottom = " << internal_color_to_toml(s.border_color_bottom) << "\n";
    out << "disk_top = " << internal_color_to_toml(s.disk_color) << "\n";
    out << "disk_bottom = " << internal_color_to_toml(s.disk_color_end) << "\n";
    out << "metadata_key = " << internal_color_to_toml(s.meta_key_color) << "\n";
    out << "metadata_val = " << internal_color_to_toml(s.meta_val_color) << "\n";
    out << "viz_left = " << internal_color_to_toml(s.visualizer_color) << "\n";
    if (!s.viz_left_color.empty()) {
        out << "viz_gradient_left = " << internal_color_to_toml(s.viz_left_color) << "\n";
    }
    if (!s.viz_center_color.empty()) {
        out << "viz_center = " << internal_color_to_toml(s.viz_center_color) << "\n";
    }
    out << "viz_right = " << internal_color_to_toml(s.visualizer_color_end) << "\n";
    if (!s.viz_right_color.empty()) {
        out << "viz_gradient_right = " << internal_color_to_toml(s.viz_right_color) << "\n";
    }
    out << "progress_bar_played = " << internal_color_to_toml(s.progress_played_color) << "\n";
    out << "progress_bar_pending = " << internal_color_to_toml(s.progress_remaining_color) << "\n";
    if (!s.progress_timestamp_color.empty()) {
        out << "progress_timestamp = " << internal_color_to_toml(s.progress_timestamp_color) << "\n";
    }
    if (!s.button_color.empty()) {
        out << "button = " << internal_color_to_toml(s.button_color) << "\n";
    }
    if (!s.status_color.empty()) {
        out << "status = " << internal_color_to_toml(s.status_color) << "\n";
    }
    if (!s.disk_color_gradient) {
        out << "disk_color_gradient = false\n";
    }

    out << "\n[colors.list]\n";
    out << "inactive_fg = " << internal_color_to_toml(s.list_color) << "\n";
    out << "inactive_bg = " << internal_color_to_toml(s.list_inactive_bg_color) << "\n";
    out << "playing_fg = " << internal_color_to_toml(s.list_playing_color) << "\n";
    out << "playing_bg = " << internal_color_to_toml(s.list_playing_bg_color) << "\n";
    out << "cursor_fg = " << internal_color_to_toml(s.list_cursor_color) << "\n";
    out << "cursor_bg = " << internal_color_to_toml(s.list_cursor_bg_color) << "\n";
    out << "pl_active_bg = " << internal_color_to_toml(s.pl_active_bg_color) << "\n";

    out << "\n[colors.queue]\n";
    out << "inactive_fg = " << internal_color_to_toml(s.queue_color) << "\n";
    out << "inactive_bg = " << internal_color_to_toml(s.queue_inactive_bg_color) << "\n";
    out << "playing_fg = " << internal_color_to_toml(s.queue_playing_color) << "\n";
    out << "playing_bg = " << internal_color_to_toml(s.queue_playing_bg_color) << "\n";
    out << "cursor_fg = " << internal_color_to_toml(s.queue_cursor_color) << "\n";
    out << "cursor_bg = " << internal_color_to_toml(s.queue_cursor_bg_color) << "\n";

    out << "\n[colors.lyrics]\n";
    out << "inactive_fg = " << internal_color_to_toml(s.inactive_line_color) << "\n";
    out << "inactive_bg = " << internal_color_to_toml(s.inactive_line_bg_color) << "\n";
    out << "active_line_fg = " << internal_color_to_toml(s.active_line_color) << "\n";
    out << "active_line_bg = " << internal_color_to_toml(s.active_line_bg_color) << "\n";
    out << "active_word_fg = " << internal_color_to_toml(s.active_word_color) << "\n";
    out << "active_word_bg = " << internal_color_to_toml(s.active_word_bg_color) << "\n";
    out << "lyr_inactive_fg = " << internal_color_to_toml(s.lyr_inactive_color) << "\n";
    out << "lyr_active_line_fg = " << internal_color_to_toml(s.lyr_active_line_color) << "\n";
    out << "lyr_active_word_fg = " << internal_color_to_toml(s.lyr_active_word_color) << "\n";

    out << "\n[element.ui]\n";
    out << "disk = " << tf(s.element_disk) << "\n";
    out << "dummy_buttons = " << tf(s.element_dummy_buttons) << "\n";
    out << "queue = " << tf(s.element_queue) << "\n";
    out << "waveform = " << tf(s.element_waveform) << "\n";
    out << "lyrics = " << tf(s.element_lyrics) << "\n";
    out << "lyrics_placeholder_ball = " << tf(s.element_lyrics_placeholder_ball) << "\n";
    out << "visualizer = " << tf(s.element_visualizer) << "\n";

    out << "\n[ui.borders]\n";
    out << "upper_left = " << qs(s.box_upper_left) << "\n";
    out << "upper_right = " << qs(s.box_upper_right) << "\n";
    out << "bottom_left = " << qs(s.box_lower_left) << "\n";
    out << "lower_right = " << qs(s.box_lower_right) << "\n";
    out << "vertical = " << qs(s.box_vertical) << "\n";
    out << "horizontal = " << qs(s.box_horizontal) << "\n";
    out << "separator = " << qs(s.meta_separator) << "\n";
    out << "list_separator = " << qs(s.list_separator) << "\n";

    out << "\n[animation]\n";
    out << "visualizer_fluidity = " << s.visualizer_fluidity << "\n";
    out << "visualizer_degradation_speed = " << s.visualizer_degradation_speed << "\n";
    out << "visualizer_viscosity = " << s.visualizer_viscosity << "\n";
    out << "waveform_style = " << qs(s.waveform_smooth ? "smooth" : "raw") << "\n";
    out << "disk_rotation_speed = " << s.disk_rotation_speed << "\n";
    out << "playback_mode = " << qs(play_mode_name(s.play_mode)) << "\n";
    out << "lyrics_alignment = " << qs(s.lyrics_alignment == 1 ? "left" : s.lyrics_alignment == 2 ? "right" : "center") << "\n";
    out << "lyrics_animation = " << qs(lyrics_animation_name(s.lyrics_animation)) << "\n";
    out << "listing_style = " << s.listing_style << "\n";
    out << "sort_as = " << qs(s.sort_as == 0 ? "az" : s.sort_as == 1 ? "za" : "abc") << "\n";
    out << "viz_style = " << s.viz_style << "\n";
    out << "viz_bands = " << s.viz_bands << "\n";
    out << "viz_density = " << s.viz_density << "\n";
    out << "theme_name = " << qs(s.theme_name) << "\n";

    out << "\n[logging]\n";
    out << "console_verbosity = " << qs(s.console_verbosity == 1 ? "verbose" : "basic") << "\n";
    out << "show_status_messages = " << tf(s.show_status_messages) << "\n";

    out << "\n[autosave]\n";
    out << "enabled = " << tf(s.autosave_enabled) << "\n";
    out << "indicator = " << tf(s.autosave_indicator) << "\n";
    out << "delay_in_sec = " << s.autosave_delay_sec << "\n";
    out << "char = " << qs(s.autosave_chr) << "\n";
    out << "indicator_type = " << qs(s.autosave_indicator_type == 1 ? "color" : "blink") << "\n";
    out << "color_1 = " << internal_color_to_toml(s.autosave_c1) << "\n";
    out << "color_2 = " << internal_color_to_toml(s.autosave_c2) << "\n";

    out << "\n[paths]\n";
    if (s.local_music_paths.empty()) {
        out << "local_music = []\n";
    } else {
        out << "local_music = [\n";
        for (const auto& path : s.local_music_paths) {
            out << "    " << qs(path) << ",\n";
        }
        out << "]\n";
    }

    out << "\n[hotkeys]\n";
    for (const auto& m : kHotkeyTomlMap) {
        auto it = s.hotkeys.find(m.action_name);
        if (it != s.hotkeys.end()) {
            out << m.toml_key << " = " << qs(it->second) << "\n";
        }
    }
    for (const auto& [k, v] : s.hotkeys) {
        bool known = false;
        for (const auto& m : kHotkeyTomlMap) {
            if (k == m.action_name) {
                known = true;
                break;
            }
        }
        if (!known) {
            out << tinytoml::format_key(action_to_toml_hotkey(k)) << " = " << qs(v) << "\n";
        }
    }

    out << "\n[font.en]\n";
    for (char c = 'A'; c <= 'Z'; ++c) {
        auto it = s.font_map.find(c);
        std::string upper(1, c);
        std::string lower(1, static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        if (it != s.font_map.end()) {
            upper = it->second.first;
            lower = it->second.second;
        }
        out << c << " = [" << qs(upper) << ", " << qs(lower) << "]\n";
    }

    if (!s.unicode_glyph_map.empty()) {
        std::vector<std::pair<uint32_t, std::string>> num_entries;
        std::vector<std::pair<uint32_t, std::string>> map_entries;
        for (const auto& [cp, repl] : s.unicode_glyph_map) {
            if (cp >= '0' && cp <= '9') num_entries.emplace_back(cp, repl);
            else map_entries.emplace_back(cp, repl);
        }
        auto by_cp = [](const auto& a, const auto& b) { return a.first < b.first; };
        if (!num_entries.empty()) {
            std::sort(num_entries.begin(), num_entries.end(), by_cp);
            out << "\n[font.num]\n";
            for (const auto& [cp, repl] : num_entries) {
                out << static_cast<char>(cp) << " = [" << qs(repl) << "]\n";
            }
        }
        if (!map_entries.empty()) {
            std::sort(map_entries.begin(), map_entries.end(), by_cp);
            out << "\n[font.map]\n";
            for (const auto& [cp, repl] : map_entries) {
                out << format_unicode_map_key(cp) << " = " << qs(repl) << "\n";
            }
        }
    }

    if (!s.about_app_lines.empty()) {
        out << "\n[about]\n";
        out << "lines = [\n";
        for (const auto& l : s.about_app_lines) {
            out << "    " << qs(l) << ",\n";
        }
        out << "]\n";
    }

    const std::string payload = out.str();
    fs::path tmp = p;
    tmp += ".tmp";
    std::ofstream f(tmp, std::ios::trunc | std::ios::binary);
    if (!f.is_open()) return;
    f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    f.close();
    if (!f) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        return;
    }

    ec.clear();
    fs::rename(tmp, p, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        std::ofstream direct(p, std::ios::trunc | std::ios::binary);
        if (direct.is_open()) {
            direct.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        }
    }
}

} // namespace muisc
