// Modified by Salman Basheer M S, 2026: native Windows support.
#include "quickstart_cache.h"
#include "common/error_codes.h"
#include "common/xdg_paths.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>

namespace muisc {

namespace {

std::mutex g_qs_err_mutex;
std::string g_qs_last_err;

void set_qs_err(ErrorCode code, const std::string& detail = "") {
    std::lock_guard<std::mutex> lk(g_qs_err_mutex);
    g_qs_last_err = format_error(code, detail);
}

void clear_qs_err() {
    std::lock_guard<std::mutex> lk(g_qs_err_mutex);
    g_qs_last_err.clear();
}

constexpr const char* kMagicHeader = "MSK-QS-1";
constexpr char kClipMagic[8] = {'M', 'S', 'K', 'Q', 'S', 'P', 'C', '1'};
constexpr uint32_t kMaxClipStringLen = 4096;
constexpr uint64_t kMaxClipSamples = 48000ULL * 30ULL;

template <typename T>
void write_pod(std::ostream& out, const T& val) {
    out.write(reinterpret_cast<const char*>(&val), sizeof(T));
}

template <typename T>
bool read_pod(std::istream& in, T& val) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&val), sizeof(T)));
}

void write_str(std::ostream& out, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxClipStringLen));
    write_pod(out, len);
    if (len > 0) {
        out.write(s.data(), static_cast<std::streamsize>(len));
    }
}

bool read_str(std::istream& in, std::string& s) {
    uint32_t len = 0;
    if (!read_pod(in, len) || len > kMaxClipStringLen) {
        return false;
    }
    s.resize(len);
    if (len == 0) {
        return true;
    }
    return static_cast<bool>(in.read(&s[0], static_cast<std::streamsize>(len)));
}

std::string escape_field(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '\\':
                out += "\\\\";
                break;
            case '\t':
                out += "\\t";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            default:
                out += c;
                break;
        }
    }
    return out;
}

