#pragma once
#include <filesystem>
#include <string>

namespace muisc {

namespace fs = std::filesystem;

class CacheManager {
public:
    CacheManager();

    // $XDG_CACHE_HOME/mousiki (or $HOME/.cache/mousiki), created if missing
    const fs::path& cache_dir() const { return cache_dir_; }
    const std::string& last_error() const { return last_error_; }

    // Deterministic, filesystem-safe path for a given song title, e.g.
    // "Never Gonna Give You Up" -> ~/.cache/muisc/never_gonna_give_you_up.opus
    fs::path path_for(const std::string& title, const std::string& ext = "opus") const;

    bool is_cached(const std::string& title, const std::string& ext = "opus") const;

    // Strips path separators and filesystem-reserved characters, trims leading/
    // trailing spaces and dots, and truncates safely on a UTF-8 boundary.
    static std::string sanitize(const std::string& raw);

private:
    fs::path cache_dir_;
    std::string last_error_;
};

} // namespace muisc
