// Modified by Salman Basheer M S, 2026: native Windows support.
#include "terminal_ui.h"
#include "common/logging/console_log.h"
#include "common/ligature_handling/indic_handler.h"
#include "common/text_sanitizer/utf8_util.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cwchar>
#include <iostream>
#ifdef _WIN32
#include "common/win/terminal_win.h"
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace muisc {

#ifndef _WIN32
static struct termios g_orig_termios;
static volatile sig_atomic_t g_raw_active = 0;
static volatile sig_atomic_t g_has_orig_termios = 0;
static struct sigaction g_prev_sigint{};
static struct sigaction g_prev_sigterm{};
static struct sigaction g_prev_sighup{};
static bool g_sig_installed = false;

static void restore_on_signal(int sig) {
    if (g_raw_active && g_has_orig_termios) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_orig_termios);
        static constexpr char kExitSeq[] = "\x1b[0m\x1b[?25h\x1b[?1049l";
        ssize_t ignored = write(STDOUT_FILENO, kExitSeq, sizeof(kExitSeq) - 1);
        (void)ignored;
        g_raw_active = 0;
    }
    struct sigaction sa{};
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, nullptr);
    raise(sig);
}

TerminalIO::TerminalIO() {
    if (tcgetattr(STDIN_FILENO, &g_orig_termios) != 0) {
        raw_mode_active_ = false;
        return;
    }
    g_has_orig_termios = 1;
    struct termios raw = g_orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    raw_mode_active_ = true;
    g_raw_active = 1;

    struct sigaction sa{};
    sa.sa_handler = restore_on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, &g_prev_sigint);
    sigaction(SIGTERM, &sa, &g_prev_sigterm);
    sigaction(SIGHUP, &sa, &g_prev_sighup);
    g_sig_installed = true;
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

#else
TerminalIO::TerminalIO() {
    raw_mode_active_ = winterm::enter_raw();
    if (raw_mode_active_) std::cout << "\x1b[?1049h" << "\x1b[?25l" << std::flush;
}
#endif

TerminalIO::~TerminalIO() { restore(); }

#ifdef _WIN32
void TerminalIO::restore() {
    if (!raw_mode_active_) return;
    std::cout << "\x1b[?25h" << "\x1b[?1049l" << std::flush;
    winterm::leave_raw();
    raw_mode_active_ = false;
}

void TerminalIO::reassert_raw_mode() {
    if (raw_mode_active_) winterm::apply_raw();
}

static bool read_byte_timeout(unsigned char& out, int timeout_ms) {
    return winterm::read_byte(out, timeout_ms);
}
#else
void TerminalIO::restore() {
    if (raw_mode_active_) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_orig_termios);
        std::cout << "\x1b[?25h" << "\x1b[?1049l" << std::flush; // show cursor, leave alt-screen
        g_raw_active = 0;
        if (g_sig_installed) {
            sigaction(SIGINT, &g_prev_sigint, nullptr);
            sigaction(SIGTERM, &g_prev_sigterm, nullptr);
            sigaction(SIGHUP, &g_prev_sighup, nullptr);
            g_sig_installed = false;
        }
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

static bool read_byte_timeout(unsigned char& out, int timeout_ms) {
    using clock = std::chrono::steady_clock;
    const auto deadline = clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
        auto now = clock::now();
        if (now >= deadline) return false;
        int remaining = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        if (remaining <= 0) remaining = 1;
        struct pollfd pfd{};
        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;
        int rc = poll(&pfd, 1, remaining);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (rc == 0) return false;
        break;
    }
    ssize_t n;
    do {
        n = read(STDIN_FILENO, &out, 1);
    } while (n < 0 && errno == EINTR);
    return n == 1;
}

#endif // _WIN32

