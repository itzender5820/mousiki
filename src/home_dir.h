#pragma once

// Cross-platform home-directory resolution.
// POSIX shells set HOME; Windows sets USERPROFILE. Windows is checked
// first because terminals like Git Bash/MSYS also set HOME to a
// POSIX-style path (/c/Users/...) that Win32 file APIs don't understand.
// If neither is set we fall back to "." so the app still runs (config
// lands in the working directory) instead of misbehaving.
#include <cstdlib>
#include <filesystem>

namespace muisc {

inline std::filesystem::path home_dir() {
#if defined(_WIN32)
    if (const char* up = std::getenv("USERPROFILE"); up && *up)
        return std::filesystem::path(up);
#endif
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home);
    return std::filesystem::path(".");
}

} // namespace muisc
