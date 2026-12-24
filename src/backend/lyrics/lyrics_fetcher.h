#pragma once
#include "ttml_sync.h"
#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace muisc {

namespace fs = std::filesystem;

enum class LyricsStatus {
    Ok,
    NotFound,        // ran fine, no lyrics available for this track
    Error,
};

struct LyricsResult {
    LyricsStatus status = LyricsStatus::Error;
    std::vector<LyricLine> lines;
    std::vector<LyricAgent> agents;
    bool has_multi_agent = false;
    bool is_ttml = false;
    std::string message;   // human-readable status/error, shown in the lyrics panel
    std::string source;    // "local" | "better-lyrics" | "kugou" | "lrclib" | ""
    std::string raw_lrc;   // raw LRC or TTML payload, kept for sidecar caching
};

// Pure HTTPS URL builders for KuGou endpoints (shared by try_kugou() and tests).
std::string build_kugou_search_url(const std::string& song, const std::string& artist);
std::string build_kugou_download_url(const std::string& lyric_id, const std::string& access_key);

// Priority chain: local sidecar (<stem>.ttml first, then <stem>.lrc) ->
// Better Lyrics (raw TTML with agent & word/line end timings) -> KuGou (KRC
// word-level, converted to enhanced LRC) -> LRCLIB (line-synced LRC).
// Network fetches are saved back next to `track_path` as .ttml or .lrc so
// subsequent plays stay offline and preserve multi-agent metadata.
LyricsResult fetch_synced_lyrics(const std::string& title, const std::string& artist,
                                  const fs::path& track_path = fs::path(),
                                  bool force_network = false,
                                  const std::atomic<bool>* cancel_flag = nullptr);

} // namespace muisc
