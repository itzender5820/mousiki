// Added by Salman Basheer M S, 2026: native Windows support.
#ifdef _WIN32
#include "terminal_win.h"
#include <windows.h>
#include <deque>
#include <string>
#include <iostream>
#include <streambuf>

namespace muisc::winterm {

namespace {

DWORD g_in_mode = 0, g_out_mode = 0;
UINT g_in_cp = 0, g_out_cp = 0;
volatile LONG g_active = 0;
std::deque<unsigned char> g_bytes;
wchar_t g_high = 0;

HANDLE in() { return GetStdHandle(STD_INPUT_HANDLE); }
HANDLE out() { return GetStdHandle(STD_OUTPUT_HANDLE); }

// std::cout goes straight to WriteFile(): the C runtime would otherwise
// re-encode UTF-8 byte by byte and garble the box and braille characters.
class ConsoleBuf : public std::streambuf {
    std::string data_;
    int overflow(int c) override {
        if (c != EOF) data_ += static_cast<char>(c);
        return 0;
    }
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        data_.append(s, static_cast<size_t>(n));
        return n;
    }
    int sync() override {
        size_t done = 0;
        while (done < data_.size()) {
            DWORD n = 0;
            if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), data_.data() + done,
                           static_cast<DWORD>(data_.size() - done), &n, nullptr) || n == 0) break;
            done += n;
        }
        data_.clear();
        return 0;
    }
};
ConsoleBuf g_console;
std::streambuf* g_old_buf = nullptr;

void restore_modes() {
    SetConsoleMode(in(), g_in_mode);
    SetConsoleMode(out(), g_out_mode);
    SetConsoleCP(g_in_cp);
    SetConsoleOutputCP(g_out_cp);
}

BOOL WINAPI on_close(DWORD) {
    if (InterlockedExchange(&g_active, 0)) {
        const char seq[] = "\x1b[0m\x1b[?25h\x1b[?1049l";
        DWORD n = 0;
        WriteFile(out(), seq, sizeof(seq) - 1, &n, nullptr);
        restore_modes();
    }
    return FALSE; // let Windows end the process
}

void push_utf8(uint32_t cp) {
    if (cp < 0x80) {
        g_bytes.push_back((unsigned char)cp);
        return;
    }
    int extra = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
    g_bytes.push_back((unsigned char)((0xF00 >> (extra + 1)) | (cp >> (6 * extra))));
    while (extra--) g_bytes.push_back((unsigned char)(0x80 | ((cp >> (6 * extra)) & 0x3F)));
}

void drain_events() {
    DWORD pending = 0;
    while (GetNumberOfConsoleInputEvents(in(), &pending) && pending > 0) {
        INPUT_RECORD r;
        DWORD n = 0;
        if (!ReadConsoleInputW(in(), &r, 1, &n) || n == 0) return;
        if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
        wchar_t c = r.Event.KeyEvent.uChar.UnicodeChar;
        if (c == 0) continue;
        if (c >= 0xD800 && c <= 0xDBFF) {
            g_high = c;
        } else if (c >= 0xDC00 && c <= 0xDFFF) {
            if (g_high) push_utf8(0x10000 + ((g_high - 0xD800) << 10) + (c - 0xDC00));
            g_high = 0;
        } else {
            // Enter arrives as CR; the app expects LF, as termios delivers it.
            push_utf8(c == L'\r' ? L'\n' : c);
        }
    }
}

} // namespace

void apply_raw() {
    DWORD mode = ENABLE_PROCESSED_INPUT | ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS;
    SetConsoleMode(in(), mode);
}

bool enter_raw() {
    if (!GetConsoleMode(in(), &g_in_mode) || !GetConsoleMode(out(), &g_out_mode)) return false;
    g_in_cp = GetConsoleCP();
    g_out_cp = GetConsoleOutputCP();
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    if (!SetConsoleMode(out(), g_out_mode | ENABLE_PROCESSED_OUTPUT |
                                   ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
        return false; // console too old for ANSI (before Windows 10)
    }
    apply_raw();
    g_old_buf = std::cout.rdbuf(&g_console);
    g_active = 1;
    SetConsoleCtrlHandler(on_close, TRUE);
    return true;
}

void leave_raw() {
    if (InterlockedExchange(&g_active, 0)) {
        SetConsoleCtrlHandler(on_close, FALSE);
        std::cout.flush();
        std::cout.rdbuf(g_old_buf);
        restore_modes();
    }
}

bool read_byte(unsigned char& b, int timeout_ms) {
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        drain_events();
        if (!g_bytes.empty()) {
            b = g_bytes.front();
            g_bytes.pop_front();
            return true;
        }
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return false;
        if (WaitForSingleObject(in(), (DWORD)(deadline - now)) != WAIT_OBJECT_0) return false;
    }
}

bool size(int& rows, int& cols) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (!GetConsoleScreenBufferInfo(out(), &info)) return false;
    rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    cols = info.srWindow.Right - info.srWindow.Left + 1;
    return rows > 0 && cols > 0;
}

// Windows has no wcwidth(): zero for combining marks, two for wide ranges.
int char_width(uint32_t cp) {
    struct Range { uint32_t lo, hi; };
    static const Range zero[] = {{0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD},
                                 {0x0610, 0x061A}, {0x064B, 0x065F}, {0x0E31, 0x0E31},
                                 {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF},
                                 {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x20D0, 0x20FF},
                                 {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}};
    static const Range wide[] = {{0x1100, 0x115F}, {0x2E80, 0x303E}, {0x3041, 0x33FF},
                                 {0x3400, 0x4DBF}, {0x4E00, 0x9FFF}, {0xA000, 0xA4CF},
                                 {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE30, 0xFE4F},
                                 {0xFF00, 0xFF60}, {0xFFE0, 0xFFE6}, {0x1F300, 0x1F64F},
                                 {0x1F900, 0x1F9FF}, {0x20000, 0x3FFFD}};
    if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0;
    for (const auto& r : zero) if (cp >= r.lo && cp <= r.hi) return 0;
    for (const auto& r : wide) if (cp >= r.lo && cp <= r.hi) return 2;
    return 1;
}

} // namespace muisc::winterm
#endif
