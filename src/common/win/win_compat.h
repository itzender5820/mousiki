// Added by Salman Basheer M S, 2026: native Windows support.
// Small POSIX gaps needed for the native Windows build.
#pragma once
#ifdef _WIN32
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <sys/types.h>

inline struct tm* localtime_r(const time_t* t, struct tm* out) {
    return localtime_s(out, t) == 0 ? out : nullptr;
}

// Single-reader replacement for pread(): moves the file position.
inline long long mousiki_pread(int fd, void* buf, size_t len, long long offset) {
    if (_lseeki64(fd, offset, SEEK_SET) < 0) return -1;
    return _read(fd, buf, static_cast<unsigned>(len));
}
#endif
