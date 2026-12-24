#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace muisc {

namespace fs = std::filesystem;

struct QuickstartEntry {
    std::string path;
    std::string title;
    std::string folder;
    std::string artist;         // empty if unknown
    double duration_sec = -1.0; // <= 0 if unknown
    uint64_t file_size = 0;
    int64_t mtime_sec = 0;
};

// Path to $XDG_CACHE_HOME/mousiki/quickstart/data.cache (or $HOME/.cache/...).
fs::path quickstart_cache_path();

// Last MSK-* diagnostic from quickstart cache/clip operations (empty if none).
std::string last_quickstart_error();

// Reads cached track entries and durations. Returns false if absent, empty,
// or header mismatches. Malformed lines are skipped safely.
bool load_quickstart_cache(std::vector<QuickstartEntry>& out);

// Atomically persists entries to data.cache (temp file + rename).
bool save_quickstart_cache(const std::vector<QuickstartEntry>& entries);

// Single POSIX stat() syscall returning file size and mtime for a regular file.
// Returns false if missing, inaccessible, or not a regular file.
bool stat_file_sig(const fs::path& path, uint64_t& size_out, int64_t& mtime_out);

// Maximum duration cached on exit for instant next-session playback.
constexpr double kQuickstartClipSeconds = 7.0;

struct QuickstartClip {
    int sample_rate = 44100;
    double start_sec = 0.0;
    uint64_t total_sec = 0;
    bool is_local = true;
    std::string path;
    std::string video_id;
    std::string title;
    std::string artist;
    std::string location;
    std::string format;
    std::string sampling;
    std::string file_size;
    std::string year;
    std::vector<float> samples; // mono f32 PCM starting at `start_sec`
};

// Path to $XDG_CACHE_HOME/mousiki/quickstart/resume_clip.bin (or $HOME/.cache/...).
fs::path quickstart_clip_path();

// Atomically persists up to 7 seconds of PCM + metadata for instant resume.
bool save_quickstart_clip(const QuickstartClip& clip);

// Loads and validates the saved resume clip. Returns false if missing or corrupt.
bool load_quickstart_clip(QuickstartClip& out);

// Removes the saved resume clip (consumed once on startup).
void delete_quickstart_clip();

} // namespace muisc
