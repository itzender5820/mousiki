#pragma once
// A small, self-contained C++17 TOML reader/writer covering the subset used by
// config.toml / config.example.toml:
//   - [table] and [table.subtable] headers (file order preserved)
//   - bare, quoted, and dotted keys
//   - basic strings ("..."), literal strings ('...'), booleans, signed int64,
//     doubles, and single- or multi-line string arrays (with trailing commas
//     and inline # comments)
//   - never throws; malformed lines are skipped cleanly so a user typo in
//     config.toml cannot crash the player.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace muisc {
namespace tinytoml {

enum class Type { None, Bool, Int, Double, String, Array };

struct Value {
    Type type = Type::None;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string str;
    std::vector<Value> arr;

    static Value make_bool(bool v) {
        Value x;
        x.type = Type::Bool;
        x.b = v;
        return x;
    }
    static Value make_int(int64_t v) {
        Value x;
        x.type = Type::Int;
        x.i = v;
        return x;
    }
    static Value make_double(double v) {
        Value x;
        x.type = Type::Double;
        x.d = v;
        return x;
    }
    static Value make_str(std::string v) {
        Value x;
        x.type = Type::String;
        x.str = std::move(v);
        return x;
    }
    static Value make_arr() {
        Value x;
        x.type = Type::Array;
        return x;
    }

    bool as_bool(bool def = false) const {
        return type == Type::Bool ? b : def;
    }
    int64_t as_int(int64_t def = 0) const {
        if (type == Type::Int) return i;
        if (type == Type::Double && std::isfinite(d) &&
            d >= -9223372036854775808.0 && d < 9223372036854775808.0) {
            return static_cast<int64_t>(d);
        }
        return def;
    }
    double as_double(double def = 0.0) const {
        if (type == Type::Double) return d;
        if (type == Type::Int) return static_cast<double>(i);
        return def;
    }
    std::string as_string(const std::string& def = "") const {
        return type == Type::String ? str : def;
    }
};

struct Entry {
    std::string key;
    Value value;
};

struct Section {
    std::string name;
    std::vector<Entry> entries;

    const Value* find(const std::string& key) const {
        for (const auto& e : entries) {
            if (e.key == key) return &e.value;
        }
        return nullptr;
    }
    void set(const std::string& key, Value v) {
        for (auto& e : entries) {
            if (e.key == key) {
                e.value = std::move(v);
                return;
            }
        }
        entries.push_back({key, std::move(v)});
    }
};

struct Document {
    std::vector<Section> sections;

    Section& get_or_create(const std::string& name) {
        for (auto& s : sections) {
            if (s.name == name) return s;
        }
        sections.push_back({name, {}});
        return sections.back();
    }

    const Section* find_section(const std::string& name) const {
        for (const auto& s : sections) {
            if (s.name == name) return &s;
        }
        return nullptr;
    }

