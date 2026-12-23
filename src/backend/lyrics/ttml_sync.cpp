#include "ttml_sync.h"
#include "common/text_sanitizer/text_sanitizer.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>

namespace muisc {

namespace {

std::string trim_copy(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string collapse_ws(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool prev_ws = false;
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            if (!out.empty()) prev_ws = true;
        } else {
            if (prev_ws) {
                out += ' ';
                prev_ws = false;
            }
            out += static_cast<char>(c);
        }
    }
    return out;
}

bool has_any_non_ws(const std::string& s) {
    for (unsigned char c : s) {
        if (!std::isspace(c)) return true;
    }
    return false;
}

std::string to_lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string xml_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            size_t semi = s.find(';', i);
            if (semi != std::string::npos && semi - i <= 10) {
                std::string ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") {
                    out += '&';
                    i = semi;
                    continue;
                }
                if (ent == "lt") {
                    out += '<';
                    i = semi;
                    continue;
                }
                if (ent == "gt") {
                    out += '>';
                    i = semi;
                    continue;
                }
                if (ent == "quot") {
                    out += '"';
                    i = semi;
                    continue;
                }
                if (ent == "apos") {
                    out += '\'';
                    i = semi;
                    continue;
                }
                if (!ent.empty() && ent[0] == '#') {
                    try {
                        uint32_t cp =
                            (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                                ? static_cast<uint32_t>(std::stoul(ent.substr(2), nullptr, 16))
                                : static_cast<uint32_t>(std::stoul(ent.substr(1)));
                        append_utf8(out, cp);
                        i = semi;
                        continue;
                    } catch (...) {
                    }
                }
            }
        }
        out += s[i];
    }
    return out;
}

std::string local_tag_name(const std::string& raw) {
    size_t i = 0;
    while (i < raw.size() && (std::isspace(static_cast<unsigned char>(raw[i])) || raw[i] == '/'))
        ++i;
    size_t start = i;
    while (i < raw.size() && !std::isspace(static_cast<unsigned char>(raw[i])) && raw[i] != '/')
        ++i;
    std::string name = raw.substr(start, i - start);
    size_t colon = name.find(':');
    return colon != std::string::npos ? name.substr(colon + 1) : name;
}

// Extracts an attribute by exact name or local name (matching e.g. "ttm:agent"
// or "agent"), allowing optional whitespace around '=' and single/double quotes.
bool xml_get_attr(const std::string& tag_body, const std::string& local_name, std::string& out) {
    size_t i = 0;
    const size_t n = tag_body.size();
    // Skip tag name first so tag name itself cannot match an attribute name.
    while (i < n && std::isspace(static_cast<unsigned char>(tag_body[i]))) ++i;
    while (i < n && !std::isspace(static_cast<unsigned char>(tag_body[i])) && tag_body[i] != '/')
        ++i;

    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(tag_body[i]))) ++i;
        if (i >= n || tag_body[i] == '/') break;

        size_t name_start = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(tag_body[i])) &&
               tag_body[i] != '=' && tag_body[i] != '/') {
            ++i;
        }
        std::string full_name = tag_body.substr(name_start, i - name_start);

        while (i < n && std::isspace(static_cast<unsigned char>(tag_body[i]))) ++i;
        if (i >= n || tag_body[i] != '=') continue;
        ++i;
        while (i < n && std::isspace(static_cast<unsigned char>(tag_body[i]))) ++i;
        if (i >= n) break;

        char quote = tag_body[i];
        if (quote != '"' && quote != '\'') {
            while (i < n && !std::isspace(static_cast<unsigned char>(tag_body[i]))) ++i;
            continue;
        }
        ++i;
        size_t val_start = i;
        while (i < n && tag_body[i] != quote) ++i;
        std::string raw_val = tag_body.substr(val_start, i - val_start);
        if (i < n && tag_body[i] == quote) ++i;

        size_t colon = full_name.find(':');
        std::string attr_local =
            (colon != std::string::npos) ? full_name.substr(colon + 1) : full_name;
        if (full_name == local_name || attr_local == local_name) {
            out = xml_unescape(raw_val);
            return true;
        }
    }
    return false;
}

