#pragma once
#include <string>
#include <vector>

namespace muisc {

// One word or syllable span inside a LyricLine.
// `join_space` records whether whitespace preceded this span inside the line,
// allowing syllable-split TTML spans ("beau" + "ti" + "ful") to render without
// injected spaces while keeping separate words spaced properly.
struct LyricWord {
    double start_time = 0.0;
    double end_time = 0.0;
    bool has_end = false;
    std::string text;
    bool join_space = true;
};

// Vocalist / performer metadata declared via <ttm:agent> or inferred from
// ttm:agent attributes on <p>/<div>/<span> elements.
struct LyricAgent {
    std::string id;   // e.g. "v1", "v2", "v1000"
    std::string name; // optional <ttm:name> text
    std::string type; // optional type attribute (e.g. "person", "group")
    int index = 0;    // 0 = 1st agent (left), 1 = 2nd agent (right), 2+ = center
};

// One lyric paragraph (or background vocal span) with optional word timings.
struct LyricLine {
    double start_time = 0.0;
    double end_time = 0.0;
    bool has_end = false;
    std::string full_text;
    std::vector<LyricWord> words;
    std::string agent_id;
    int agent_index = 0;
    bool is_background = false;
};

struct ParsedLyrics {
    std::vector<LyricLine> lines;
    std::vector<LyricAgent> agents;
    bool has_multi_agent = false;
};

// Returns true when `content` appears to be a TTML XML document (<tt ...>).
bool is_ttml_content(const std::string& content);

// Parses TTML clock times (HH:MM:SS.fff, MM:SS.fff, SS.fff) and offset times
// (e.g. 12.5s, 450ms, 1.5m, 0.5h) into non-negative seconds.
bool parse_ttml_time(const std::string& value, double& out_sec);

// Parses a TTML document preserving <ttm:agent> assignments, line/word end
// timestamps, background vocal spans (ttm:role="x-bg"), and line-synced <p>
// elements. Skips translation/romanization spans (x-translation, x-roman).
ParsedLyrics parse_ttml_lyrics(const std::string& ttml);

} // namespace muisc
