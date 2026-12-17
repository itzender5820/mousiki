#pragma once

// Small cross-platform shims shared by the files that were POSIX-only
// before the Windows port. Deliberately tiny.

#ifdef _WIN32

#include <BaseTsd.h> // SSIZE_T -- shipped by both MSVC and MinGW-w64

// The POSIX-leaning code in this project says ssize_t. MinGW-w64 defines
// it itself (same type, so this redefinition is a legal C++11 no-op
// there); MSVC has none.
using ssize_t = SSIZE_T;

#endif

// Compact wcwidth approximation for MSVC, which has no wcwidth() in its
// UCRT. Covers the ranges mousiki actually renders: control chars and
// combining marks get 0, East Asian Wide/Fullwidth + emoji get 2,
// everything else 1. Indic scripts never reach this (indic_codepoint_
// width() handles them upstream), and the box-drawing/braille art
// (0x2500 and 0x2800 blocks) stays width 1 -- exactly what the UI
// layout assumes.
#if defined(_WIN32) && defined(_MSC_VER) && !defined(__MINGW32__)

#include <cstdint>

namespace muisc {

inline int mousiki_wcwidth(uint32_t cp) {
    if (cp == 0) return 0;
    if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0; // C0/C1 controls
    if ((cp >= 0x0300 && cp <= 0x036F) ||  // combining diacritical marks
        (cp >= 0x0483 && cp <= 0x0489) ||  // combining Cyrillic
        (cp >= 0x0591 && cp <= 0x05BD) ||  // Hebrew points (subset)
        (cp >= 0x0610 && cp <= 0x061A) ||  // Arabic small high (subset)
        (cp >= 0x064B && cp <= 0x065F) ||  // Arabic combining marks
        (cp >= 0x06D6 && cp <= 0x06DC) ||  // Arabic small high
        (cp >= 0x1AB0 && cp <= 0x1AFF) ||  // combining diac. extended
        (cp >= 0x1DC0 && cp <= 0x1DFF) ||  // combining diac. supplemental
        (cp >= 0x200B && cp <= 0x200F) ||  // ZWSP, ZWNJ, ZWJ, LRM, RLM
        (cp == 0x2060 || cp == 0xFEFF) ||  // word joiner, BOM/ZWNBSP
        (cp >= 0x20D0 && cp <= 0x20FF) ||  // combining marks for symbols
        (cp >= 0xFE00 && cp <= 0xFE0F) ||  // variation selectors
        (cp >= 0xFE20 && cp <= 0xFE2F))    // combining half marks
        return 0;
    if ((cp >= 0x1100  && cp <= 0x115F) ||  // Hangul Jamo
        (cp >= 0x2E80  && cp <= 0x303E) ||  // CJK radicals, Kangxi
        (cp >= 0x3041  && cp <= 0x33FF) ||  // Hiragana through CJK compat
        (cp >= 0x3400  && cp <= 0x4DBF) ||  // CJK extension A
        (cp >= 0x4E00  && cp <= 0x9FFF) ||  // CJK unified ideographs
        (cp >= 0xA000  && cp <= 0xA4CF) ||  // Yi syllables
        (cp >= 0xAC00  && cp <= 0xD7A3) ||  // Hangul syllables
        (cp >= 0xF900  && cp <= 0xFAFF) ||  // CJK compat ideographs
        (cp >= 0xFE10  && cp <= 0xFE19) ||  // vertical forms
        (cp >= 0xFE30  && cp <= 0xFE6F) ||  // CJK compatibility forms
        (cp >= 0xFF00  && cp <= 0xFF60) ||  // fullwidth forms
        (cp >= 0xFFE0  && cp <= 0xFFE6) ||  // fullwidth signs
        (cp >= 0x1F300 && cp <= 0x1F64F) ||  // symbols/emoji (render wide)
        (cp >= 0x1F900 && cp <= 0x1F9FF) ||  // supplement symbols/emoji
        (cp >= 0x20000 && cp <= 0x3FFFD))   // CJK extensions B+
        return 2;
    return 1;
}

} // namespace muisc

#endif
