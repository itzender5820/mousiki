#pragma once
#include <string>

namespace muisc {

// Non-overlapping logical key codes returned by TerminalIO::poll_key().
// Printable ASCII/UTF-8 bytes remain in 0..255; navigation and function keys
// live at >= 1000 so escape sequences never collide with letters like 'A'..'D'.
enum KeyCode : int {
    KEY_NONE      = 0,
    KEY_TAB       = 9,
    KEY_ENTER     = '\n',
    KEY_ESC       = 27,
    KEY_BACKSPACE = 127,

    KEY_UP        = 1001,
    KEY_DOWN      = 1002,
    KEY_RIGHT     = 1003,
    KEY_LEFT      = 1004,
    KEY_HOME      = 1005,
    KEY_END       = 1006,
    KEY_INSERT    = 1007,
    KEY_DELETE    = 1008,
    KEY_PAGE_UP   = 1009,
    KEY_PAGE_DOWN = 1010,
    KEY_SHIFT_TAB = 1011,
};

// Raw, non-canonical, no-echo terminal mode + non-blocking key reads.
// Panel/box drawing lives in app.cpp; this is just the terminal plumbing.
class TerminalIO {
public:
    TerminalIO();
    ~TerminalIO();

    void restore();

    // Non-blocking single "logical" key read. Parses CSI/SS3 escape sequences
    // into isolated KeyCode values (>= 1000). A bare ESC rapidly followed by a
    // non-CSI/SS3 byte (e.g. Esc then 'q') queues that byte for the next poll
    // instead of dropping both as KEY_NONE. Returns KEY_NONE (0) when no key is ready.
    int poll_key();

    int rows() const;
    int cols() const;

private:
    bool raw_mode_active_ = false;
    int pending_key_ = KEY_NONE;
    void reassert_raw_mode(); // see poll_key()'s definition for why this exists
};

std::string pad_right(const std::string& s, int width);
std::string pad_left(const std::string& s, int width);
std::string truncate_str(const std::string& s, int width);
std::string utf8_take(const std::string& s, int width);

// Computes terminal display width of a UTF-8 string based on wcwidth.
int display_width(const std::string& s);

} // namespace muisc
