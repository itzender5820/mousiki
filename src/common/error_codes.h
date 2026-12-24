#pragma once
#include <array>
#include <cstddef>
#include <string>

namespace muisc {

// Centralized MSK-* error code registry aligned with SUPPORT.md.
// Assigned codes are permanent and never reused.
enum class ErrorCode {
    None = 0,

    // PLY — Playback
    PLY001,
    PLY002,
    PLY003,
    PLY004,
    PLY005,
    PLY200,

    // DEC — Decode / Format
    DEC001,
    DEC100,
    DEC101,
    DEC200,
    DEC201,
    DEC202,
    DEC203,

    // FIL — Files / Storage
    FIL001,
    FIL100,
    FIL101,
    FIL102,
    FIL103,
    FIL200,
    FIL201,

    // NET / STR — Network & Streaming
    NET001,
    NET002,
    NET003,
    NET100,
    STR101,
    STR102,
    STR200,
    STR201,

    // AUD — Audio Output
    AUD001,
    AUD002,
    AUD100,
    AUD101,
    AUD200,
    AUD201,

    // LIB — Library / Database
    LIB001,
    LIB002,
    LIB100,
    LIB101,
    LIB200,
    LIB201,
    LIB202,

    // QUE — Queue
    QUE001,
    QUE100,
    QUE101,

    // LYR — Lyrics
    LYR001,
    LYR002,
    LYR003,
    LYR004,

    // CFG — Configuration
    CFG100,
    CFG101,

