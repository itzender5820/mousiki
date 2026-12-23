#include "lyrics_renderer.h"
#include "frontend/terminal_ui/terminal_ui.h"
#include <algorithm>
#include <limits>
#include <sstream>
#include <unordered_set>

namespace muisc {

namespace {

int line_alignment_for(const LyricLine& line, bool has_multi_agent, const Settings& settings) {
    if (has_multi_agent) {
        if (line.agent_index == 0) return 1; // 1st agent -> left side
        if (line.agent_index == 1) return 2; // 2nd agent -> right side
        return 0;                            // 3rd+ / untagged -> center
    }
    return settings.lyrics_alignment; // 0=center, 1=left, 2=right
}

int line_wrap_width_for(int width, bool has_multi_agent) {
    if (has_multi_agent && width >= 24) {
        // Reserve breathing room across the box so left- and right-aligned
        // agents stay visually separated even on longer lines.
        return std::max(16, (width * 3) / 4);
    }
    return std::max(0, width);
}

std::string align_padded_ansi(const std::string& colored, int plain_len, int width, int align) {
    int total_pad = std::max(0, width - plain_len);
    int left_pad = 0;
    int right_pad = 0;
    if (align == 1) {
        left_pad = 0;
        right_pad = total_pad;
    } else if (align == 2) {
        left_pad = total_pad;
        right_pad = 0;
    } else {
        left_pad = total_pad / 2;
        right_pad = total_pad - left_pad;
    }
    return std::string(left_pad, ' ') + colored + std::string(right_pad, ' ');
}

struct RenderPiece {
    std::string text;
    double start_time = 0.0;
    double end_time = 0.0;
    bool has_end = false;
    bool has_ts = false;
    bool space_before = false;
    int word_idx = -1; // index into the line's full piece sequence
};

double word_duration_for(const std::vector<RenderPiece>& all_pieces, int idx) {
    const RenderPiece& p = all_pieces[idx];
    if (p.has_end && p.end_time > p.start_time) return p.end_time - p.start_time;
    if (idx + 1 < static_cast<int>(all_pieces.size()) && all_pieces[idx + 1].has_ts &&
        all_pieces[idx + 1].start_time > p.start_time) {
        return all_pieces[idx + 1].start_time - p.start_time;
    }
    if (idx > 0 && all_pieces[idx - 1].has_ts && p.start_time > all_pieces[idx - 1].start_time) {
        return p.start_time - all_pieces[idx - 1].start_time;
    }
    return 0.4;
}

std::vector<RenderPiece> build_line_pieces(const LyricLine& line, const Settings& settings) {
    std::vector<RenderPiece> pieces;
    if (!line.words.empty()) {
        pieces.reserve(line.words.size());
        for (size_t i = 0; i < line.words.size(); ++i) {
            const auto& w = line.words[i];
            RenderPiece p;
            p.text = remap_glyphs(w.text, settings);
            p.start_time = w.start_time;
            p.end_time = w.end_time;
            p.has_end = w.has_end && w.end_time > w.start_time;
            p.has_ts = true;
            p.space_before = (i > 0) && w.join_space;
            p.word_idx = static_cast<int>(i);
            pieces.push_back(std::move(p));
        }
    } else {
        std::istringstream iss(line.full_text);
        std::string w;
        while (iss >> w) {
            RenderPiece p;
            p.text = remap_glyphs(w, settings);
            p.start_time = line.start_time;
            p.end_time = line.end_time;
            p.has_end = line.has_end && line.end_time > line.start_time;
            p.has_ts = false;
            p.space_before = !pieces.empty();
            p.word_idx = static_cast<int>(pieces.size());
            pieces.push_back(std::move(p));
        }
    }
    return pieces;
}

std::vector<std::string> render_lyric_line_wrapped(const LyricLine& line,
                                                   bool has_multi_agent,
                                                   double elapsed,
                                                   int width,
                                                   bool is_active,
                                                   const Settings& settings) {
    if (width <= 0) return {""};
    std::vector<RenderPiece> all_pieces = build_line_pieces(line, settings);
    if (all_pieces.empty()) return {std::string(width, ' ')};

    const int wrap_w = line_wrap_width_for(width, has_multi_agent);
    const int align = line_alignment_for(line, has_multi_agent, settings);

    // Group syllable-joined pieces (space_before == false) so wrapping keeps
    // split words together unless the whole group exceeds `wrap_w`.
    std::vector<std::vector<RenderPiece>> groups;
    for (const auto& p : all_pieces) {
        if (groups.empty() || p.space_before) {
            groups.emplace_back();
        }
        groups.back().push_back(p);
    }

    std::vector<std::vector<RenderPiece>> rows;
    std::vector<RenderPiece> cur;
    int cur_len = 0;

    auto group_width = [](const std::vector<RenderPiece>& g) {
        int total = 0;
        for (const auto& p : g) total += display_width(p.text);
        return total;
    };

    for (const auto& g : groups) {
        int g_wlen = group_width(g);
        int gap = cur.empty() ? 0 : 1;
        if (cur_len + gap + g_wlen <= wrap_w) {
            for (size_t pi = 0; pi < g.size(); ++pi) {
                RenderPiece rp = g[pi];
                rp.space_before = (pi == 0) && !cur.empty();
                cur.push_back(std::move(rp));
            }
            cur_len += gap + g_wlen;
            continue;
        }

        if (!cur.empty() && g_wlen <= wrap_w) {
            rows.push_back(std::move(cur));
            cur.clear();
            cur_len = 0;
            for (size_t pi = 0; pi < g.size(); ++pi) {
                RenderPiece rp = g[pi];
                rp.space_before = false;
                cur.push_back(std::move(rp));
            }
            cur_len = g_wlen;
            continue;
        }

        // Oversized group: start fresh if needed and split piece-by-piece.
        if (!cur.empty()) {
            rows.push_back(std::move(cur));
            cur.clear();
            cur_len = 0;
        }
        for (size_t pi = 0; pi < g.size(); ++pi) {
            std::string remain = g[pi].text;
            bool need_space = false;
            while (!remain.empty()) {
                int r_wlen = display_width(remain);
                int avail = std::max(0, wrap_w - cur_len);
                if (r_wlen <= avail) {
                    RenderPiece rp = g[pi];
                    rp.text = std::move(remain);
                    rp.space_before = need_space;
                    cur.push_back(std::move(rp));
                    cur_len += r_wlen;
                    break;
                }
                if (avail == 0 && !cur.empty()) {
                    rows.push_back(std::move(cur));
                    cur.clear();
                    cur_len = 0;
                    continue;
                }
                std::string chunk = utf8_take(remain, std::max(1, avail));
                if (chunk.empty()) chunk = utf8_take(remain, 2);
                RenderPiece rp = g[pi];
                rp.text = chunk;
                rp.space_before = need_space;
                cur.push_back(std::move(rp));
                cur_len += display_width(chunk);
                remain = remain.substr(chunk.size());
                if (!remain.empty()) {
                    rows.push_back(std::move(cur));
                    cur.clear();
                    cur_len = 0;
                }
            }
        }
    }
    if (!cur.empty()) rows.push_back(std::move(cur));

    // Track the currently-singing piece across the ENTIRE line so wrapped
    // lines only underline the single leading edge of this active line.
    int currently_singing = -1;
    if (is_active) {
        for (const auto& p : all_pieces) {
            if (p.has_ts && p.start_time <= elapsed) currently_singing = p.word_idx;
        }
    }

    const char* kUnderline = "\x1b[4m";
    const std::string& eff_word_fg = !settings.lyr_active_word_color.empty()
                                         ? settings.lyr_active_word_color
                                         : settings.active_word_color;
    const std::string& eff_active_fg = !settings.lyr_active_line_color.empty()
                                           ? settings.lyr_active_line_color
                                           : settings.active_line_color;
    const std::string& eff_inactive_fg = !settings.lyr_inactive_color.empty()
                                             ? settings.lyr_inactive_color
                                             : settings.inactive_line_color;
    std::string word_ansi = ansi_for(eff_word_fg) + bg_ansi_for(settings.active_word_bg_color);
    std::string active_line_ansi = ansi_for(eff_active_fg) + bg_ansi_for(settings.active_line_bg_color);
    std::string inactive_ansi = ansi_for(eff_inactive_fg) + bg_ansi_for(settings.inactive_line_bg_color);
    bool progressive = is_active && (settings.lyrics_animation == 1 || settings.lyrics_animation == 2);

    std::vector<std::string> out;
    out.reserve(rows.size());
    for (const auto& row : rows) {
        std::string s;
        int plain_len = 0;
        for (size_t i = 0; i < row.size(); ++i) {
            const auto& rp = row[i];
            if (i > 0 && rp.space_before) {
                s += ' ';
                plain_len += 1;
            }
            int rp_w = display_width(rp.text);
            plain_len += rp_w;

            bool sung = is_active && rp.has_ts && rp.start_time <= elapsed;
            bool no_word_ts_but_active = is_active && !rp.has_ts;
            bool is_current = sung && rp.word_idx == currently_singing;

            if (is_current && settings.lyrics_animation == 2) {
                double dur = (rp.word_idx >= 0) ? word_duration_for(all_pieces, rp.word_idx) : 0.4;
                double frac = std::clamp((elapsed - rp.start_time) / dur, 0.0, 1.0);
                int revealed = static_cast<int>(frac * rp_w);
                std::string shown = utf8_take(rp.text, revealed);
                int hidden_cols = std::max(0, rp_w - display_width(shown));
                s += word_ansi + kUnderline + shown + "\x1b[0m" + std::string(hidden_cols, ' ');
            } else if (is_current) {
                s += word_ansi + kUnderline + rp.text + "\x1b[0m";
            } else if (sung) {
                s += word_ansi + rp.text + "\x1b[0m";
            } else if (progressive && rp.has_ts) {
                s += std::string(rp_w, ' ');
            } else if (no_word_ts_but_active || is_active) {
                s += active_line_ansi + rp.text + "\x1b[0m";
            } else {
                s += inactive_ansi + rp.text + "\x1b[0m";
            }
        }
        out.push_back(align_padded_ansi(s, plain_len, width, align));
    }
    return out;
}

std::string render_active_word_row(const LyricLine& line,
                                   bool has_multi_agent,
                                   double elapsed,
                                   int width,
                                   const Settings& settings) {
    if (width <= 0) return "";
    std::string word = line.full_text;
    if (!line.words.empty()) {
        size_t active_idx = 0;
        for (size_t i = 0; i < line.words.size(); ++i) {
            if (line.words[i].start_time <= elapsed) active_idx = i;
        }
        // Include sibling syllable spans joined without whitespace.
        size_t g_start = active_idx;
        while (g_start > 0 && !line.words[g_start].join_space) --g_start;
        size_t g_end = active_idx;
        while (g_end + 1 < line.words.size() && !line.words[g_end + 1].join_space) ++g_end;
        word.clear();
        for (size_t i = g_start; i <= g_end; ++i) word += line.words[i].text;
    }
    word = truncate_str(remap_glyphs(word, settings), width);
    int align = line_alignment_for(line, has_multi_agent, settings);
    const std::string& eff_word_fg = !settings.lyr_active_word_color.empty()
                                         ? settings.lyr_active_word_color
                                         : settings.active_word_color;
    std::string colored = ansi_for(eff_word_fg) +
                          bg_ansi_for(settings.active_word_bg_color) + word + "\x1b[0m";
    return align_padded_ansi(colored, display_width(word), width, align);
}

} // namespace

std::vector<int> find_active_lyric_lines(const std::vector<LyricLine>& lines,
                                         double elapsed,
                                         int& out_anchor) {
    std::vector<int> active;
    out_anchor = 0;
    if (lines.empty()) return active;

    int last_started = -1;
    const size_t n = lines.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& line = lines[i];
        if (line.start_time <= elapsed) {
            last_started = static_cast<int>(i);
            double end_t = line.end_time;
            if (!line.has_end && end_t <= line.start_time) {
                end_t = (i + 1 < n) ? lines[i + 1].start_time
                                    : std::numeric_limits<double>::infinity();
            }
            if (elapsed < end_t) {
                active.push_back(static_cast<int>(i));
            }
        }
    }