bool parse_end_or_dur(const std::string& body, double begin_sec, double& out_end, bool& out_has) {
    std::string attr;
    double val = 0.0;
    if (xml_get_attr(body, "end", attr) && parse_ttml_time(attr, val) && val > begin_sec) {
        out_end = val;
        out_has = true;
        return true;
    }
    if (xml_get_attr(body, "dur", attr) && parse_ttml_time(attr, val) && val > 0.0) {
        out_end = begin_sec + val;
        out_has = true;
        return true;
    }
    return false;
}

struct LineBuilder {
    LyricLine line;
    bool pending_space = false;
    std::string plain_text;
    std::string pending_prefix;
    std::string pending_suffix;
};

struct WordSpan {
    double begin_sec = 0.0;
    double end_sec = 0.0;
    bool has_end = false;
    std::string text;
};

void emit_word(LineBuilder& lb, const WordSpan& ws) {
    if (ws.text.empty()) return;
    bool lead_ws = std::isspace(static_cast<unsigned char>(ws.text.front())) != 0;
    bool trail_ws = std::isspace(static_cast<unsigned char>(ws.text.back())) != 0;
    std::string cleaned = collapse_ws(trim_copy(ws.text));
    if (cleaned.empty()) {
        lb.pending_space = true;
        return;
    }
    if (!lb.pending_prefix.empty()) {
        cleaned = lb.pending_prefix + cleaned;
        lb.pending_prefix.clear();
    }
    LyricWord w;
    w.start_time = ws.begin_sec;
    w.end_time = ws.end_sec;
    w.has_end = ws.has_end && ws.end_sec > ws.begin_sec;
    w.text = std::move(cleaned);
    w.join_space = !lb.line.words.empty() && (lb.pending_space || lead_ws);
    lb.line.words.push_back(std::move(w));
    lb.pending_space = trail_ws;
}

void finalize_line(LineBuilder& lb, std::vector<LyricLine>& out,
                   double fallback_start = 0.0, double fallback_end = 0.0,
                   bool fallback_has_end = false, bool has_own_begin = true) {
    if (!lb.pending_suffix.empty() && !lb.line.words.empty()) {
        lb.line.words.back().text += lb.pending_suffix;
        lb.pending_suffix.clear();
    }

    if (!lb.line.words.empty()) {
        if (!has_own_begin) lb.line.start_time = lb.line.words.front().start_time;
        std::string full;
        for (size_t i = 0; i < lb.line.words.size(); ++i) {
            if (i > 0 && lb.line.words[i].join_space) full += ' ';
            full += lb.line.words[i].text;
        }
        lb.line.full_text = full;

        // Fill missing word end times from the next word or the line end.
        for (size_t i = 0; i < lb.line.words.size(); ++i) {
            auto& w = lb.line.words[i];
            if (!w.has_end) {
                if (i + 1 < lb.line.words.size() &&
                    lb.line.words[i + 1].start_time > w.start_time) {
                    w.end_time = lb.line.words[i + 1].start_time;
                    w.has_end = true;
                } else if (lb.line.has_end && lb.line.end_time > w.start_time) {
                    w.end_time = lb.line.end_time;
                    w.has_end = true;
                }
            }
        }
        if (!lb.line.has_end) {
            const auto& last_w = lb.line.words.back();
            if (last_w.has_end && last_w.end_time > lb.line.start_time) {
                lb.line.end_time = last_w.end_time;
                lb.line.has_end = true;
            }
        }
    } else {
        if (!has_own_begin) lb.line.start_time = fallback_start;
        lb.line.full_text = collapse_ws(trim_copy(lb.plain_text));
    }

    if (!lb.line.has_end && fallback_has_end && fallback_end > lb.line.start_time) {
        lb.line.end_time = fallback_end;
        lb.line.has_end = true;
    }

    if (!lb.line.full_text.empty()) {
        out.push_back(std::move(lb.line));
    }
}

