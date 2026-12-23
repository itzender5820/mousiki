#include "youtube_source.h"
#include "common/process_util.h"
#include <sstream>

namespace muisc {

// yt-dlp --print "%(title)s\t%(artist,uploader)s" "ytsearch1:QUERY"
// gives us a title before we commit to a deterministic cache filename.
static bool probe_title(const std::string& query, std::string& id, std::string& title, std::string& artist) {
    std::string cmd = ytdlp_binary() + " --ignore-config -4 --no-warnings --match-filters \"categories *= 'Music' & duration >= 90\" --flat-playlist "
                       "--print \"%(id)s\t%(title)s\t%(uploader)s\" " +
                       shell_quote("ytsearch10:" + query);
    ProcResult r = run_capture(cmd);
    if (!r.ok() || r.out.empty()) return false;

    // First line only (in case yt-dlp prints extra diagnostics).
    std::istringstream stream(r.out);
    std::string line;
    std::getline(stream, line);
    
    auto t1 = line.find('\t');
    if (t1 == std::string::npos) return false;
    auto t2 = line.find('\t', t1 + 1);
    
    id = line.substr(0, t1);
    if (t2 == std::string::npos) {
        title = line.substr(t1 + 1);
        artist.clear();
    } else {
        title = line.substr(t1 + 1, t2 - t1 - 1);
        artist = line.substr(t2 + 1);
    }
    
    if (!id.empty() && id.back() == '\r') id.pop_back();
    if (!title.empty() && title.back() == '\r') title.pop_back();
    if (!artist.empty() && artist.back() == '\r') artist.pop_back();
    return !title.empty() && !id.empty();
}

static std::optional<fs::path> find_cached_audio(const CacheManager& cache, const std::string& title) {
    static const char* kAudioExts[] = {"opus", "webm", "m4a", "ogg", "mp3", "aac", "flac", "wav", "mp4"};
    for (const char* ext : kAudioExts) {
        if (cache.is_cached(title, ext)) return cache.path_for(title, ext);
    }
    return std::nullopt;
}

static std::optional<SongResult> download_or_get_cached(CacheManager& cache,
                                                        const std::string& video_id,
                                                        const std::string& title,
                                                        const std::string& artist,
                                                        std::string* error_out) {
    if (auto existing = find_cached_audio(cache, title)) {
        return SongResult{title, artist, *existing, true};
    }

    fs::path base = cache.path_for(title, "opus");
    std::string output_tmpl = (base.parent_path() / base.stem()).string() + ".%(ext)s";
    std::string url = "https://www.youtube.com/watch?v=" + video_id;
    std::string cmd = ytdlp_binary() + " --ignore-config -f ba -o " +
                      shell_quote(output_tmpl) + " " + shell_quote(url);
    ProcResult r = run_capture(cmd, /*merge_stderr=*/true);

    if (auto saved = find_cached_audio(cache, title); r.ok() && saved) {
        return SongResult{title, artist, *saved, false};
    }
    if (error_out) *error_out = "yt-dlp download failed:\n" + r.out;
    return std::nullopt;
}

std::optional<SongResult> YoutubeSource::resolve(const std::string& query, std::string* error_out) {
    std::string id, title, artist;
    if (!probe_title(query, id, title, artist)) {
        if (error_out) *error_out = "yt-dlp couldn't find/reach a result for: " + query;
        return std::nullopt;
    }

    return download_or_get_cached(cache_, id, title, artist, error_out);
}

std::optional<SongResult> YoutubeSource::resolve_by_id(const std::string& video_id, const std::string& title,
                                                         const std::string& artist, std::string* error_out) {
    return download_or_get_cached(cache_, video_id, title, artist, error_out);
}

} // namespace muisc