    const Value* find(const std::string& section, const std::string& key) const {
        const Section* s = find_section(section);
        return s ? s->find(key) : nullptr;
    }
};

inline std::string escape_string(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    static const char* kHex = "0123456789abcdef";
                    out += "\\u00";
                    out += kHex[(c >> 4) & 0x0F];
                    out += kHex[c & 0x0F];
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    return out;
}

inline std::string quote_string(const std::string& s) {
    return "\"" + escape_string(s) + "\"";
}

inline bool is_bare_key_char(unsigned char c) {
    return std::isalnum(c) != 0 || c == '_' || c == '-';
}

inline std::string format_key(const std::string& key) {
    if (key.empty()) return "\"\"";
    for (unsigned char c : key) {
        if (!is_bare_key_char(c)) return quote_string(key);
    }
    return key;
}

namespace detail {

inline void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

inline bool parse_hex(const std::string& s, size_t pos, size_t count, uint32_t& out) {
    if (pos + count > s.size()) return false;
    uint32_t v = 0;
    for (size_t k = 0; k < count; ++k) {
        unsigned char c = static_cast<unsigned char>(s[pos + k]);
        int h = -1;
        if (c >= '0' && c <= '9') h = c - '0';
        else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
        if (h < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(h);
    }
    out = v;
    return true;
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    Document parse() {
        Document doc;
        // Skip optional UTF-8 BOM.
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF &&
            static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            i_ = 3;
        }
        std::string cur_section;
        while (i_ < s_.size()) {
            skip_ws_and_comments();
            if (i_ >= s_.size()) break;

            if (s_[i_] == '[') {
                std::string header;
                if (parse_table_header(header)) {
                    cur_section = std::move(header);
                    doc.get_or_create(cur_section);
                } else {
                    skip_to_eol();
                }
                continue;
            }

            std::vector<std::string> key_parts;
            if (!parse_key_path(key_parts) || key_parts.empty()) {
                skip_to_eol();
                continue;
            }
            skip_hspace();
            if (i_ >= s_.size() || s_[i_] != '=') {
                skip_to_eol();
                continue;
            }
            ++i_;
            skip_hspace();

            Value val;
            if (!parse_value(val)) {
                skip_to_eol();
                continue;
            }
            skip_hspace();
            if (i_ < s_.size() && s_[i_] != '\n' && s_[i_] != '\r' && s_[i_] != '#') {
                skip_to_eol();
                continue;
            }

            std::string section = cur_section;
            std::string leaf = key_parts.back();
            for (size_t k = 0; k + 1 < key_parts.size(); ++k) {
                if (!section.empty()) section += '.';
                section += key_parts[k];
            }
            doc.get_or_create(section).set(leaf, std::move(val));
            skip_to_eol();
        }
        return doc;
    }

private:
    const std::string& s_;
    size_t i_ = 0;

    void skip_hspace() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t')) ++i_;
    }

    void skip_to_eol() {
        while (i_ < s_.size() && s_[i_] != '\n') ++i_;
        if (i_ < s_.size() && s_[i_] == '\n') ++i_;
    }

