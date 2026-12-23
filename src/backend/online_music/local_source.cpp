#include "local_source.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>

namespace muisc {

bool LocalSource::is_audio_file(const fs::path& p) {
    static const std::set<std::string> exts = {".wav", ".mp3", ".opus", ".flac", ".ogg", ".m4a", ".aac", ".webm"};
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return exts.count(ext) > 0;
}

void LocalSource::scan_incremental(const std::vector<std::string>& custom_paths,
                                   const std::function<void(LocalTrack)>& on_track,
                                   const std::atomic<bool>* stop_flag) const {
    std::vector<fs::path> roots;

    if (!custom_paths.empty()) {
        for (const auto& cp : custom_paths) {
            roots.push_back(fs::path(cp));
        }
    } else {
        const char* home = std::getenv("HOME");
        if (home) {
            roots.push_back(fs::path(home) / "Music");
            roots.push_back(fs::path(home) / "disk" / "Music");
        }
    }

    if (roots.empty()) return;

    // Dedupe by resolved (symlink-following) path — if one root is a
    // symlink that overlaps with the other (common on Android, e.g.
    // "disk" pointing into shared storage that also contains "Music"),
    // recursive_directory_iterator would otherwise walk and list the
    // exact same file twice, once per root.
    std::set<std::string> seen_canonical;

    for (const auto& root : roots) {
        if (stop_flag && stop_flag->load(std::memory_order_relaxed)) return;
        std::error_code ec;
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            if (stop_flag && stop_flag->load(std::memory_order_relaxed)) return;
            const fs::path& p = it->path();
            // Check extension BEFORE stat()/is_regular_file() so non-audio
            // clutter on slow filesystems (e.g., Android FUSE) skips extra syscalls.
            if (!is_audio_file(p)) continue;
            std::error_code fec;
            if (!it->is_regular_file(fec) || fec) continue;
            std::error_code cec;
            fs::path canon = fs::canonical(p, cec);
            std::string key = cec ? p.string() : canon.string();
            if (!seen_canonical.insert(key).second) continue;

            std::string folder = p.parent_path().filename().string();
            if (folder.empty() || fs::path(folder) == root.filename()) folder = "-";
            on_track({p.stem().string(), p, folder});
        }
    }
}

std::vector<LocalTrack> LocalSource::scan(const std::vector<std::string>& custom_paths) const {
    std::vector<LocalTrack> tracks;
    scan_incremental(custom_paths, [&](LocalTrack t) { tracks.push_back(std::move(t)); });
    return tracks;
}

std::optional<LocalTrack> LocalSource::find(const std::string& query, const std::vector<std::string>& custom_paths) const {
    auto to_lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    std::string needle = query;
    std::transform(needle.begin(), needle.end(), needle.begin(), to_lower);

    for (const auto& track : scan(custom_paths)) {
        std::string hay = track.title;
        std::transform(hay.begin(), hay.end(), hay.begin(), to_lower);
        if (hay.find(needle) != std::string::npos) return track;
    }
    return std::nullopt;
}

} // namespace muisc