    if (!active.empty()) {
        out_anchor = active.back();
    } else if (last_started >= 0) {
        out_anchor = last_started;
    } else {
        out_anchor = 0;
    }
    return active;
}

std::vector<std::string> render_lyrics_panel(const std::vector<LyricLine>& lines,
                                             bool has_multi_agent,
                                             double elapsed,
                                             int width,
                                             int height,
                                             const Settings& settings) {
    std::vector<std::string> out(std::max(0, height), std::string(std::max(0, width), ' '));
    if (lines.empty() || width <= 0 || height <= 0) return out;

    int anchor = 0;
    std::vector<int> active = find_active_lyric_lines(lines, elapsed, anchor);

    if (settings.lyrics_animation == 4) {
        // Active word only: display every simultaneously active line's word
        // aligned to its agent's side (left / right / center).
        if (active.empty()) return out;
        int show = std::min<int>(static_cast<int>(active.size()), height);
        int start_idx = static_cast<int>(active.size()) - show;
        int start_row = std::max(0, (height - show) / 2);
        for (int i = 0; i < show; ++i) {
            out[start_row + i] = render_active_word_row(
                lines[active[start_idx + i]], has_multi_agent, elapsed, width, settings);
        }
        return out;
    }

    if (settings.lyrics_animation == 3) {
        // Active line only: render every simultaneously active line stacked
        // together, each progressing on its agent's side.
        if (active.empty()) return out;
        std::vector<std::vector<std::string>> blocks;
        int total_rows = 0;
        for (int idx : active) {
            auto wrapped =
                render_lyric_line_wrapped(lines[idx], has_multi_agent, elapsed, width, true, settings);
            total_rows += static_cast<int>(wrapped.size());
            blocks.push_back(std::move(wrapped));
        }

        if (total_rows <= height) {
            int row = std::max(0, (height - total_rows) / 2);
            for (auto& blk : blocks) {
                for (auto& r : blk) {
                    if (row < height) out[row++] = std::move(r);
                }
            }
        } else {
            // Keep at least one row per active line so overlapping agents stay visible.
            int per_line = std::max(1, height / static_cast<int>(blocks.size()));
            int row = 0;
            for (size_t bi = 0; bi < blocks.size() && row < height; ++bi) {
                int take = std::min<int>(static_cast<int>(blocks[bi].size()),
                                         (bi + 1 == blocks.size()) ? (height - row) : per_line);
                for (int k = 0; k < take && row < height; ++k) {
                    out[row++] = std::move(blocks[bi][k]);
                }
            }
        }
        return out;
    }

    // Full (0), word-by-word (1), letter-by-letter (2), and line-by-line (5)
    // scrolling context view with multi-active progression.
    std::unordered_set<int> active_set(active.begin(), active.end());
    int focus_lo = active.empty() ? anchor : active.front();
    int focus_hi = active.empty() ? anchor : active.back();

    const int context = 6;
    int lo = std::max(0, focus_lo - context);
    int hi = std::min(static_cast<int>(lines.size()) - 1, focus_hi + context);

    struct LineSpan {
        int line_idx = 0;
        int row_start = 0;
        int row_count = 0;
    };
    std::vector<std::string> flat_rows;
    std::vector<LineSpan> spans;
    spans.reserve(hi - lo + 1);

    int active_row_first = -1;
    int active_row_end = -1;
    int anchor_row_mid = 0;
    for (int li = lo; li <= hi; ++li) {
        bool is_act = active_set.count(li) > 0;
        auto wrapped =
            render_lyric_line_wrapped(lines[li], has_multi_agent, elapsed, width, is_act, settings);
        int rs = static_cast<int>(flat_rows.size());
        int rc = static_cast<int>(wrapped.size());
        spans.push_back({li, rs, rc});
        if (is_act) {
            if (active_row_first < 0) active_row_first = rs;
            active_row_end = rs + rc;
        }
        if (li == anchor) {
            anchor_row_mid = rs + rc / 2;
        }
        for (auto& r : wrapped) flat_rows.push_back(std::move(r));
    }

    if (active.size() >= 2 && active_row_first >= 0 && (active_row_end - active_row_first) > height) {
        // Overlapping active lines are farther apart than `height`: pin earlier
        // still-active line(s) at the top and center the remaining rows on the
        // most recently started active line so both agents stay visible.
        int pin_budget = std::max(1, height / 2);
        int pin_row = 0;
        int last_active = active.back();
        for (const auto& sp : spans) {
            if (sp.line_idx == last_active || !active_set.count(sp.line_idx)) continue;
            if (pin_row >= pin_budget) break;
            int take = std::min(sp.row_count, pin_budget - pin_row);
            for (int k = 0; k < take; ++k) {
                out[pin_row++] = flat_rows[sp.row_start + k];
            }
        }
        int rem_h = height - pin_row;
        int start = anchor_row_mid - rem_h / 2;
        for (int r = 0; r < rem_h; ++r) {
            int idx = start + r;
            if (idx >= 0 && idx < static_cast<int>(flat_rows.size())) {
                out[pin_row + r] = flat_rows[idx];
            }
        }
        return out;
    }

    int center_mid = (active_row_first >= 0)
                         ? (active_row_first + active_row_end - 1) / 2
                         : anchor_row_mid;
    int start = center_mid - height / 2;
    for (int row = 0; row < height; ++row) {
        int idx = start + row;
        if (idx >= 0 && idx < static_cast<int>(flat_rows.size())) {
            out[row] = flat_rows[idx];
        }
    }
    return out;
}

} // namespace muisc
