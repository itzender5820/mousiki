#pragma once
#include <cstdlib>
#include <filesystem>
#include <string>

namespace muisc {

namespace fs = std::filesystem;

// Normalizes redundant trailing slashes while preserving "/" as root.
inline fs::path normalize_base_dir(const std::string& raw) {
    std::string trimmed = raw;
    while (trimmed.size() > 1 && trimmed.back() == '/') {
        trimmed.pop_back();
    }
    fs::path p = fs::path(trimmed).lexically_normal();
    std::string s = p.string();
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    return fs::path(s);
}

// Strict XDG Base Directory lookup:
// Honors `env_var` ONLY when set, non-empty, and an absolute path starting with '/'.
// Otherwise falls back to $HOME/<fallback_rel> (or ./<fallback_rel> if HOME is unset/empty).
inline fs::path xdg_base_dir(const char* env_var, const char* fallback_rel) {
    if (env_var) {
        const char* val = std::getenv(env_var);
        if (val && val[0] == '/') {
            return normalize_base_dir(val);
        }
    }
    const char* home = std::getenv("HOME");
    fs::path base = (home && home[0] != '\0') ? normalize_base_dir(home) : fs::path(".");
    return (base / fallback_rel).lexically_normal();
}

inline fs::path xdg_config_dir() {
    return xdg_base_dir("XDG_CONFIG_HOME", ".config") / "mousiki";
}

inline fs::path xdg_cache_dir() {
    return xdg_base_dir("XDG_CACHE_HOME", ".cache") / "mousiki";
}

inline fs::path xdg_data_dir() {
    return xdg_base_dir("XDG_DATA_HOME", ".local/share") / "mousiki";
}

} // namespace muisc
