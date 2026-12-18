#include "terminal_ui.h"
#include "indic_handler.h"
#include "utf8_util.h"
#include "platform.h"
#include "console_log.h"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <iostream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif
#include <cwchar>

namespace muisc {

#ifdef _WIN32

// =====================================================================
// Windows console implementation
// ---------------------------------------------------------------------
// The POSIX implementation below runs the terminal in raw mode and reads
// bytes. The Windows console has no raw mode -- instead we switch the
// input handle out of "cooked" mode (no line buffering, no echo) and
// pull KEY_EVENT records with PeekConsoleInput/ReadConsoleInput, the
// closest equivalent: key-downs arrive one at a time, no Enter needed,
// nothing echoed.
//
// The key-value contract is identical to the POSIX poll_key() (see
// terminal_ui.h): arrows -> 'A'/'B'/'C'/'D', Escape -> 27, Backspace ->
// 127, Enter -> '\n', Tab -> 9, printable keys -> their UTF-8 bytes one
// poll_key() at a time, 0 when nothing is waiting.
namespace {

HANDLE g_hin = nullptr;                    // console input handle
HANDLE g_hout = nullptr;                   // console output handle
DWORD  g_in_mode_orig = 0;                 // saved for restore()
DWORD  g_out_mode_orig = 0;                // saved for restore()
UINT   g_in_cp_orig = 0;                   // saved for restore()
UINT   g_out_cp_orig = 0;                  // saved for restore()
bool   g_console_ok = false;               // false when there's no real console
bool   g_out_is_console = false;           // false when stdout is redirected/piped
std::deque<unsigned char> g_utf8_queue;    // UTF-8 bytes pending from key events
wchar_t g_pending_high = 0;                // high surrogate awaiting its low half

void push_utf8(unsigned int cp) {
    char b[4];
    int n = 0;
    if (cp < 0x80u) {
        b[n++] = static_cast<char>(cp);
    } else if (cp < 0x800u) {
        b[n++] = static_cast<char>(0xC0u | (cp >> 6));
        b[n++] = static_cast<char>(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        b[n++] = static_cast<char>(0xE0u | (cp >> 12));
        b[n++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        b[n++] = static_cast<char>(0x80u | (cp & 0x3Fu));
    } else {
        b[n++] = static_cast<char>(0xF0u | (cp >> 18));
        b[n++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
        b[n++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        b[n++] = static_cast<char>(0x80u | (cp & 0x3Fu));
    }
    for (int i = 0; i < n; ++i) g_utf8_queue.push_back(static_cast<unsigned char>(b[i]));
}

void flush_pending_surrogate() {
    if (g_pending_high == 0) return;
    g_pending_high = 0;
    push_utf8(0xFFFDu); // Unicode replacement character
}

void push_utf16_unit(wchar_t wc) {
    if (g_pending_high != 0) {
        if (wc >= 0xDC00 && wc <= 0xDFFF) {
            // Completes a surrogate pair: one code point above U+FFFF
            // (emoji, rare scripts -- the search box takes any text).
            unsigned int cp = 0x10000u +
                             ((static_cast<unsigned int>(g_pending_high) - 0xD800u) << 10) +
                             (static_cast<unsigned int>(wc) - 0xDC00u);
            g_pending_high = 0;
            push_utf8(cp);
            return;
        }
        flush_pending_surrogate(); // high surrogate with no low partner
    }
    if (wc >= 0xD800 && wc <= 0xDBFF) {
        g_pending_high = wc; // wait for the low half (arrives as the next key event)
        return;
    }
    push_utf8(static_cast<unsigned int>(wc));
}

DWORD windows_input_mode() {
    DWORD m = g_in_mode_orig;
    m |= ENABLE_EXTENDED_FLAGS;       // required to control QuickEdit explicitly
    m &= ~ENABLE_QUICK_EDIT_MODE;     // mouse-drag selection would otherwise
                                      // freeze the input buffer while selected
    m &= ~ENABLE_MOUSE_INPUT;         // mouse events would pollute the queue
    m &= ~ENABLE_LINE_INPUT;          // no line buffering
    m &= ~ENABLE_ECHO_INPUT;          // we draw everything ourselves
    // ENABLE_PROCESSED_INPUT stays ON: Ctrl+C then raises a real
    // CTRL_C_EVENT (default handler terminates), matching how SIGINT
    // kills the POSIX raw-mode build.
    return m;
}

} // namespace

#ifndef ENABLE_PROCESSED_OUTPUT
#define ENABLE_PROCESSED_OUTPUT 0x0001
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

TerminalIO::TerminalIO() {
    g_hin  = GetStdHandle(STD_INPUT_HANDLE);
    g_hout = GetStdHandle(STD_OUTPUT_HANDLE);
    g_console_ok = (g_hin != nullptr && g_hin != INVALID_HANDLE_VALUE) &&
                   GetConsoleMode(g_hin, &g_in_mode_orig) != 0;
    if (g_console_ok) {
        g_in_cp_orig = GetConsoleCP();
        SetConsoleCP(CP_UTF8);
        SetConsoleMode(g_hin, windows_input_mode());
    }

    // The UI is painted with ANSI/VT escapes (colors, alt-screen, cursor
    // hiding) and UTF-8 box-drawing/braille art: ask conhost for UTF-8
    // output and VT interpretation, and write frames via WriteConsoleW.
    g_out_is_console = (g_hout != nullptr && g_hout != INVALID_HANDLE_VALUE) &&
                       GetConsoleMode(g_hout, &g_out_mode_orig) != 0;
    if (g_out_is_console) {
        g_out_cp_orig = GetConsoleOutputCP();
        SetConsoleOutputCP(CP_UTF8);
        if (SetConsoleMode(g_hout, g_out_mode_orig | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING) == 0) {
            ConsoleLog::instance().log_verbose("terminal: SetConsoleMode(ENABLE_VIRTUAL_TERMINAL_PROCESSING) failed");
        }
    }

    write_utf8("\x1b[?1049h\x1b[?25l"); // enter alt-screen, hide cursor
    raw_mode_active_ = true; // "we changed console state; restore() must undo it"
}

TerminalIO::~TerminalIO() { restore(); }

void TerminalIO::restore() {
    if (!raw_mode_active_) return;
    write_utf8("\x1b[?25h\x1b[?1049l"); // show cursor, leave alt-screen
    if (g_out_is_console) {
        SetConsoleMode(g_hout, g_out_mode_orig);
        if (g_out_cp_orig != 0) SetConsoleOutputCP(g_out_cp_orig);
    }
    if (g_console_ok) {
        SetConsoleMode(g_hin, g_in_mode_orig);
        if (g_in_cp_orig != 0) SetConsoleCP(g_in_cp_orig);
    }
    raw_mode_active_ = false;
}

void TerminalIO::reassert_raw_mode() {
    // Console mode can't be clobbered by child processes the way termios
    // can, but re-applying costs one API call and mirrors the POSIX
    // build's defense-in-depth (re-assert raw mode on every poll).
    if (!raw_mode_active_ || !g_console_ok) return;
    SetConsoleMode(g_hin, windows_input_mode());
}

int TerminalIO::poll_key() {
    reassert_raw_mode();
    if (!g_console_ok) return 0;

    // Bytes of a multi-byte character that came in earlier come out
    // first, in order.
    if (!g_utf8_queue.empty()) {
        unsigned char c = g_utf8_queue.front();
        g_utf8_queue.pop_front();
        return c;
    }

    INPUT_RECORD ir;
    DWORD got = 0;
    while (PeekConsoleInputW(g_hin, &ir, 1, &got) != 0 && got == 1) {
        if (ir.EventType != KEY_EVENT) {
            // Mouse input is disabled above; drain anything else (window
            // buffer-size events etc.) so it can never stall the loop.
            if (ReadConsoleInputW(g_hin, &ir, 1, &got) == 0) break;
            continue;
        }
        if (ReadConsoleInputW(g_hin, &ir, 1, &got) == 0) break;
        const KEY_EVENT_RECORD& ke = ir.Event.KeyEvent;
        if (!ke.bKeyDown) continue; // key-up events carry no character

        switch (ke.wVirtualKeyCode) {
            case VK_UP:    return 'A';
            case VK_DOWN:  return 'B';
            case VK_RIGHT: return 'C';
            case VK_LEFT:  return 'D';
            case VK_ESCAPE: return 27;
            case VK_RETURN:
                g_utf8_queue.push_back(static_cast<unsigned char>('\n'));
                break;
            case VK_BACK:
                g_utf8_queue.push_back(127); // matches POSIX DEL (the app also accepts 8)
                break;
            case VK_TAB:
                g_utf8_queue.push_back(9);
                break;
            default: {
                // Printable keys. Ctrl+letter combos land here too
                // (uChar.UnicodeChar in 0x01..0x1A); they come back as
                // ordinary control bytes, which the app ignores -- same
                // as the POSIX build.
                wchar_t wc = ke.uChar.UnicodeChar;
                if (wc != 0) push_utf16_unit(wc);
                break;
            }
        }
    }

    if (!g_utf8_queue.empty()) {
        unsigned char c = g_utf8_queue.front();
        g_utf8_queue.pop_front();
        return c;
    }
    if (g_pending_high != 0) {
        // Lone high surrogate with no low half waiting: emit U+FFFD
        // rather than hold the character forever.
        flush_pending_surrogate();
        if (!g_utf8_queue.empty()) {
            unsigned char c = g_utf8_queue.front();
            g_utf8_queue.pop_front();
            return c;
        }
    }
    return 0;
}

int TerminalIO::rows() const {
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (g_hout != nullptr && g_hout != INVALID_HANDLE_VALUE &&
        GetConsoleScreenBufferInfo(g_hout, &csbi) != 0) {
        int r = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
        if (r > 0) return r;
    }
    // Same safe-direction fallback reasoning as the POSIX rows() below:
    // under-estimating only wastes vertical space; over-estimating
    // breaks the overflow safety net.
    ConsoleLog::instance().log_verbose("terminal: GetConsoleScreenBufferInfo failed -- falling back to 20");
    return 20;
}

int TerminalIO::cols() const {
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (g_hout != nullptr && g_hout != INVALID_HANDLE_VALUE &&
        GetConsoleScreenBufferInfo(g_hout, &csbi) != 0) {
        int c = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        if (c > 0) return c;
    }
    ConsoleLog::instance().log_verbose("terminal: GetConsoleScreenBufferInfo failed -- falling back to 40");
    return 40;
}

#else  // !_WIN32

static struct termios g_orig_termios;

TerminalIO::TerminalIO() {
    struct termios raw;
    tcgetattr(STDIN_FILENO, &g_orig_termios);
    raw = g_orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    raw_mode_active_ = true;
    // Alternate screen buffer: the terminal keeps a second, separate
    // grid (same dimensions as the visible one) while this is active.
    // "\x1b[H" homing the cursor and any accidental scroll it causes
    // both happen *within* that private grid, never touching the user's
    // actual shell scrollback -- and switching back with "\x1b[?1049l"
    // on exit restores exactly whatever was on screen before mousiki
    // started, cleanly, rather than leaving a trail of overwritten
    // frames behind in their scrollback history.
    //
    // To be clear about what this does and doesn't fix: it does NOT by
    // itself prevent the frame-height-exceeds-terminal-rows scrolling
    // bug (the alt-screen grid is still exactly term.rows() tall, and
    // still scrolls internally if you print past its bottom with no
    // clear) -- that's what term_rows_ and clamp_output_rows() in
    // app.cpp actually fix. This is a separate, complementary
    // improvement: even if some future change reintroduces a height
    // miscalculation, the damage is contained to mousiki's own private
    // buffer instead of polluting the terminal the person is actually
    // going to keep using afterwards.
    std::cout << "\x1b[?1049h" << "\x1b[?25l" << std::flush; // enter alt-screen, hide cursor
}

TerminalIO::~TerminalIO() { restore(); }

void TerminalIO::restore() {
    if (raw_mode_active_) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_orig_termios);
        std::cout << "\x1b[?25h" << "\x1b[?1049l" << std::flush; // show cursor, leave alt-screen
        raw_mode_active_ = false;
    }
}

// Subprocesses we spawn are supposed to never touch our stdin at all
// (see process_util.cpp's run_capture() and waveform.cpp's ffmpeg
// fallback — both redirect the child's stdin to /dev/null specifically
// because of this). But that fix lives in the spawn call sites, and
// this is the one place that actually NEEDS raw+non-blocking mode to
// keep working no matter what: re-applying our own termios settings on
// every poll is cheap (one syscall, ~25x/sec) and means that even if
// something unexpected resets the terminal to canonical/line-buffered
// mode, we're never more than one frame away from correcting it,
// instead of the read() call silently becoming blocking and stalling
// the entire render loop until a keypress+Enter happens to satisfy it.
void TerminalIO::reassert_raw_mode() {
    if (!raw_mode_active_) return;
    struct termios raw = g_orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

int TerminalIO::poll_key() {
    reassert_raw_mode();
    unsigned char c = 0;
    if (read(STDIN_FILENO, &c, 1) != 1) return 0;

    if (c == '\x1b') {
        unsigned char seq[2] = {0, 0};
        if (read(STDIN_FILENO, &seq[0], 1) != 1) return 27;
        if (read(STDIN_FILENO, &seq[1], 1) != 1) return 27;
        if (seq[0] == '[') {
            switch (seq[1]) {
                case 'A': return 'A';
                case 'B': return 'B';
                case 'C': return 'C';
                case 'D': return 'D';
            }
        }
        return 27;
    }
    return c;
}

int TerminalIO::rows() const {
    struct winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) return ws.ws_row;
    // ioctl failed or reported 0 rows -- genuinely don't know the real
    // size. This happens transiently on some Wayland tiling compositors
    // (Hyprland + kitty/foot/alacritty): the terminal can report its
    // pre-tiling default size for a frame or two before the compositor
    // finishes telling the PTY its actual tiled dimensions.
    //
    // A generous fallback here is the wrong failure mode: every height
    // calculation downstream (list_visible_rows_, clamp_output_rows()'s
    // own truncation ceiling) trusts this number completely, so
    // over-estimating doesn't just under-fill the list panel, it makes
    // the overflow safety net itself trust a ceiling taller than the
    // real viewport -- reintroducing the exact class of scroll/overflow
    // bug clamp_output_rows() exists to prevent. Under-estimating only
    // ever wastes a little vertical space, which is the strictly safer
    // direction to guess wrong in.
    ConsoleLog::instance().log_verbose("terminal: ioctl(TIOCGWINSZ) failed or reported 0 rows -- falling back to 20");
    return 20;
}

int TerminalIO::cols() const {
    struct winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) return ws.ws_col;
    // Same reasoning as rows()'s fallback above -- err toward the
    // app's own established minimum safe width (see render_frame()'s
    // std::clamp(term_cols, 40, 200)) rather than a generous guess that
    // could be wider than the real terminal and wrap lines mid-word.
    ConsoleLog::instance().log_verbose("terminal: ioctl(TIOCGWINSZ) failed or reported 0 cols -- falling back to 40");
    return 40;
}

#endif  // _WIN32

void TerminalIO::write_utf8(const std::string& s) {
    if (s.empty()) return;
#ifdef _WIN32
    if (g_out_is_console) {
        // Translate lone '\n' -> "\r\n" so line feeds return to column 0
        // regardless of DISABLE_NEWLINE_AUTO_RETURN, matching _O_TEXT
        // without splitting multi-byte UTF-8 across UCRT's 512B buffer.
        std::string normalized;
        normalized.reserve(s.size() + 64);
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) {
                normalized += "\r\n";
            } else {
                normalized += s[i];
            }
        }
        int wlen = MultiByteToWideChar(CP_UTF8, 0, normalized.data(),
                                       static_cast<int>(normalized.size()),
                                       nullptr, 0);
        if (wlen > 0) {
            std::wstring wide(static_cast<size_t>(wlen), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, normalized.data(),
                                static_cast<int>(normalized.size()),
                                wide.data(), wlen);
            // Chunk writes well under Windows' ~64KB WriteConsoleW limit
            // without splitting a UTF-16 surrogate pair.
            size_t pos = 0;
            while (pos < wide.size()) {
                size_t chunk = std::min<size_t>(16384, wide.size() - pos);
                if (pos + chunk < wide.size()) {
                    wchar_t last = wide[pos + chunk - 1];
                    if (last >= 0xD800 && last <= 0xDBFF && chunk > 1) {
                        --chunk;
                    }
                }
                DWORD written = 0;
                if (!WriteConsoleW(g_hout, wide.data() + pos,
                                   static_cast<DWORD>(chunk), &written, nullptr) ||
                    written == 0) {
                    break;
                }
                pos += written;
            }
            return;
        }
    }
#endif
    std::cout.write(s.data(), static_cast<std::streamsize>(s.size()));
    std::cout.flush();
}

