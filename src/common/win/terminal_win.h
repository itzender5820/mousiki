// Added by Salman Basheer M S, 2026: native Windows support.
// Console handling for terminal_ui.cpp on Windows.
#pragma once
#ifdef _WIN32
#include <cstdint>

namespace muisc::winterm {

bool enter_raw();   // raw VT input + ANSI output; restores itself on close
void apply_raw();
void leave_raw();
bool read_byte(unsigned char& out, int timeout_ms); // UTF-8 input bytes
bool size(int& rows, int& cols);
int char_width(uint32_t cp);

} // namespace muisc::winterm
#endif