void assign_agents_and_implicit_ends(ParsedLyrics& parsed,
                                     const std::vector<LyricAgent>& declared_agents) {
    // Preserve declaration order for declared agents used by lyric lines,
    // followed by undeclared agent IDs in first-appearance order.
    std::unordered_map<std::string, LyricAgent> declared_map;
    for (const auto& a : declared_agents) {
        if (!a.id.empty() && !declared_map.count(a.id)) declared_map[a.id] = a;
    }

    std::unordered_map<std::string, bool> used;
    std::vector<std::string> appear_order;
    for (const auto& line : parsed.lines) {
        if (!line.agent_id.empty() && !used[line.agent_id]) {
            used[line.agent_id] = true;
            appear_order.push_back(line.agent_id);
        }
    }

    std::vector<std::string> ordered_ids;
    std::unordered_map<std::string, int> id_to_index;
    for (const auto& a : declared_agents) {
        if (!a.id.empty() && used.count(a.id) && !id_to_index.count(a.id)) {
            int idx = static_cast<int>(ordered_ids.size());
            ordered_ids.push_back(a.id);
            id_to_index[a.id] = idx;
        }
    }
    for (const auto& id : appear_order) {
        if (!id_to_index.count(id)) {
            int idx = static_cast<int>(ordered_ids.size());
            ordered_ids.push_back(id);
            id_to_index[id] = idx;
        }
    }

    for (size_t i = 0; i < ordered_ids.size(); ++i) {
        const std::string& id = ordered_ids[i];
        auto it = declared_map.find(id);
        LyricAgent a = (it != declared_map.end()) ? it->second : LyricAgent{};
        a.id = id;
        a.index = static_cast<int>(i);
        parsed.agents.push_back(std::move(a));
    }
    parsed.has_multi_agent = parsed.agents.size() >= 2;

    for (auto& line : parsed.lines) {
        if (!line.agent_id.empty()) {
            line.agent_index = id_to_index[line.agent_id];
        } else if (parsed.has_multi_agent) {
            // Untagged lines in a multi-agent track sit centered (index 2).
            line.agent_index = 2;
        } else {
            line.agent_index = 0;
        }
    }

    // Fill missing end times without extending lines across unrelated agents or
    // long instrumental gaps.
    const size_t n = parsed.lines.size();
    for (size_t i = 0; i < n; ++i) {
        auto& line = parsed.lines[i];
        if (line.has_end && line.end_time > line.start_time) continue;

        double next_start = std::numeric_limits<double>::infinity();
        for (size_t j = i + 1; j < n; ++j) {
            if (parsed.lines[j].start_time <= line.start_time) continue;
            if (!parsed.has_multi_agent || parsed.lines[j].agent_id == line.agent_id) {
                next_start = parsed.lines[j].start_time;
                break;
            }
        }

        if (!parsed.has_multi_agent) {
            line.end_time = next_start;
            line.has_end = false;
        } else {
            double fallback_dur = 6.0;
            if (!line.words.empty()) {
                fallback_dur = std::max(1.5, (line.words.back().start_time - line.start_time) + 1.0);
            }
            line.end_time = std::min(next_start, line.start_time + fallback_dur);
            line.has_end = false;
        }
    }
}

bool parse_strict_unsigned_double(const std::string& s, double& out) {
    if (s.empty()) return false;
    bool has_digit = false;
    bool has_dot = false;
    for (unsigned char c : s) {
        if (std::isdigit(c)) {
            has_digit = true;
        } else if (c == '.' && !has_dot) {
            has_dot = true;
        } else {
            return false; // rejects '-', '+', whitespace, 'NaN', 'inf', trailing junk
        }
    }
    if (!has_digit) return false;
    try {
        size_t consumed = 0;
        double v = std::stod(s, &consumed);
        if (consumed != s.size() || !std::isfinite(v) || v < 0.0) return false;
        out = v;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

bool is_ttml_content(const std::string& content) {
    size_t i = 0;
    const size_t n = content.size();
    // Skip UTF-8 BOM if present.
    if (n >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        i = 3;
    }
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(content[i]))) ++i;
        if (i >= n || content[i] != '<') return false;
        if (content.compare(i, 4, "<!--") == 0) {
            size_t end = content.find("-->", i + 4);
            if (end == std::string::npos) return false;
            i = end + 3;
            continue;
        }
        if (i + 1 < n && content[i + 1] == '?') {
            size_t end = content.find("?>", i + 2);
            if (end == std::string::npos) return false;
            i = end + 2;
            continue;
        }
        size_t gt = content.find('>', i + 1);
        if (gt == std::string::npos) return false;
        std::string name = local_tag_name(content.substr(i + 1, gt - i - 1));
        return name == "tt";
    }
    return false;
}