static int codepoint_width(uint32_t cp) {
    if (cp == 0) return 0;
    if (is_indic_codepoint(cp)) return indic_codepoint_width(cp);
#ifdef _WIN32
    // Windows UCRT has no wcwidth; use mousiki_wcwidth() from platform.h.
    int w = mousiki_wcwidth(cp);
#else
    int w = wcwidth(static_cast<wchar_t>(cp));
#endif
    return w < 0 ? 0 : w;
}
// w
// int display_width(const std::string& s) {
//     std::string clean = sanitize_lyric_text(s);
// 
//     int cols = 0;
//     size_t i = 0;
//     uint32_t prev_cp = 0;
// 
//     while (i < clean.size()) {
//         uint32_t cp = utf8_decode(clean, i);
//         int w = codepoint_width(cp);

int display_width(const std::string& s) {
    int cols = 0;
    size_t i = 0;
    uint32_t prev_cp = 0;
    while (i < s.size()) {
        uint32_t cp = utf8_decode(s, i);
        int w = codepoint_width(cp);
        // Virama conjunct subtraction: if previous char was a Virama and current is a consonant (width 1),
        // they form a conjunct ligature that fits in the same cell. Subtract 1 to compensate.
        if (is_indic_codepoint(cp)) {
            if (prev_cp == 0x094D || prev_cp == 0x09CD || prev_cp == 0x0A4D || 
                prev_cp == 0x0ACD || prev_cp == 0x0B4D || prev_cp == 0x0BCD || 
                prev_cp == 0x0C4D || prev_cp == 0x0CCD || prev_cp == 0x0D4D) {
                if (w == 1) {
                    cols -= 1; // Merge with previous cell
                }
            }
        }
        
        cols += w;
        prev_cp = cp;
    }
    return cols;
}