static int parse_escape_sequence(int& pending_key) {
    constexpr int kEscTimeoutMs = 15;
    unsigned char next = 0;
    if (!read_byte_timeout(next, kEscTimeoutMs)) return KEY_ESC;

    if (next == '[') {
        std::string params;
        unsigned char final_byte = 0;
        for (int n = 0; n < 32; ++n) {
            unsigned char b = 0;
            if (!read_byte_timeout(b, kEscTimeoutMs)) return KEY_NONE;
            if (b >= 0x40 && b <= 0x7E) {
                final_byte = b;
                break;
            }
            params.push_back(static_cast<char>(b));
        }
        if (final_byte == 0) return KEY_NONE;

        if (params.empty()) {
            switch (final_byte) {
                case 'A': return KEY_UP;
                case 'B': return KEY_DOWN;
                case 'C': return KEY_RIGHT;
                case 'D': return KEY_LEFT;
                case 'H': return KEY_HOME;
                case 'F': return KEY_END;
                case 'Z': return KEY_SHIFT_TAB;
                default: return KEY_NONE;
            }
        }
        if (final_byte == '~') {
            if (params == "1" || params == "7") return KEY_HOME;
            if (params == "4" || params == "8") return KEY_END;
            if (params == "2") return KEY_INSERT;
            if (params == "3") return KEY_DELETE;
            if (params == "5") return KEY_PAGE_UP;
            if (params == "6") return KEY_PAGE_DOWN;
        }
        // Modified/function/mouse CSI sequence fully consumed; ignore cleanly.
        return KEY_NONE;
    }

    if (next == 'O') {
        unsigned char b = 0;
        if (!read_byte_timeout(b, kEscTimeoutMs)) return KEY_NONE;
        switch (b) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case 'H': return KEY_HOME;
            case 'F': return KEY_END;
            default: return KEY_NONE;
        }
    }

    // Bare ESC followed rapidly by a regular key (e.g. Esc then 'q'): return
    // KEY_ESC now and preserve the trailing byte for the next poll_key() call
    // so rapid quit/navigation keystrokes are never silently swallowed.
    pending_key = static_cast<int>(next);
    return KEY_ESC;
}

int TerminalIO::poll_key() {
    reassert_raw_mode();
    if (pending_key_ != KEY_NONE) {
        int k = pending_key_;
        pending_key_ = KEY_NONE;
        return k;
    }
    unsigned char c = 0;
#ifdef _WIN32
    if (!winterm::read_byte(c, 0)) return KEY_NONE;
#else
    ssize_t n;
    do {
        n = read(STDIN_FILENO, &c, 1);
    } while (n < 0 && errno == EINTR);
    if (n != 1) return KEY_NONE;
#endif
    if (c == '\x1b') return parse_escape_sequence(pending_key_);
    return c;
}

#ifdef _WIN32
int TerminalIO::rows() const {
    int r = 0, c = 0;
    return winterm::size(r, c) ? r : 20;
}

int TerminalIO::cols() const {
    int r = 0, c = 0;
    return winterm::size(r, c) ? c : 40;
}
#else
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

#endif // _WIN32

static int codepoint_width(uint32_t cp) {
    if (cp == 0) return 0;
    if (is_indic_codepoint(cp)) return indic_codepoint_width(cp);
#ifdef _WIN32
    int w = winterm::char_width(cp);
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

static size_t skip_ansi_csi_or_osc(const std::string& s, size_t i) {
    const size_t n = s.size();
    if (i >= n || s[i] != '\x1b') return i;
    ++i;
    if (i >= n) return n;
    unsigned char next = static_cast<unsigned char>(s[i]);
    if (next == '[') {
        ++i;
        while (i < n) {
            unsigned char b = static_cast<unsigned char>(s[i]);
            if (b >= 0x40 && b <= 0x7E) return i + 1;
            if (b < 0x20 || b > 0x3F) return i;
            ++i;
        }
        return n;
    }
    if (next == ']') {
        ++i;
        while (i < n) {
            if (s[i] == '\x07') return i + 1;
            if (s[i] == '\x1b' && i + 1 < n && s[i + 1] == '\\') return i + 2;
            ++i;
        }
        return n;
    }
    return i;
}

int display_width(const std::string& s) {
    int cols = 0;
    size_t i = 0;
    uint32_t prev_cp = 0;
    while (i < s.size()) {
        if (s[i] == '\x1b') {
            i = skip_ansi_csi_or_osc(s, i);
            continue;
        }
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