bool parse_ttml_time(const std::string& value, double& out_sec) {
    std::string t = trim_copy(value);
    if (t.empty() || t[0] == '-' || t[0] == '+') return false;

    // Offset time expressions (TTML 1/2): "12.5s", "450ms", "1.5m", "0.5h".
    if (t.find(':') == std::string::npos && std::isalpha(static_cast<unsigned char>(t.back()))) {
        double mult = 0.0;
        std::string num;
        if (t.size() > 2 && t.compare(t.size() - 2, 2, "ms") == 0) {
            mult = 0.001;
            num = t.substr(0, t.size() - 2);
        } else {
            char u = static_cast<char>(std::tolower(static_cast<unsigned char>(t.back())));
            if (u == 's') mult = 1.0;
            else if (u == 'm') mult = 60.0;
            else if (u == 'h') mult = 3600.0;
            else return false;
            num = t.substr(0, t.size() - 1);
        }
        double base = 0.0;
        if (!parse_strict_unsigned_double(num, base)) return false;
        double v = base * mult;
        if (!std::isfinite(v) || v < 0.0) return false;
        out_sec = v;
        return true;
    }

    std::vector<std::string> parts;
    std::string cur;
    for (char c : t) {
        if (c == ':') {
            parts.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    parts.push_back(cur);

    if (parts.size() < 1 || parts.size() > 3) return false;
    double parsed[3] = {0.0, 0.0, 0.0};
    for (size_t idx = 0; idx < parts.size(); ++idx) {
        if (!parse_strict_unsigned_double(parts[idx], parsed[idx])) return false;
    }

    double sec = 0.0;
    if (parts.size() == 3) {
        sec = parsed[0] * 3600.0 + parsed[1] * 60.0 + parsed[2];
    } else if (parts.size() == 2) {
        sec = parsed[0] * 60.0 + parsed[1];
    } else {
        sec = parsed[0];
    }
    if (!std::isfinite(sec) || sec < 0.0) return false;
    out_sec = sec;
    return true;
}

ParsedLyrics parse_ttml_lyrics(const std::string& raw_ttml) {
    ParsedLyrics parsed;
    std::string ttml = sanitize_lyric_text(raw_ttml);
    size_t i = 0;
    const size_t n = ttml.size();

    std::vector<LyricAgent> declared_agents;
    bool in_agent = false;
    bool in_agent_name = false;
    LyricAgent current_agent;

    std::vector<std::string> div_agent_stack;

    bool in_p = false;
    LineBuilder p_builder;

    bool in_bg = false;
    int bg_span_depth = 0;
    bool bg_has_own_begin = false;
    LineBuilder bg_builder;

    int skip_depth = 0; // depth inside x-translation / x-roman spans

    bool in_word = false;
    int word_span_depth = 0;
    WordSpan current_word;

    auto active_builder = [&]() -> LineBuilder* {
        if (in_bg) return &bg_builder;
        if (in_p) return &p_builder;
        return nullptr;
    };

    auto handle_text = [&](const std::string& chunk) {
        if (chunk.empty() || skip_depth > 0) return;
        if (in_agent_name) {
            current_agent.name += chunk;
            return;
        }
        if (in_word) {
            current_word.text += chunk;
            return;
        }
        LineBuilder* lb = active_builder();
        if (!lb) return;
        if (!has_any_non_ws(chunk)) {
            if (!lb->line.words.empty() || !lb->plain_text.empty()) {
                lb->pending_space = true;
            }
            if (!lb->plain_text.empty()) lb->plain_text += ' ';
            return;
        }
        lb->plain_text += chunk;
        if (in_bg) {
            std::string trimmed = trim_copy(chunk);
            if (trimmed == "(" && lb->line.words.empty()) {
                lb->pending_prefix += "(";
            } else if (trimmed == ")" && !lb->line.words.empty()) {
                lb->pending_suffix += ")";
            }
        }
    };

    while (i < n) {
        size_t lt = ttml.find('<', i);
        if (lt == std::string::npos) {
            handle_text(xml_unescape(ttml.substr(i)));
            break;
        }
        if (lt > i) {
            handle_text(xml_unescape(ttml.substr(i, lt - i)));
        }

        if (ttml.compare(lt, 4, "<!--") == 0) {
            size_t end = ttml.find("-->", lt + 4);
            if (end == std::string::npos) break;
            i = end + 3;
            continue;
        }
        if (ttml.compare(lt, 9, "<![CDATA[") == 0) {
            size_t end = ttml.find("]]>", lt + 9);
            if (end == std::string::npos) break;
            handle_text(ttml.substr(lt + 9, end - (lt + 9)));
            i = end + 3;
            continue;
        }

        size_t gt = ttml.find('>', lt);
        if (gt == std::string::npos) break;
        std::string tag_content = ttml.substr(lt + 1, gt - lt - 1);
        i = gt + 1;

        if (tag_content.empty() || tag_content[0] == '?' || tag_content[0] == '!') continue;

        bool is_close = tag_content[0] == '/';
        bool self_close = !tag_content.empty() && tag_content.back() == '/';
        std::string body = is_close ? tag_content.substr(1) : tag_content;
        if (self_close && !body.empty() && body.back() == '/') body.pop_back();
        std::string name = to_lower_copy(local_tag_name(body));

        if (!is_close) {
            if (skip_depth > 0) {
                if (name == "span" && !self_close) ++skip_depth;
                continue;
            }

            if (name == "agent") {
                current_agent = LyricAgent{};
                xml_get_attr(body, "id", current_agent.id);
                xml_get_attr(body, "type", current_agent.type);
                current_agent.id = trim_copy(current_agent.id);
                if (self_close) {
                    if (!current_agent.id.empty()) declared_agents.push_back(current_agent);
                } else {
                    in_agent = true;
                }
                continue;
            }
            if (in_agent && name == "name") {
                if (!self_close) in_agent_name = true;
                continue;
            }

            if (name == "div") {
                std::string ag;
                if (!xml_get_attr(body, "agent", ag)) {
                    ag = div_agent_stack.empty() ? "" : div_agent_stack.back();
                } else {
                    ag = trim_copy(ag);
                }
                if (!self_close) div_agent_stack.push_back(ag);
                continue;
            }

            if (name == "p") {
                std::string begin_attr;
                double sec = 0.0;
                if (xml_get_attr(body, "begin", begin_attr) && parse_ttml_time(begin_attr, sec)) {
                    if (in_p) {
                        if (in_word) {
                            emit_word(*active_builder(), current_word);
                            in_word = false;
                            word_span_depth = 0;
                        }
                        if (in_bg) {
                            finalize_line(bg_builder, parsed.lines, p_builder.line.start_time,
                                          p_builder.line.end_time, p_builder.line.has_end,
                                          bg_has_own_begin);
                            in_bg = false;
                            bg_span_depth = 0;
                        }
                        finalize_line(p_builder, parsed.lines);
                    }
                    p_builder = LineBuilder{};
                    p_builder.line.start_time = sec;
                    parse_end_or_dur(body, sec, p_builder.line.end_time, p_builder.line.has_end);
                    std::string ag;
                    if (xml_get_attr(body, "agent", ag)) {
                        p_builder.line.agent_id = trim_copy(ag);
                    } else if (!div_agent_stack.empty()) {
                        p_builder.line.agent_id = div_agent_stack.back();
                    }
                    in_p = !self_close;
                    if (self_close) finalize_line(p_builder, parsed.lines);
                }
                continue;
            }

            if (name == "br" && in_p) {
                if (LineBuilder* lb = active_builder()) {
                    lb->pending_space = true;
                    if (!lb->plain_text.empty()) lb->plain_text += ' ';
                }
                continue;
            }

            if (name == "span" && in_p) {
                std::string role;
                if (xml_get_attr(body, "role", role)) {
                    std::string role_l = to_lower_copy(trim_copy(role));
                    if (role_l == "x-translation" || role_l == "x-roman") {
                        if (!self_close) skip_depth = 1;
                        continue;
                    }
                    if (role_l == "x-bg" && !in_bg) {
                        if (in_word) {
                            emit_word(p_builder, current_word);
                            in_word = false;
                            word_span_depth = 0;
                        }
                        bg_builder = LineBuilder{};
                        bg_builder.line.is_background = true;
                        std::string ag;
                        if (xml_get_attr(body, "agent", ag)) {
                            bg_builder.line.agent_id = trim_copy(ag);
                        } else {
                            bg_builder.line.agent_id = p_builder.line.agent_id;
                        }
                        std::string begin_attr;
                        double sec = 0.0;
                        if (xml_get_attr(body, "begin", begin_attr) &&
                            parse_ttml_time(begin_attr, sec)) {
                            bg_has_own_begin = true;
                            bg_builder.line.start_time = sec;
                            parse_end_or_dur(body, sec, bg_builder.line.end_time,
                                             bg_builder.line.has_end);
                        } else {
                            bg_has_own_begin = false;
                            bg_builder.line.start_time = p_builder.line.start_time;
                        }
                        if (!self_close) {
                            in_bg = true;
                            bg_span_depth = 1;
                        } else {
                            finalize_line(bg_builder, parsed.lines, p_builder.line.start_time,
                                          p_builder.line.end_time, p_builder.line.has_end,
                                          bg_has_own_begin);
                        }
                        continue;
                    }
                }

                if (in_word) {
                    if (!self_close) {
                        ++word_span_depth;
                        if (in_bg) ++bg_span_depth;
                    }
                    continue;
                }
                if (in_bg && !self_close) ++bg_span_depth;

                std::string begin_attr;
                double sec = 0.0;
                if (xml_get_attr(body, "begin", begin_attr) && parse_ttml_time(begin_attr, sec)) {
                    current_word = WordSpan{};
                    current_word.begin_sec = sec;
                    parse_end_or_dur(body, sec, current_word.end_sec, current_word.has_end);
                    if (!self_close) {
                        in_word = true;
                        word_span_depth = 1;
                    }
                }
            }
        } else {
            if (skip_depth > 0) {
                if (name == "span") --skip_depth;
                continue;
            }
            if (name == "name" && in_agent_name) {
                in_agent_name = false;
                current_agent.name = collapse_ws(trim_copy(current_agent.name));
                continue;
            }
            if (name == "agent" && in_agent) {
                in_agent = false;
                in_agent_name = false;
                if (!current_agent.id.empty()) declared_agents.push_back(current_agent);
                continue;
            }
            if (name == "div") {
                if (!div_agent_stack.empty()) div_agent_stack.pop_back();
                continue;
            }
            if (name == "span" && in_p) {
                if (in_word) {
                    if (--word_span_depth == 0) {
                        in_word = false;
                        emit_word(*active_builder(), current_word);
                    }
                }
                if (in_bg) {
                    if (--bg_span_depth == 0) {
                        in_bg = false;
                        finalize_line(bg_builder, parsed.lines, p_builder.line.start_time,
                                      p_builder.line.end_time, p_builder.line.has_end,
                                      bg_has_own_begin);
                    }
                }
                continue;
            }
            if (name == "p" && in_p) {
                if (in_word) {
                    emit_word(*active_builder(), current_word);
                    in_word = false;
                    word_span_depth = 0;
                }
                if (in_bg) {
                    finalize_line(bg_builder, parsed.lines, p_builder.line.start_time,
                                  p_builder.line.end_time, p_builder.line.has_end,
                                  bg_has_own_begin);
                    in_bg = false;
                    bg_span_depth = 0;
                }
                finalize_line(p_builder, parsed.lines);
                in_p = false;
            }
        }
    }

    if (in_word && active_builder()) {
        emit_word(*active_builder(), current_word);
    }
    if (in_bg) {
        finalize_line(bg_builder, parsed.lines, p_builder.line.start_time, p_builder.line.end_time,
                      p_builder.line.has_end, bg_has_own_begin);
    }
    if (in_p) {
        finalize_line(p_builder, parsed.lines);
    }

    std::stable_sort(parsed.lines.begin(), parsed.lines.end(),
                     [](const LyricLine& a, const LyricLine& b) {
                         if (a.start_time != b.start_time) return a.start_time < b.start_time;
                         return a.is_background < b.is_background;
                     });

    assign_agents_and_implicit_ends(parsed, declared_agents);
    return parsed;
}

} // namespace muisc