std::string utf8_take(const std::string& s, int width) {
    std::string out;
    size_t i = 0;
    int used = 0;
    uint32_t prev_cp = 0;
    while (i < s.size()) {
        size_t start = i;
        uint32_t cp = utf8_decode(s, i);
        int w = codepoint_width(cp);
        
        if (is_indic_codepoint(cp)) {
            if (prev_cp == 0x094D || prev_cp == 0x09CD || prev_cp == 0x0A4D || 
                prev_cp == 0x0ACD || prev_cp == 0x0B4D || prev_cp == 0x0BCD || 
                prev_cp == 0x0C4D || prev_cp == 0x0CCD || prev_cp == 0x0D4D) {
                if (w == 1) {
                    used -= 1; // Merge with previous cell
                }
            }
        }
        
        if (used + w > width) {
            if (w == 0) {
                out += s.substr(start, i - start);
                used += w;
                prev_cp = cp;
                continue;
            }
            break;
        }
        out += s.substr(start, i - start);
        used += w;
        prev_cp = cp;
    }
    return out;
}

std::string pad_right(const std::string& s, int width) {
    if (width <= 0) return "";
    int w = display_width(s);
    if (w >= width) return utf8_take(s, width);
    return s + std::string(width - w, ' ');
}

std::string pad_left(const std::string& s, int width) {
    if (width <= 0) return "";
    int w = display_width(s);
    if (w >= width) return utf8_take(s, width);
    return std::string(width - w, ' ') + s;
}

std::string truncate_str(const std::string& s, int width) {
    if (width <= 0) return "";
    int w = display_width(s);
    if (w <= width) return s;
    if (width <= 3) return utf8_take(s, width);
    return utf8_take(s, width - 3) + "...";
}

} // namespace muisc