    void skip_ws_and_comments() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++i_;
            } else if (c == '#') {
                skip_to_eol();
            } else {
                break;
            }
        }
    }

    bool parse_basic_string(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\n' || c == '\r') return false;
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                char e = s_[i_++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex(s_, i_, 4, cp)) return false;
                        i_ += 4;
                        append_utf8(out, cp);
                        break;
                    }
                    case 'U': {
                        uint32_t cp = 0;
                        if (!parse_hex(s_, i_, 8, cp)) return false;
                        i_ += 8;
                        append_utf8(out, cp);
                        break;
                    }
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        return false;
    }

    bool parse_literal_string(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '\'') return false;
        ++i_;
        size_t start = i_;
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == '\'') {
                out = s_.substr(start, i_ - start);
                ++i_;
                return true;
            }
            if (c == '\n' || c == '\r') return false;
            ++i_;
        }
        return false;
    }

    bool parse_single_key(std::string& out) {
        skip_hspace();
        if (i_ >= s_.size()) return false;
        if (s_[i_] == '"') return parse_basic_string(out);
        if (s_[i_] == '\'') return parse_literal_string(out);
        size_t start = i_;
        while (i_ < s_.size() && is_bare_key_char(static_cast<unsigned char>(s_[i_]))) ++i_;
        if (i_ == start) return false;
        out = s_.substr(start, i_ - start);
        return true;
    }

    bool parse_key_path(std::vector<std::string>& parts) {
        parts.clear();
        while (true) {
            std::string k;
            if (!parse_single_key(k)) return false;
            parts.push_back(std::move(k));
            skip_hspace();
            if (i_ < s_.size() && s_[i_] == '.') {
                ++i_;
                continue;
            }
            return true;
        }
    }

    bool parse_table_header(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '[') return false;
        ++i_;
        bool is_array_table = (i_ < s_.size() && s_[i_] == '[');
        if (is_array_table) ++i_;
        std::vector<std::string> parts;
        if (!parse_key_path(parts) || parts.empty()) return false;
        skip_hspace();
        if (i_ >= s_.size() || s_[i_] != ']') return false;
        ++i_;
        if (is_array_table) {
            if (i_ >= s_.size() || s_[i_] != ']') return false;
            ++i_;
        }
        out.clear();
        for (size_t k = 0; k < parts.size(); ++k) {
            if (k > 0) out += '.';
            out += parts[k];
        }
        skip_to_eol();
        return true;
    }

    bool parse_array(Value& out) {
        if (i_ >= s_.size() || s_[i_] != '[') return false;
        ++i_;
        out = Value::make_arr();
        while (i_ < s_.size()) {
            skip_ws_and_comments();
            if (i_ >= s_.size()) return false;
            if (s_[i_] == ']') {
                ++i_;
                return true;
            }
            Value item;
            if (!parse_value(item)) return false;
            out.arr.push_back(std::move(item));
            skip_ws_and_comments();
            if (i_ >= s_.size()) return false;
            if (s_[i_] == ',') {
                ++i_;
                continue;
            }
            if (s_[i_] == ']') {
                ++i_;
                return true;
            }
            return false;
        }
        return false;
    }

    bool parse_number(Value& out) {
        size_t start = i_;
        if (s_[i_] == '+' || s_[i_] == '-') ++i_;
        bool is_float = false;
        size_t digits = 0;
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (std::isdigit(static_cast<unsigned char>(c))) {
                ++digits;
                ++i_;
            } else if (c == '_') {
                ++i_;
            } else if (c == '.' && !is_float) {
                is_float = true;
                ++i_;
            } else if (c == 'e' || c == 'E') {
                is_float = true;
                ++i_;
                if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            } else {
                break;
            }
        }
        if (digits == 0) return false;
        // Require a valid value terminator after optional horizontal whitespace
        // so trailing junk such as `123abc` is rejected cleanly.
        size_t after = i_;
        while (after < s_.size() && (s_[after] == ' ' || s_[after] == '\t')) ++after;
        if (after < s_.size()) {
            char term = s_[after];
            if (term != '\n' && term != '\r' && term != '#' &&
                term != ',' && term != ']' && term != '}') {
                return false;
            }
        }
        std::string clean;
        clean.reserve(i_ - start);
        for (size_t k = start; k < i_; ++k) {
            if (s_[k] != '_') clean += s_[k];
        }
        try {
            if (is_float) {
                size_t consumed = 0;
                double v = std::stod(clean, &consumed);
                if (consumed != clean.size()) return false;
                out = Value::make_double(v);
            } else {
                size_t consumed = 0;
                int64_t v = std::stoll(clean, &consumed);
                if (consumed != clean.size()) return false;
                out = Value::make_int(v);
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    bool parse_value(Value& out) {
        skip_hspace();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '"') {
            std::string str;
            if (!parse_basic_string(str)) return false;
            out = Value::make_str(std::move(str));
            return true;
        }
        if (c == '\'') {
            std::string str;
            if (!parse_literal_string(str)) return false;
            out = Value::make_str(std::move(str));
            return true;
        }
        if (c == '[') return parse_array(out);
        if (s_.compare(i_, 4, "true") == 0 &&
            (i_ + 4 >= s_.size() || !is_bare_key_char(static_cast<unsigned char>(s_[i_ + 4])))) {
            i_ += 4;
            out = Value::make_bool(true);
            return true;
        }
        if (s_.compare(i_, 5, "false") == 0 &&
            (i_ + 5 >= s_.size() || !is_bare_key_char(static_cast<unsigned char>(s_[i_ + 5])))) {
            i_ += 5;
            out = Value::make_bool(false);
            return true;
        }
        if (c == '+' || c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parse_number(out);
        }
        return false;
    }
};

} // namespace detail

inline Document parse(const std::string& text) {
    detail::Parser p(text);
    return p.parse();
}

} // namespace tinytoml
} // namespace muisc
