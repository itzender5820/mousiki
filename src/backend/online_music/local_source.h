#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace muisc {

namespace fs = std::filesystem;

struct LocalTrack {
    std::string title;   // filename stem
    fs::path path;
    std::string folder_artist; // parent directory name, used as a cheap
                                // "Artist" column guess for the list view
                                // (real tag lookup is reserved for the
                                // currently-loaded track's metadata panel)
};

class LocalSource {
public:
    // Scans the provided paths, falling back to defaults if empty.
    std::vector<LocalTrack> scan(const std::vector<std::string>& custom_paths = {}) const;

    // Streams discovered tracks to `on_track` as they are found and stops
    // promptly when `stop_flag` becomes true.
    void scan_incremental(const std::vector<std::string>& custom_paths,
                          const std::function<void(LocalTrack)>& on_track,
                          const std::atomic<bool>* stop_flag = nullptr) const;

    // Case-insensitive substring match against title.
    std::optional<LocalTrack> find(const std::string& query, const std::vector<std::string>& custom_paths = {}) const;

private:
    static bool is_audio_file(const fs::path& p);
};

} // namespace muisc
