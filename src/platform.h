#pragma once

// Small cross-platform shims shared by the files that were POSIX-only
// before the Windows port. Deliberately tiny.

#ifdef _WIN32

#include <BaseTsd.h> // SSIZE_T -- shipped by both MSVC and MinGW-w64

// The POSIX-leaning code in this project says ssize_t. MinGW-w64 already
// typedef's it (same type, so this redefinition is a legal C++11 no-op
// there); MSVC doesn't have it at all.
using ssize_t = SSIZE_T;

#endif