std::string unescape_field(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char n = s[i + 1];
            if (n == 't') {
                out += '\t';
                ++i;
                continue;
            }
            if (n == 'n') {
                out += '\n';
                ++i;
                continue;
            }
            if (n == 'r') {
                out += '\r';
                ++i;
                continue;
            }
            if (n == '\\') {
                out += '\\';
                ++i;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

bool parse_strict_nonneg_double(const std::string& s, double& out) {
    if (s.empty() || std::isspace(static_cast<unsigned char>(s[0])) || s[0] == '-' || s[0] == '+') {
        return false;
    }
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

bool parse_strict_u64(const std::string& s, uint64_t& out) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!std::isdigit(c)) return false;
    }
    try {
        size_t consumed = 0;
        unsigned long long v = std::stoull(s, &consumed);
        if (consumed != s.size()) return false;
        out = static_cast<uint64_t>(v);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_strict_i64(const std::string& s, int64_t& out) {
    if (s.empty() || std::isspace(static_cast<unsigned char>(s[0]))) return false;
    size_t idx = (s[0] == '-' || s[0] == '+') ? 1 : 0;
    if (idx == s.size()) return false;
    for (size_t i = idx; i < s.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    try {
        size_t consumed = 0;
        long long v = std::stoll(s, &consumed);
        if (consumed != s.size()) return false;
        out = static_cast<int64_t>(v);
        return true;
    } catch (...) {
        return false;
    }
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        size_t pos = line.find('\t', start);
        if (pos == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

} // namespace

std::string last_quickstart_error() {
    std::lock_guard<std::mutex> lk(g_qs_err_mutex);
    return g_qs_last_err;
}

fs::path quickstart_cache_path() {
    return xdg_cache_dir() / "quickstart" / "data.cache";
}

bool stat_file_sig(const fs::path& path, uint64_t& size_out, int64_t& mtime_out) {
    struct stat st{};
    if (::stat(path.string().c_str(), &st) != 0) {
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        return false;
    }
    size_out = static_cast<uint64_t>(st.st_size);
    mtime_out = static_cast<int64_t>(st.st_mtime);
    return true;
}

bool load_quickstart_cache(std::vector<QuickstartEntry>& out) {
    out.clear();
    fs::path p = quickstart_cache_path();
    std::error_code ec;
    if (!fs::exists(p, ec)) {
        return false;
    }

    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    std::string line;
    if (!std::getline(in, line)) {
        return false;
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    if (line != kMagicHeader) {
        return false;
    }

    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        auto fields = split_tabs(line);
        if (fields.size() < 7) {
            continue;
        }

        QuickstartEntry e;
        e.path = unescape_field(fields[0]);
        e.title = unescape_field(fields[1]);
        e.folder = unescape_field(fields[2]);
        e.artist = unescape_field(fields[3]);
        if (e.path.empty()) {
            continue;
        }

        if (!parse_strict_nonneg_double(fields[4], e.duration_sec) ||
            !parse_strict_u64(fields[5], e.file_size) ||
            !parse_strict_i64(fields[6], e.mtime_sec)) {
            continue;
        }

        out.push_back(std::move(e));
    }

    return true;
}

bool save_quickstart_cache(const std::vector<QuickstartEntry>& entries) {
    clear_qs_err();
    fs::path p = quickstart_cache_path();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    if (ec) {
        set_qs_err(ErrorCode::FIL100, "cannot create quickstart cache directory: " + ec.message());
        return false;
    }

    std::ostringstream oss;
    oss << kMagicHeader << "\n";
    for (const auto& e : entries) {
        if (e.path.empty()) {
            continue;
        }
        oss << escape_field(e.path) << "\t"
            << escape_field(e.title) << "\t"
            << escape_field(e.folder) << "\t"
            << escape_field(e.artist) << "\t"
            << e.duration_sec << "\t"
            << e.file_size << "\t"
            << e.mtime_sec << "\n";
    }

    const std::string payload = oss.str();
    fs::path tmp = p;
    tmp += ".tmp";

    std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
    if (!out.is_open()) {
        set_qs_err(ErrorCode::FIL100, "cannot write quickstart cache file");
        return false;
    }
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    out.close();
    if (!out) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        set_qs_err(ErrorCode::FIL101, "failed flushing quickstart cache file");
        return false;
    }

    ec.clear();
    fs::rename(tmp, p, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        // Cross-device or rename failure — fall back to direct write.
        std::ofstream direct(p, std::ios::trunc | std::ios::binary);
        if (!direct.is_open()) {
            return false;
        }
        direct.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        direct.close();
        if (!direct) {
            return false;
        }
    }

    return true;
}

fs::path quickstart_clip_path() {
    return xdg_cache_dir() / "quickstart" / "resume_clip.bin";
}

bool save_quickstart_clip(const QuickstartClip& clip) {
    clear_qs_err();
    if (clip.samples.empty() || clip.sample_rate <= 0 || clip.sample_rate > 192000 ||
        !std::isfinite(clip.start_sec) || clip.start_sec < 0.0 ||
        clip.samples.size() > kMaxClipSamples) {
        set_qs_err(ErrorCode::SYS903, "invalid quickstart clip parameters");
        return false;
    }
    fs::path p = quickstart_clip_path();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    if (ec) {
        set_qs_err(ErrorCode::FIL100, "cannot create quickstart clip directory: " + ec.message());
        return false;
    }

    fs::path tmp = p;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
    if (!out.is_open()) {
        set_qs_err(ErrorCode::FIL100, "cannot write quickstart clip file");
        return false;
    }

    out.write(kClipMagic, sizeof(kClipMagic));
    uint32_t sr = static_cast<uint32_t>(clip.sample_rate);
    uint8_t is_local = clip.is_local ? 1 : 0;
    uint64_t sample_count = static_cast<uint64_t>(clip.samples.size());
    write_pod(out, sr);
    write_pod(out, clip.start_sec);
    write_pod(out, clip.total_sec);
    write_pod(out, is_local);
    write_str(out, clip.path);
    write_str(out, clip.video_id);
    write_str(out, clip.title);
    write_str(out, clip.artist);
    write_str(out, clip.location);
    write_str(out, clip.format);
    write_str(out, clip.sampling);
    write_str(out, clip.file_size);
    write_str(out, clip.year);
    write_pod(out, sample_count);
    out.write(reinterpret_cast<const char*>(clip.samples.data()),
              static_cast<std::streamsize>(sample_count * sizeof(float)));
    out.close();
    if (!out) {
        fs::remove(tmp, ec);
        set_qs_err(ErrorCode::FIL101, "failed flushing quickstart clip file");
        return false;
    }

    ec.clear();
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool load_quickstart_clip(QuickstartClip& out) {
    out = QuickstartClip{};
    fs::path p = quickstart_clip_path();
    std::error_code ec;
    if (!fs::exists(p, ec)) {
        return false;
    }

    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    char magic[sizeof(kClipMagic)]{};
    if (!in.read(magic, sizeof(magic)) || std::memcmp(magic, kClipMagic, sizeof(magic)) != 0) {
        set_qs_err(ErrorCode::DEC200, "resume clip header is missing or corrupted");
        return false;
    }

    uint32_t sr = 0;
    uint8_t is_local = 1;
    uint64_t sample_count = 0;
    if (!read_pod(in, sr) || sr == 0 || sr > 192000) {
        return false;
    }
    if (!read_pod(in, out.start_sec) || !std::isfinite(out.start_sec) || out.start_sec < 0.0) {
        return false;
    }
    if (!read_pod(in, out.total_sec)) {
        return false;
    }
    const double total_sec_d = static_cast<double>(out.total_sec);
    if (!std::isfinite(total_sec_d) || (total_sec_d > 0.0 && out.start_sec > total_sec_d)) {
        return false;
    }
    if (!read_pod(in, is_local)) {
        return false;
    }
    if (!read_str(in, out.path) || !read_str(in, out.video_id) || !read_str(in, out.title) ||
        !read_str(in, out.artist) || !read_str(in, out.location) || !read_str(in, out.format) ||
        !read_str(in, out.sampling) || !read_str(in, out.file_size) || !read_str(in, out.year)) {
        return false;
    }
    if (!read_pod(in, sample_count) || sample_count == 0 || sample_count > kMaxClipSamples) {
        return false;
    }

    out.sample_rate = static_cast<int>(sr);
    out.is_local = (is_local != 0);
    out.samples.resize(static_cast<size_t>(sample_count));
    if (!in.read(reinterpret_cast<char*>(out.samples.data()),
                 static_cast<std::streamsize>(sample_count * sizeof(float)))) {
        out.samples.clear();
        return false;
    }
    return true;
}

void delete_quickstart_clip() {
    std::error_code ec;
    fs::remove(quickstart_clip_path(), ec);
}

} // namespace muisc
