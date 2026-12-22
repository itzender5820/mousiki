#pragma once
#include "backend/lyrics/ttml_sync.h"
#include "common/settings.h"
#include <string>
#include <vector>

namespace muisc {

// Returns indices of all lyric lines active at `elapsed` (supports overlapping
// multi-agent / background lines). `out_anchor` receives the scroll anchor
// index (last active line if any, else last started line, else 0).
std::vector<int> find_active_lyric_lines(const std::vector<LyricLine>& lines,
                                         double elapsed,
                                         int& out_anchor);

// Renders `height` rows of exact visible width `width` for the lyrics panel.
// In multi-agent tracks (`has_multi_agent == true`), agent 0 aligns left,
// agent 1 aligns right, and agent 2+ aligns center; overlapping active lines
// progress simultaneously across all animation modes.
std::vector<std::string> render_lyrics_panel(const std::vector<LyricLine>& lines,
                                             bool has_multi_agent,
                                             double elapsed,
                                             int width,
                                             int height,
                                             const Settings& settings);

} // namespace muisc