    // SYS — Internal
    SYS900,
    SYS901,
    SYS902,
    SYS903,
};

struct ErrorEntry {
    ErrorCode id;
    const char* code;
    const char* domain;
    const char* default_message;
};

inline constexpr std::array<ErrorEntry, 54> kErrorRegistry = {{
    {ErrorCode::PLY001, "MSK-PLY001", "PLY", "Playback stalled. Buffering track..."},
    {ErrorCode::PLY002, "MSK-PLY002", "PLY", "Couldn't start track. Skipping to the next song."},
    {ErrorCode::PLY003, "MSK-PLY003", "PLY", "Seek position is outside the track length."},
    {ErrorCode::PLY004, "MSK-PLY004", "PLY", "Gapless transition failed; falling back to normal playback."},
    {ErrorCode::PLY005, "MSK-PLY005", "PLY", "Couldn't find track to continue after cached intro; switching to the next track."},
    {ErrorCode::PLY200, "MSK-PLY200", "PLY", "Playback engine crashed. Restarting it now."},

    {ErrorCode::DEC001, "MSK-DEC001", "DEC", "File has a damaged section; skipped ahead."},
    {ErrorCode::DEC100, "MSK-DEC100", "DEC", "Format isn't supported yet."},
    {ErrorCode::DEC101, "MSK-DEC101", "DEC", "File is DRM-protected and can't be played."},
    {ErrorCode::DEC200, "MSK-DEC200", "DEC", "File is corrupted or empty (0 bytes)."},
    {ErrorCode::DEC201, "MSK-DEC201", "DEC", "Unsupported sample rate or bit depth."},
    {ErrorCode::DEC202, "MSK-DEC202", "DEC", "Codec is missing on this device."},
    {ErrorCode::DEC203, "MSK-DEC203", "DEC", "PCM buffer exceeded maximum safety limit."},

    {ErrorCode::FIL001, "MSK-FIL001", "FIL", "File moved or was deleted. Removed from queue."},
    {ErrorCode::FIL100, "MSK-FIL100", "FIL", "No permission to read or write folder."},
    {ErrorCode::FIL101, "MSK-FIL101", "FIL", "Storage is full; can't save cache/downloads."},
    {ErrorCode::FIL102, "MSK-FIL102", "FIL", "SD card or external drive was removed."},
    {ErrorCode::FIL103, "MSK-FIL103", "FIL", "Filename has unsupported characters."},
    {ErrorCode::FIL200, "MSK-FIL200", "FIL", "File is locked by another app."},
    {ErrorCode::FIL201, "MSK-FIL201", "FIL", "Path is too long."},

    {ErrorCode::NET001, "MSK-NET001", "NET", "No connection. Playing offline tracks only."},
    {ErrorCode::NET002, "MSK-NET002", "NET", "Slow connection; quality lowered."},
    {ErrorCode::NET003, "MSK-NET003", "NET", "Request timed out."},
    {ErrorCode::NET100, "MSK-NET100", "NET", "Metered/mobile data blocked by your settings."},
    {ErrorCode::STR101, "MSK-STR101", "STR", "Track unavailable in your region."},
    {ErrorCode::STR102, "MSK-STR102", "STR", "Rate limit reached; retry later."},
    {ErrorCode::STR200, "MSK-STR200", "STR", "Stream was removed by the provider."},
    {ErrorCode::STR201, "MSK-STR201", "STR", "Server returned an HTTP error; try again later."},

    {ErrorCode::AUD001, "MSK-AUD001", "AUD", "Output device changed. Playback paused."},
    {ErrorCode::AUD002, "MSK-AUD002", "AUD", "Bluetooth disconnected."},
    {ErrorCode::AUD100, "MSK-AUD100", "AUD", "Audio focus taken by another app."},
    {ErrorCode::AUD101, "MSK-AUD101", "AUD", "Exclusive/bit-perfect mode unavailable on this device."},
    {ErrorCode::AUD200, "MSK-AUD200", "AUD", "No audio output device found. Connect speakers or headphones and retry."},
    {ErrorCode::AUD201, "MSK-AUD201", "AUD", "Equalizer preset is invalid or corrupt."},

    {ErrorCode::LIB001, "MSK-LIB001", "LIB", "Scan interrupted; resume later."},
    {ErrorCode::LIB002, "MSK-LIB002", "LIB", "Duplicate track detected."},
    {ErrorCode::LIB100, "MSK-LIB100", "LIB", "Playlist already exists."},
    {ErrorCode::LIB101, "MSK-LIB101", "LIB", "Playlist import has unreadable entries."},
    {ErrorCode::LIB200, "MSK-LIB200", "LIB", "Library database is corrupted."},
    {ErrorCode::LIB201, "MSK-LIB201", "LIB", "Database version is newer than this app."},
    {ErrorCode::LIB202, "MSK-LIB202", "LIB", "Migration failed; backup restored."},

    {ErrorCode::QUE001, "MSK-QUE001", "QUE", "Queue is empty."},
    {ErrorCode::QUE100, "MSK-QUE100", "QUE", "Queue limit reached."},
    {ErrorCode::QUE101, "MSK-QUE101", "QUE", "Can't reorder: item no longer exists."},

    {ErrorCode::LYR001, "MSK-LYR001", "LYR", "No lyrics found for track."},
    {ErrorCode::LYR002, "MSK-LYR002", "LYR", "Lyrics timing doesn't match the track."},
    {ErrorCode::LYR003, "MSK-LYR003", "LYR", "Tags (ID3/Vorbis) are unreadable; using filename."},
    {ErrorCode::LYR004, "MSK-LYR004", "LYR", "Album art is too large or invalid; skipped."},

    {ErrorCode::CFG100, "MSK-CFG100", "CFG", "Settings file is invalid; defaults restored."},
    {ErrorCode::CFG101, "MSK-CFG101", "CFG", "Unknown setting ignored."},

    {ErrorCode::SYS900, "MSK-SYS900", "SYS", "Unexpected internal error."},
    {ErrorCode::SYS901, "MSK-SYS901", "SYS", "Out of memory."},
    {ErrorCode::SYS902, "MSK-SYS902", "SYS", "Feature not implemented."},
    {ErrorCode::SYS903, "MSK-SYS903", "SYS", "Invalid internal state."},
}};

inline const ErrorEntry* lookup_error(ErrorCode code) {
    for (const auto& entry : kErrorRegistry) {
        if (entry.id == code) return &entry;
    }
    return nullptr;
}

inline const char* error_code_str(ErrorCode code) {
    if (const ErrorEntry* e = lookup_error(code)) return e->code;
    return "";
}

inline std::string format_error(ErrorCode code, const std::string& detail = "") {
    const ErrorEntry* e = lookup_error(code);
    if (!e) return detail;
    const std::string& msg = detail.empty() ? std::string(e->default_message) : detail;
    return std::string(e->code) + ": " + msg;
}

} // namespace muisc
