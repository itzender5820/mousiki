// Modified by Salman Basheer M S, 2026: native Windows support.
#include "app.h"
#include "common/logging/console_log.h"
#include "frontend/terminal_ui/lyrics_renderer.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <thread>
#ifdef _WIN32
#include "common/win/win_compat.h"
#else
#include <unistd.h>
#include <sys/utsname.h>
#endif

#include <unordered_set>

namespace muisc {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

bool contains_ci(const std::string& hay, const std::string& needle) {
    return lower(hay).find(lower(needle)) != std::string::npos;
}

std::vector<std::string> split_words(const std::string& s) {
    std::vector<std::string> words;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) { words.push_back(cur); cur.clear(); }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) words.push_back(cur);
    return words;
}

// Standard edit distance (single-char insert/delete/substitute cost 1).
// Small strings only (track titles/artists/search words) — the O(n*m)
// DP table is negligible at this scale.
int levenshtein(const std::string& a, const std::string& b) {
    size_t n = a.size(), m = b.size();
    std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, 0));
    for (size_t i = 0; i <= n; ++i) dp[i][0] = static_cast<int>(i);
    for (size_t j = 0; j <= m; ++j) dp[0][j] = static_cast<int>(j);
    for (size_t i = 1; i <= n; ++i) {
        for (size_t j = 1; j <= m; ++j) {
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            dp[i][j] = std::min({dp[i - 1][j] + 1, dp[i][j - 1] + 1, dp[i - 1][j - 1] + cost});
        }
    }
    return dp[n][m];
}

// Typo-tolerant match score: higher is better, negative means "not a
// match at all" (excluded from results). An exact literal substring
// match always outranks every fuzzy match, regardless of how good the
// fuzzy quality is — so "another love" typed exactly always sits above
// a merely-close fuzzy hit. Within the fuzzy tier, each query word must
// find a reasonably close word somewhere in the target (a query word
// that's wildly different from everything in the target means this
// isn't really a match, even if some OTHER query word happens to fit)
// — this is what lets "anogher lobe" (typo'd "another love") still find
// the track: word-level edit distance tolerates the substituted
// characters that a plain substring or subsequence check would miss
// entirely (neither "anogher" nor "lobe" appears anywhere in "another
// love" as literal text).
double fuzzy_score(const std::string& query, const std::string& target) {
    std::string q = lower(query), t = lower(target);
    if (q.empty()) return 0.0;

    size_t pos = t.find(q);
    if (pos != std::string::npos) {
        return 1000.0 - std::min<double>(static_cast<double>(pos), 900.0); // tier 1: exact substring, earlier position ranks higher
    }

    auto q_words = split_words(q);
    auto t_words = split_words(t);
    if (q_words.empty() || t_words.empty()) return -1.0;

    double total_quality = 0.0;
    for (auto& qw : q_words) {
        double best_quality = -1.0;
        for (auto& tw : t_words) {
            size_t max_len = std::max(qw.size(), tw.size());
            if (max_len == 0) continue;
            double normalized = static_cast<double>(levenshtein(qw, tw)) / static_cast<double>(max_len);
            double quality = 1.0 - normalized;
            if (quality > best_quality) best_quality = quality;
        }
        if (best_quality < 0.55) return -1.0; // this query word doesn't fit anywhere close enough -- not a real match
        total_quality += best_quality;
    }
    return (total_quality / static_cast<double>(q_words.size())) * 100.0; // tier 2: fuzzy, always below tier 1's range
}

std::string fmt_mmss(double seconds) {
    if (seconds < 0) return "--:--";
    int total = static_cast<int>(seconds);
    std::ostringstream oss;
    oss.width(2); oss.fill('0'); oss << (total / 60) << ":";
    oss.width(2); oss.fill('0'); oss << (total % 60);
    return oss.str();
}

// --- shared box-drawing helpers ------------------------------------------
// Every panel is built against `total_width` (the FULL visual width of the
// box, borders included) so two boxes placed side by side on the same row
// always sum to exactly the width the caller asked for, and single-box
// rows line up with everything above/below them. Content is always
// total_width-4 (for the "│ X │" pattern), padded with the codepoint-safe
// helpers from terminal_ui.cpp so multi-byte glyphs can't throw off the
// column count the way byte-length padding did before.

} // namespace

std::string App::box_top(const std::string& label, int total_width, const std::string& border_ansi) const {
    std::string lbl = label.empty() ? "" : (" " + label + " ");
    std::string prefix = settings_.box_upper_left + settings_.box_horizontal + lbl;
    int used = display_width(prefix);
    int dashes = std::max(0, total_width - used - 1);
    std::string s = prefix;
    for (int i = 0; i < dashes; ++i) s += settings_.box_horizontal;
    s += settings_.box_upper_right;
    s = pad_right(s, total_width);
    if (border_ansi.empty()) return s;
    return border_ansi + s + "\x1b[0m";
}

std::string App::box_bottom(int total_width, const std::string& footer, const std::string& border_ansi) const {
    std::string prefix = footer.empty() ? (settings_.box_lower_left + settings_.box_horizontal) : (settings_.box_lower_left + settings_.box_horizontal + " " + footer + " ");
    int used = display_width(prefix);
    int dashes = std::max(0, total_width - used - 1);
    std::string s = prefix;
    for (int i = 0; i < dashes; ++i) s += settings_.box_horizontal;
    s += settings_.box_lower_right;
    s = pad_right(s, total_width);
    if (border_ansi.empty()) return s;
    return border_ansi + s + "\x1b[0m";
}

std::string App::box_line(const std::string& content, int total_width, const std::string& border_ansi) const {
    int inner = std::max(0, total_width - 4);
    std::string padded = pad_right(truncate_str(content, inner), inner);
    if (border_ansi.empty()) return settings_.box_vertical + " " + padded + " " + settings_.box_vertical;
    std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
    return bar + " " + padded + " " + bar;
}

namespace {

// Center-aligns plain (no-ANSI) text within `width` visual columns.
std::string center_pad(const std::string& text, int width) {
    std::string t = truncate_str(text, width);
    int pad = std::max(0, width - display_width(t));
    int left = pad / 2;
    int right = pad - left;
    return std::string(left, ' ') + t + std::string(right, ' ');
}

// Visualizer bars use ONLY this glyph set (per explicit instruction) —
// distinct from WaveformQuantizer's 6-level top/mid/bot triples used by
// the progress bar.
const char* fft_glyph(int level) {
    switch (std::clamp(level, 0, 4)) {
        case 0: return " ";
        case 1: return "\u28C0"; // ⣀
        case 2: return "\u28E4"; // ⣤
        case 3: return "\u28F6"; // ⣶
        default: return "\u28FF"; // ⣿
    }
}

// Word-wraps one lyric line to `width` visual columns (breaking on word
// boundaries, never mid-word), center-aligning each resulting row, and
// bakes in ANSI highlighting for words already "sung" (their timestamp
// <= elapsed) when this is the active line. Width/centering math is done
// on PLAIN text first — color codes are spliced in afterwards, since they
// don't occupy display columns but would otherwise confuse the
// codepoint-counting padding helpers.
// Counts UTF-8 codepoints (not bytes) -- used for the letter-by-letter
// lyrics reveal below. terminal_ui.cpp has an equivalent utf8_take(), but
// it's `static` (file-local) so it isn't reachable from here.


// Lyric wrapping, multi-agent alignment, and multi-progression rendering live
// in src/frontend/terminal_ui/lyrics_renderer.{h,cpp}.

std::string truncate_dots(const std::string& s, int width) {
    if (width <= 0) return "";
    if (display_width(s) <= width) return s;
    if (width <= 2) return utf8_take(s, width);
    return utf8_take(s, width - 2) + "..";
}

std::string build_dashed_rule(int inner_w, const std::string& header) {
    if (inner_w <= 0) return "";
    std::string s;
    if (!header.empty()) {
        s = "- " + header + " ";
        int used = display_width(s);
        if (used >= inner_w) return truncate_dots(s, inner_w);
        bool dash = true;
        while (used < inner_w) {
            s += dash ? '-' : ' ';
            dash = !dash;
            ++used;
        }
        return s;
    }
    bool dash = true;
    for (int i = 0; i < inner_w; ++i) {
        s += dash ? '-' : ' ';
        dash = !dash;
    }
    return s;
}

std::string format_two_digit_idx(int one_based) {
    if (one_based < 10) return "0" + std::to_string(one_based);
    return std::to_string(one_based);
}

std::string canonical_dir_key(const fs::path& p) {
    std::error_code ec;
    fs::path c = fs::canonical(p, ec);
    // generic_string(): always '/' separators, which the folder view splits on.
    return ec ? p.lexically_normal().generic_string() : c.generic_string();
}

bool path_has_dir_prefix(const std::string& full_canon, const std::string& dir_canon, std::string& rel_out) {
    if (dir_canon.empty()) return false;
    std::string prefix = (dir_canon.back() == '/') ? dir_canon : (dir_canon + "/");
    if (full_canon.size() <= prefix.size()) return false;
    if (full_canon.compare(0, prefix.size(), prefix) != 0) return false;
    rel_out = full_canon.substr(prefix.size());
    return true;
}

} // namespace

void App::shutdown_workers() {
    shutting_down_.store(true, std::memory_order_release);
    startup_stop_.store(true, std::memory_order_relaxed);
    ++handoff_gen_;
    ++lyrics_epoch_;
    ++waveform_epoch_;
    handoff_ctrl_.request_cancel();
    load_ctrl_.request_cancel();
    request_decode_cancel();
    stop_row_meta_resolver();
    stop_lyrics_worker();
    stop_waveform_worker();
    if (startup_scan_thread_.joinable()) startup_scan_thread_.join();
    if (handoff_thread_.joinable()) handoff_thread_.join();
    if (load_thread_.joinable()) load_thread_.join();
    stop_decode_thread();
    stop_device_worker();
    if (search_thread_.joinable()) search_thread_.join();
    if (bulk_add_thread_.joinable()) bulk_add_thread_.join();
}

App::~App() {
    shutdown_workers();
    std::lock_guard<std::mutex> lk(device_mutex_);
    player_.stop();
}

App::App() {
    settings_ = load_settings();
    for (const auto& w : settings_.load_warnings) {
        ConsoleLog::instance().log_basic(w);
    }

    // Load quickstart cache instantly so frame 1 renders without waiting on
    // recursive filesystem scans (especially slow on Android FUSE /sdcard).
    std::vector<QuickstartEntry> cached;
    if (load_quickstart_cache(cached)) {
        quickstart_entries_ = std::move(cached);
        all_local_tracks_.reserve(quickstart_entries_.size());
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (const auto& e : quickstart_entries_) {
            all_local_tracks_.push_back({e.title, fs::path(e.path), e.folder});
            if (e.duration_sec > 0.0 || !e.artist.empty()) {
                row_meta_cache_.put(e.path, {e.artist, e.duration_sec});
            }
        }
    }
    local_view_ = all_local_tracks_;
}

std::vector<std::string> App::runtime_scan_paths(bool include_cache) const {
    std::vector<std::string> paths = settings_.local_music_paths;
    if (include_cache) {
        std::string cache_dir_str = cache_.cache_dir().string();
        std::string cache_canon = canonical_dir_key(cache_.cache_dir());
        bool present = false;
        for (const auto& existing : paths) {
            if (existing == cache_dir_str || canonical_dir_key(existing) == cache_canon) {
                present = true;
                break;
            }
        }
        if (!present) paths.push_back(std::move(cache_dir_str));
    }
    return paths;
}

void App::launch_startup_scan_async() {
    std::vector<std::string> scan_paths = runtime_scan_paths(/*include_cache=*/false);
    std::vector<QuickstartEntry> initial_cache = quickstart_entries_;
    startup_stop_.store(false, std::memory_order_relaxed);
    startup_scan_done_.store(false, std::memory_order_relaxed);

    startup_scan_thread_ = std::thread([this, scan_paths = std::move(scan_paths),
                                          initial_cache = std::move(initial_cache)]() {
        std::unordered_set<std::string> verified_canon;
        std::unordered_map<std::string, size_t> final_index_by_canon;
        std::vector<QuickstartEntry> final_entries;
        final_entries.reserve(initial_cache.size());

        // Phase A: double-check cached entries first so deleted tracks vanish
        // dynamically while the rest of the library finishes scanning.
        for (auto entry : initial_cache) {
            if (startup_stop_.load(std::memory_order_relaxed)) return;
            uint64_t cur_size = 0;
            int64_t cur_mtime = 0;
            if (!stat_file_sig(entry.path, cur_size, cur_mtime)) {
                std::lock_guard<std::mutex> lk(startup_mutex_);
                pending_startup_removed_.push_back(entry.path);
                continue;
            }

            std::error_code cec;
            fs::path canon = fs::canonical(entry.path, cec);
            std::string canon_key = cec ? entry.path : canon.string();
            if (!verified_canon.insert(canon_key).second) {
                std::lock_guard<std::mutex> lk(startup_mutex_);
                pending_startup_removed_.push_back(entry.path);
                continue;
            }

            bool sig_changed = (cur_size != entry.file_size || cur_mtime != entry.mtime_sec);
            if (sig_changed || entry.duration_sec <= 0.0) {
                uint32_t d = probe_duration_native(entry.path);
                if (sig_changed) {
                    entry.duration_sec = d > 0 ? static_cast<double>(d) : -1.0;
                    entry.artist.clear();
                } else if (d > 0) {
                    entry.duration_sec = static_cast<double>(d);
                }
                entry.file_size = cur_size;
                entry.mtime_sec = cur_mtime;
                std::lock_guard<std::mutex> lk(startup_mutex_);
                pending_startup_updated_.push_back(entry);
            }

            final_index_by_canon[canon_key] = final_entries.size();
            final_entries.push_back(std::move(entry));
        }

        // Phase B: stream-scan configured directories for new tracks and track
        // which cached canonical paths are still within configured roots.
        std::unordered_set<std::string> seen_in_scan_canon;
        local_source_.scan_incremental(
            scan_paths,
            [&](LocalTrack t) {
                std::error_code cec;
                fs::path canon = fs::canonical(t.path, cec);
                std::string canon_key = cec ? t.path.string() : canon.string();
                seen_in_scan_canon.insert(canon_key);

                if (verified_canon.count(canon_key)) return;
                verified_canon.insert(canon_key);

                uint64_t sz = 0;
                int64_t mt = 0;
                stat_file_sig(t.path, sz, mt);
                uint32_t d = probe_duration_native(t.path);
                QuickstartEntry entry;
                entry.path = t.path.string();
                entry.title = t.title;
                entry.folder = t.folder_artist;
                entry.duration_sec = d > 0 ? static_cast<double>(d) : -1.0;
                entry.file_size = sz;
                entry.mtime_sec = mt;

                final_index_by_canon[canon_key] = final_entries.size();
                final_entries.push_back(entry);

                std::lock_guard<std::mutex> lk(startup_mutex_);
                pending_startup_added_.emplace_back(std::move(t), std::move(entry));
            },
            &startup_stop_);

        if (startup_stop_.load(std::memory_order_relaxed)) return;

        // Drop cached entries that belong to paths removed from LocalMusicPath.
        std::vector<QuickstartEntry> kept;
        kept.reserve(final_entries.size());
        std::vector<std::string> pruned;
        for (const auto& entry : final_entries) {
            std::error_code cec;
            fs::path canon = fs::canonical(entry.path, cec);
            std::string canon_key = cec ? entry.path : canon.string();
            if (seen_in_scan_canon.count(canon_key)) {
                kept.push_back(entry);
            } else {
                pruned.push_back(entry.path);
            }
        }
        if (!pruned.empty()) {
            std::lock_guard<std::mutex> lk(startup_mutex_);
            for (auto& rp : pruned) pending_startup_removed_.push_back(std::move(rp));
        }

        save_quickstart_cache(kept);
        startup_scan_done_.store(true, std::memory_order_release);
    });
}

void App::poll_startup_scan() {
    std::vector<std::string> removed;
    std::vector<QuickstartEntry> updated;
    std::vector<std::pair<LocalTrack, QuickstartEntry>> added;
    {
        std::lock_guard<std::mutex> lk(startup_mutex_);
        if (!pending_startup_removed_.empty()) removed.swap(pending_startup_removed_);
        if (!pending_startup_updated_.empty()) updated.swap(pending_startup_updated_);
        if (!pending_startup_added_.empty()) added.swap(pending_startup_added_);
    }

    bool list_changed = false;
    if (!removed.empty()) {
        std::unordered_set<std::string> rem_set(removed.begin(), removed.end());
        auto before = all_local_tracks_.size();
        all_local_tracks_.erase(
            std::remove_if(all_local_tracks_.begin(), all_local_tracks_.end(),
                           [&](const LocalTrack& t) { return rem_set.count(t.path.string()) > 0; }),
            all_local_tracks_.end());
        quickstart_entries_.erase(
            std::remove_if(quickstart_entries_.begin(), quickstart_entries_.end(),
                           [&](const QuickstartEntry& e) { return rem_set.count(e.path) > 0; }),
            quickstart_entries_.end());
        {
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            for (const auto& p : removed) row_meta_cache_.erase(p);
        }
        if (all_local_tracks_.size() != before) {
            startup_removed_count_ += static_cast<int>(before - all_local_tracks_.size());
            list_changed = true;
        }
    }

    if (!updated.empty()) {
        std::unordered_map<std::string, size_t> idx_map;
        idx_map.reserve(quickstart_entries_.size());
        for (size_t i = 0; i < quickstart_entries_.size(); ++i) {
            idx_map[quickstart_entries_[i].path] = i;
        }
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (const auto& e : updated) {
            auto it = idx_map.find(e.path);
            if (it != idx_map.end()) quickstart_entries_[it->second] = e;
            if (e.duration_sec > 0.0 || !e.artist.empty()) {
                row_meta_cache_.put(e.path, {e.artist, e.duration_sec});
            } else {
                row_meta_cache_.erase(e.path);
            }
        }
    }

    if (!added.empty()) {
        std::unordered_set<std::string> have;
        have.reserve(all_local_tracks_.size() + added.size());
        for (const auto& t : all_local_tracks_) have.insert(t.path.string());
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (auto& [t, e] : added) {
            if (!have.insert(t.path.string()).second) continue;
            all_local_tracks_.push_back(std::move(t));
            if (e.duration_sec > 0.0) {
                row_meta_cache_.put(e.path, {e.artist, e.duration_sec});
            }
            quickstart_entries_.push_back(std::move(e));
            ++startup_added_count_;
            list_changed = true;
        }
    }

    if (list_changed) {
        if (list_source_ == ListSource::Local) {
            int prev_sel = selected_;
            int prev_scroll = scroll_;
            refresh_local_view();
            if (is_dir_v2_active()) {
                rebuild_dir_entries();
                if (!dir_entries_.empty()) {
                    selected_ = std::clamp(prev_sel, 0, static_cast<int>(dir_entries_.size()) - 1);
                    scroll_ = std::clamp(prev_scroll, 0, selected_);
                }
            } else if (!local_view_.empty()) {
                selected_ = std::clamp(prev_sel, 0, static_cast<int>(local_view_.size()) - 1);
                scroll_ = std::clamp(prev_scroll, 0, selected_);
            }
        } else {
            // Keep online view selection untouched while updating local cache view.
            local_view_ = filter_and_rank_local(last_local_query_);
            if (!folder_filter_.empty()) {
                std::vector<LocalTrack> filtered;
                filtered.reserve(local_view_.size());
                for (auto& t : local_view_) {
                    if (t.path.parent_path().string() == folder_filter_) filtered.push_back(t);
                }
                local_view_ = std::move(filtered);
            }
        }
    }

    if (!startup_scan_finalized_ && startup_scan_done_.load(std::memory_order_acquire)) {
        startup_scan_finalized_ = true;
        ConsoleLog::instance().log_basic(
            "quickstart: " + std::to_string(all_local_tracks_.size()) + " tracks ready (removed " +
            std::to_string(startup_removed_count_) + ", added " +
            std::to_string(startup_added_count_) + ")");
        launch_row_meta_resolver();
        if (handoff_skip_when_ready_) {
            handoff_skip_when_ready_ = false;
            if (!startup_user_interacted_ && !has_track_ && !load_in_progress_.load()) {
                if (!queue_.empty()) {
                    play_next_from_queue();
                } else if (!local_view_.empty()) {
                    selected_ = 0;
                    start_local_track(local_view_[0]);
                }
            }
        } else if (!session_restored_ && !startup_user_interacted_ && !has_track_ &&
                   !load_in_progress_.load() && !local_view_.empty()) {
            selected_ = 0;
            start_local_track(local_view_[0]);
        }
    }
}

void App::persist_quickstart_cache() {
    std::vector<QuickstartEntry> entries = quickstart_entries_;
    {
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (auto& e : entries) {
            RowMeta rm;
            if (!row_meta_cache_.peek(e.path, rm)) continue;
            if (rm.duration_sec > 0.0) e.duration_sec = rm.duration_sec;
            if (!rm.artist.empty()) e.artist = rm.artist;
        }
    }
    save_quickstart_cache(entries);
}

double App::current_elapsed_sec() const {
    return has_track_ ? (clip_base_sec_ + player_.poll_elapsed()) : 0.0;
}

void App::cancel_clip_handoff() {
    ++handoff_gen_;
    handoff_ctrl_.request_cancel();
    clip_active_ = false;
    clip_base_sec_ = 0.0;
    handoff_in_progress_ = false;
    handoff_skip_when_ready_ = false;
    handoff_pcm_.reset();
    handoff_load_ready_.store(false, std::memory_order_relaxed);
    handoff_missing_ready_.store(false, std::memory_order_relaxed);
}

void App::save_resume_clip() {
    if (!settings_.autosave_enabled || !has_track_ || !current_pcm_) {
        delete_quickstart_clip();
        return;
    }

    const int sr = current_pcm_->sample_rate > 0 ? current_pcm_->sample_rate : 44100;
    double elapsed_in_pcm = 0.0;
    {
        std::lock_guard<std::mutex> lk(device_mutex_);
        elapsed_in_pcm = std::max(0.0, player_.poll_elapsed());
    }
    const size_t start_frame = static_cast<size_t>(elapsed_in_pcm * sr);
    const size_t avail = current_pcm_->available.load(std::memory_order_acquire);
    if (start_frame >= avail) {
        delete_quickstart_clip();
        return;
    }

    const size_t max_frames = static_cast<size_t>(kQuickstartClipSeconds * sr);
    const size_t count = std::min(max_frames, avail - start_frame);
    if (count == 0) {
        delete_quickstart_clip();
        return;
    }

    QuickstartClip clip;
    clip.sample_rate = sr;
    clip.start_sec = current_elapsed_sec();
    clip.total_sec = static_cast<uint64_t>(total_sec_);
    clip.is_local = current_is_local_;
    clip.path = current_path_.string();
    clip.video_id = current_video_id_;
    clip.title = metadata_.name;
    clip.artist = metadata_.artist;
    clip.location = metadata_.location;
    clip.format = metadata_.format;
    clip.sampling = metadata_.sampling;
    clip.file_size = metadata_.file_size;
    clip.year = metadata_.year;
    clip.samples = current_pcm_->copy_range(start_frame, count);
    if (save_quickstart_clip(clip)) {
        ConsoleLog::instance().log_basic(
            "quickstart: cached " +
            std::to_string(static_cast<int>((count * 10) / sr) / 10) + "." +
            std::to_string(static_cast<int>((count * 10) / sr) % 10) + "s resume clip");
    }
}

void App::start_from_quickstart_clip(const QuickstartClip& clip) {
    cancel_clip_handoff();

    auto clip_pcm = std::make_shared<StreamingPcm>();
    clip_pcm->sample_rate = clip.sample_rate > 0 ? clip.sample_rate : 44100;
    clip_pcm->append(clip.samples.data(), clip.samples.size());
    // Leave decode_done=false so Player emits silence rather than firing
    // finished_ prematurely if the full track takes slightly longer to catch up.

    current_pcm_ = std::move(clip_pcm);
    has_track_ = true;
    clip_active_ = true;
    clip_base_sec_ = std::max(0.0, clip.start_sec);
    current_is_local_ = clip.is_local;
    current_path_ = fs::path(clip.path);
    current_video_id_ = clip.video_id;
    total_sec_ = static_cast<size_t>(clip.total_sec);
    metadata_ = TrackMetadata{};
    metadata_.name = clip.title;
    metadata_.artist = clip.artist.empty() ? "-" : clip.artist;
    metadata_.location = clip.location.empty() ? "-" : clip.location;
    metadata_.format = clip.format.empty() ? "-" : clip.format;
    metadata_.sampling = clip.sampling.empty() ? "-" : clip.sampling;
    metadata_.file_size = clip.file_size.empty() ? "-" : clip.file_size;
    metadata_.year = clip.year.empty() ? "-" : clip.year;
    metadata_.duration_sec = static_cast<double>(clip.total_sec);
    player_.clear_finished();
    reset_waveform_state();
    ++waveform_epoch_;
    last_lyrics_status_.clear();
    fft_.reset();
    resume_start_sec_ = 0.0;
    session_restored_ = true;

    launch_device_play_async(false);
    launch_lyrics_fetch(metadata_.name, metadata_.artist == "-" ? "" : metadata_.artist,
                        current_path_);
    log_event("quickstart: playing cached 7s intro for " + metadata_.name);

    launch_clip_handoff_async(clip);
}

void App::launch_clip_handoff_async(const QuickstartClip& clip) {
    if (handoff_thread_.joinable()) handoff_thread_.join();
    if (shutting_down_.load(std::memory_order_acquire)) return;
    handoff_ctrl_.reset();
    int my_gen = handoff_gen_.load();
    handoff_in_progress_ = true;
    handoff_load_ready_.store(false, std::memory_order_relaxed);
    handoff_missing_ready_.store(false, std::memory_order_relaxed);

    handoff_thread_ = std::thread([this, clip, my_gen]() {
        fs::path path(clip.path);
        std::string title = clip.title;
        std::string artist = clip.artist == "-" ? "" : clip.artist;
        std::string location = clip.location;

        if (clip.is_local) {
            std::error_code ec;
            if (clip.path.empty() || !fs::exists(path, ec) || !fs::is_regular_file(path, ec)) {
                if (my_gen != handoff_gen_.load()) return;
                std::lock_guard<std::mutex> lk(handoff_mutex_);
                handoff_missing_title_ = title.empty() ? "track" : title;
                handoff_missing_ready_.store(true, std::memory_order_release);
                return;
            }
        } else {
            if (clip.video_id.empty()) {
                if (my_gen != handoff_gen_.load()) return;
                std::lock_guard<std::mutex> lk(handoff_mutex_);
                handoff_missing_title_ = title.empty() ? "track" : title;
                handoff_missing_ready_.store(true, std::memory_order_release);
                return;
            }
            std::string err;
            auto resolved = youtube_.resolve_by_id(clip.video_id, title, artist, &err);
            if (my_gen != handoff_gen_.load()) return;
            if (!resolved) {
                std::lock_guard<std::mutex> lk(handoff_mutex_);
                handoff_missing_title_ = title.empty() ? "track" : title;
                handoff_missing_ready_.store(true, std::memory_order_release);
                return;
            }
            path = resolved->cached_path;
            title = resolved->title;
            artist = resolved->artist;
        }

        if (my_gen != handoff_gen_.load()) return;
        PendingLoad pl;
        pl.path = path;
        pl.title = title;
        pl.artist = artist;
        pl.location_label = location;
        pl.is_local = clip.is_local;
        pl.video_id = clip.video_id;
        pl.metadata = probe_metadata(path, title, artist, location, &handoff_ctrl_);
        if (clip.is_local) {
            if (!pl.metadata.name.empty() && pl.metadata.name != "-") pl.title = pl.metadata.name;
            if (!pl.metadata.artist.empty() && pl.metadata.artist != "-") pl.artist = pl.metadata.artist;
        }
        double duration = pl.metadata.duration_sec;
        if (duration <= 0.0) {
            uint32_t native_dur = probe_duration_native(path);
            duration = native_dur > 0 ? static_cast<double>(native_dur) : probe_duration_seconds(path, &handoff_ctrl_);
        }
        pl.total_sec = duration > 0.0 ? static_cast<size_t>(duration) : static_cast<size_t>(clip.total_sec);
        pl.pcm = std::make_shared<StreamingPcm>();
        pl.pcm->reserve_for_seconds(duration > 0.0 ? duration : std::max(300.0, clip.start_sec + kQuickstartClipSeconds), 44100);
        pl.success = true;

        if (my_gen != handoff_gen_.load()) return;
        {
            std::lock_guard<std::mutex> lk(handoff_mutex_);
            pending_handoff_ = pl;
            handoff_load_ready_.store(true, std::memory_order_release);
        }

        std::shared_ptr<StreamingPcm> pcm = pl.pcm;
        fs::path decode_path = path;
        bool waveform_smooth = settings_.waveform_smooth;
        int my_wf_epoch = waveform_epoch_.load();
        size_t est_frames = (pl.total_sec > 0)
                                ? pl.total_sec * static_cast<size_t>(std::max(1, pcm->sample_rate))
                                : 0;
        if (!shutting_down_.load(std::memory_order_acquire) && my_gen == handoff_gen_.load()) {
            start_decode_async(decode_path, pcm, waveform_smooth, my_wf_epoch, est_frames, my_gen);
        }
    });
}

void App::handle_missing_handoff_track(const std::string& title, bool after_clip) {
    const std::string label = title.empty() ? "track" : title;
    const std::string context =
        after_clip ? " to continue after cached intro" : " to resume previous session";
    const std::string msg =
        format_error(ErrorCode::PLY005,
                     "Couldn't find " + label + context + "; switching to the next track.");
    ConsoleLog::instance().log_basic(msg);
    status_line_ = msg;

    cancel_clip_handoff();
    stop_decode_thread();
    {
        std::lock_guard<std::mutex> lk(device_mutex_);
        player_.stop();
    }
    has_track_ = false;
    current_pcm_.reset();
    total_sec_ = 0;

    if (!queue_.empty()) {
        play_next_from_queue();
    } else if (!local_view_.empty()) {
        selected_ = std::clamp(selected_, 0, static_cast<int>(local_view_.size()) - 1);
        size_t next_idx = (static_cast<size_t>(selected_) + 1) % local_view_.size();
        selected_ = static_cast<int>(next_idx);
        start_local_track(local_view_[next_idx]);
    } else if (!startup_scan_done_.load(std::memory_order_acquire)) {
        handoff_skip_when_ready_ = true;
    }
}

void App::poll_clip_handoff() {
    if (!clip_active_ && !handoff_in_progress_) return;

    if (handoff_missing_ready_.load(std::memory_order_acquire)) {
        std::string missing_title;
        {
            std::lock_guard<std::mutex> lk(handoff_mutex_);
            handoff_missing_ready_.store(false, std::memory_order_relaxed);
            missing_title = std::move(handoff_missing_title_);
        }
        handle_missing_handoff_track(missing_title);
        return;
    }

    if (handoff_load_ready_.load(std::memory_order_acquire)) {
        PendingLoad pl;
        {
            std::lock_guard<std::mutex> lk(handoff_mutex_);
            if (handoff_load_ready_.load(std::memory_order_relaxed)) {
                pl = std::move(pending_handoff_);
                handoff_load_ready_.store(false, std::memory_order_relaxed);
            }
        }
        if (pl.success && pl.pcm) {
            handoff_pcm_ = std::move(pl.pcm);
            handoff_metadata_ = std::move(pl.metadata);
            handoff_path_ = std::move(pl.path);
            handoff_total_sec_ = pl.total_sec;
            handoff_is_local_ = pl.is_local;
            handoff_video_id_ = std::move(pl.video_id);
            handoff_title_ = std::move(pl.title);
        }
    }

    if (!handoff_pcm_) return;

    const int sr = handoff_pcm_->sample_rate > 0 ? handoff_pcm_->sample_rate : 44100;
    const size_t avail = handoff_pcm_->available.load(std::memory_order_acquire);
    const bool done = handoff_pcm_->decode_done.load(std::memory_order_acquire);
    if (handoff_pcm_->decode_failed.load(std::memory_order_acquire) && avail == 0) {
        std::string title = handoff_title_;
        handle_missing_handoff_track(title);
        return;
    }

    const double target_sec = std::max(0.0, clip_base_sec_ + player_.poll_elapsed());
    const size_t need_frames = static_cast<size_t>(target_sec * sr);
    const size_t cushion = static_cast<size_t>(sr / 4);
    if (done || avail > need_frames + cushion) {
        const bool was_paused = player_.is_paused();
        current_pcm_ = std::move(handoff_pcm_);
        metadata_ = std::move(handoff_metadata_);
        current_path_ = std::move(handoff_path_);
        total_sec_ = handoff_total_sec_;
        current_is_local_ = handoff_is_local_;
        current_video_id_ = std::move(handoff_video_id_);
        clip_active_ = false;
        clip_base_sec_ = 0.0;
        handoff_in_progress_ = false;
        handoff_pcm_.reset();
        resume_start_sec_ = target_sec;
        launch_device_play_async(was_paused);
        ConsoleLog::instance().log_basic("quickstart: resumed full track seamlessly");
    }
}


static constexpr const char* kActiveHotkeyActions[] = {
    "HKeySetting",
    "HKeySwitchBetweenCards",
    "HKeyNavigateUp",
    "HKeyNavigateDown",
    "HKeySeekForward",
    "HKeySeekBackward",
    "HKeyTogglePlayPause",
    "HKeyIncreaseVolume",
    "HKeyDecreaseVolume",
    "HKeyPlayNextSong",
    "HKeyPlayPreviousSong",
    "HKeyAddHoveringSongToQueue",
    "HKeyRemoveHoveringSongFromQueue",
    "HKeyCyclePlayMode",
    "HKeyRefreshUi",
    "HKeyConsole",
    "HKeyToggleMute",
    "HKeyCheatsheet",
    "HKeyFilterForFolder",
    "HKeyClearFilter",
    "HKeyRetryLyrics",
    "HKeyDownloadStream",
    "HKeyPlay",
    "HKeySearch",
    "HKeyQuit",
};

int App::hotkey_string_to_key(const std::string& s) {
    if (s == "ARROW_KEY_UP") return KEY_UP;
    if (s == "ARROW_KEY_DOWN") return KEY_DOWN;
    if (s == "ARROW_KEY_RIGHT") return KEY_RIGHT;
    if (s == "ARROW_KEY_LEFT") return KEY_LEFT;
    if (s == "HOME") return KEY_HOME;
    if (s == "END") return KEY_END;
    if (s == "INSERT") return KEY_INSERT;
    if (s == "DELETE") return KEY_DELETE;
    if (s == "PAGE_UP") return KEY_PAGE_UP;
    if (s == "PAGE_DOWN") return KEY_PAGE_DOWN;
    if (s == "SHIFT_TAB") return KEY_SHIFT_TAB;
    if (s == "ENTER") return KEY_ENTER;
    if (s == "TAB") return KEY_TAB;
    if (s == "SPACE") return ' ';
    if (s == "ESC") return KEY_ESC;
    if (s == "BACKSPACE") return KEY_BACKSPACE;
    if (s.size() == 1) return static_cast<unsigned char>(s[0]);
    return KEY_NONE;
}

std::string App::resolve_hotkey_action(int key) const {
    if (key == KEY_NONE) return "";
    int norm_key = (key == '\r') ? KEY_ENTER : key;

    // Pass 1: exact match across active Browse-mode actions in deterministic
    // order so legacy/unused HKey* entries in config.txt (e.g.
    // HKeyAddToPlaylist="A", HKeyToggleShuffle="m") cannot shadow active keys.
    for (const char* action : kActiveHotkeyActions) {
        auto it = settings_.hotkeys.find(action);
        if (it == settings_.hotkeys.end()) continue;
        if (hotkey_string_to_key(it->second) == norm_key) return action;
    }

    // Pass 2: case-insensitive fallback for ASCII letters 'E'..'Z' (excluding
    // 'T' for SortAs). Arrow keys now live at >= 1000, and 'A'..'D' stay
    // strictly separate from lowercase 'a'..'d' so Shift+D can reorder the
    // queue down without clobbering 'd' (remove) or Left Arrow (seek back).
    if (norm_key > 'D' && norm_key <= 'Z' && norm_key != 'T') {
        int lower = std::tolower(static_cast<unsigned char>(norm_key));
        for (const char* action : kActiveHotkeyActions) {
            auto it = settings_.hotkeys.find(action);
            if (it == settings_.hotkeys.end()) continue;
            if (it->second.size() == 1 && static_cast<unsigned char>(it->second[0]) == lower) {
                return action;
            }
        }
    }
    return "";
}

std::string App::hotkey_conflict(const std::string& key_str, const std::string& except_action) const {
    if (key_str.empty()) return "";
    for (const auto& [action, val] : settings_.hotkeys) {
        if (action == except_action) continue;
        if (val == key_str) return action;
    }
    return "";
}

// Pushes a message into both the one-line status area (existing
// behavior) and the persistent console log (both the in-memory buffer
// the Console overlay reads and, via ConsoleLog, the on-disk
// console.log) -- so events are still visible after they've scrolled
// off the status line, after a terminal-session switch redraw wiped
// the screen, or after the session itself has ended.
void App::log_event(const std::string& msg) {
    if (settings_.show_status_messages) status_line_ = msg;
    ConsoleLog::instance().log_basic(msg);
}

// ---------------------------------------------------------------------
// Search / list state
// ---------------------------------------------------------------------

// Shared by refresh_local_view() (final, committed query) and the live
// incremental-search preview (whatever's currently typed, before Enter)
// so both behave identically -- what you see while typing is exactly
// what you'll get if you confirm it.
//
// An empty query returns the library sorted per local_sort_mode_ (see
// apply_local_sort()). A real query filters to fuzzy-matching tracks
// only and sorts PURELY by match quality, highest first -- this
// deliberately throws away the sort order entirely rather than using it
// as a tiebreak, so the best match always sits at the top regardless of
// where it happened to fall alphabetically/by-folder.
//
// Matches against both title AND artist -- using the real probed artist
// tag (row_meta_cache_) where it's already been resolved for that row,
// falling back to the cheap parent-folder guess otherwise. This is why
// "search by artist name" gets more accurate the more of the library
// you've scrolled past (each visible row lazily resolves its real tag).
std::vector<LocalTrack> App::filter_and_rank_local(const std::string& query) const {
    if (query.empty()) {
        auto result = all_local_tracks_;
        apply_local_sort(result);
        return result;
    }

    std::vector<std::pair<double, const LocalTrack*>> scored;
    scored.reserve(all_local_tracks_.size());
    for (const auto& t : all_local_tracks_) {
        std::string artist = t.folder_artist;
        {
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            RowMeta rm;
            if (row_meta_cache_.get(t.path.string(), rm) && !rm.artist.empty()) artist = rm.artist;
        }
        double title_score = fuzzy_score(query, t.title);
        double artist_score = fuzzy_score(query, artist);
        double score = std::max(title_score, artist_score);
        if (score > 0.0) scored.emplace_back(score, &t);
    }
    std::stable_sort(scored.begin(), scored.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<LocalTrack> result;
    result.reserve(scored.size());
    for (auto& [score, t] : scored) result.push_back(*t);
    return result;
}

const char* App::sort_mode_name(int mode) {
    switch (mode) {
        case 0: return "a-z";
        case 1: return "z-a";
        default: return "discovery";
    }
}

bool App::is_dir_v2_active() const {
    return list_source_ == ListSource::Local && settings_.listing_style == 2 && last_local_query_.empty();
}

void App::rebuild_dir_entries() {
    dir_entries_.clear();
    if (all_local_tracks_.empty()) return;

    const std::string cache_canon = canonical_dir_key(cache_.cache_dir());

    if (dir_current_path_.empty()) {
        // Virtual "root/": show unique configured library roots that contain tracks.
        struct RootBucket {
            std::string canon;
            fs::path path;
            std::string name;
            int song_count = 0;
            double total_dur = 0.0;
        };
        std::vector<RootBucket> roots;
        for (const auto& raw_root : runtime_scan_paths(/*include_cache=*/false)) {
            fs::path rp(raw_root);
            std::string rc = canonical_dir_key(rp);
            bool dup = false;
            for (const auto& existing : roots) {
                if (existing.canon == rc) { dup = true; break; }
            }
            if (dup) continue;
            std::string label = (rc == cache_canon) ? "cached" : rp.filename().string();
            if (label.empty()) label = rp.string();
            roots.push_back({rc, rp, label, 0, 0.0});
        }
        // Disambiguate duplicate basenames if two distinct roots share the same folder name.
        for (size_t i = 0; i < roots.size(); ++i) {
            for (size_t j = i + 1; j < roots.size(); ++j) {
                if (lower(roots[i].name) == lower(roots[j].name)) {
                    std::string pi = roots[i].path.parent_path().filename().string();
                    std::string pj = roots[j].path.parent_path().filename().string();
                    if (!pi.empty() && pi != pj) roots[i].name = pi + "/" + roots[i].name;
                    if (!pj.empty() && pi != pj) roots[j].name = pj + "/" + roots[j].name;
                }
            }
        }

        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (const auto& t : all_local_tracks_) {
            std::string tc = canonical_dir_key(t.path);
            double dur = -1.0;
            RowMeta rm;
            if (row_meta_cache_.peek(t.path.string(), rm)) dur = rm.duration_sec;

            std::string rel;
            for (auto& r : roots) {
                if (path_has_dir_prefix(tc, r.canon, rel)) {
                    ++r.song_count;
                    if (dur > 0.0) r.total_dur += dur;
                    break;
                }
            }
        }

        for (auto& r : roots) {
            if (r.song_count <= 0) continue;
            DirEntry e;
            e.is_dir = true;
            e.name = std::move(r.name);
            e.path = std::move(r.path);
            e.song_count = r.song_count;
            e.total_duration_sec = r.total_dur;
            dir_entries_.push_back(std::move(e));
        }
        if (settings_.sort_as == 0) {
            std::sort(dir_entries_.begin(), dir_entries_.end(), [](const DirEntry& a, const DirEntry& b) {
                return lower(a.name) < lower(b.name);
            });
        } else if (settings_.sort_as == 1) {
            std::sort(dir_entries_.begin(), dir_entries_.end(), [](const DirEntry& a, const DirEntry& b) {
                return lower(a.name) > lower(b.name);
            });
        }
        return;
    }

    // Inside a specific folder: aggregate direct child subfolders + direct files.
    const std::string cur_canon = canonical_dir_key(dir_current_path_);
    std::unordered_map<std::string, size_t> subdir_idx;
    std::vector<DirEntry> dirs;
    std::vector<DirEntry> files;

    {
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (const auto& t : all_local_tracks_) {
            std::string tc = canonical_dir_key(t.path);
            std::string rel;
            if (!path_has_dir_prefix(tc, cur_canon, rel)) continue;

            double dur = -1.0;
            std::string artist = t.folder_artist;
            RowMeta rm;
            if (row_meta_cache_.peek(t.path.string(), rm)) {
                dur = rm.duration_sec;
                if (!rm.artist.empty()) artist = rm.artist;
            }

            size_t slash = rel.find('/');
            if (slash != std::string::npos) {
                std::string child = rel.substr(0, slash);
                auto sit = subdir_idx.find(child);
                if (sit == subdir_idx.end()) {
                    DirEntry d;
                    d.is_dir = true;
                    d.name = child;
                    d.path = fs::path(dir_current_path_) / child;
                    d.song_count = 1;
                    d.total_duration_sec = (dur > 0.0) ? dur : 0.0;
                    subdir_idx[child] = dirs.size();
                    dirs.push_back(std::move(d));
                } else {
                    auto& d = dirs[sit->second];
                    ++d.song_count;
                    if (dur > 0.0) d.total_duration_sec += dur;
                }
            } else {
                DirEntry f;
                f.is_dir = false;
                f.name = t.title;
                f.path = t.path;
                f.folder_artist = artist;
                f.duration_sec = dur;
                files.push_back(std::move(f));
            }
        }
    }

    if (settings_.sort_as == 0) {
        std::sort(dirs.begin(), dirs.end(), [](const DirEntry& a, const DirEntry& b) {
            return lower(a.name) < lower(b.name);
        });
        std::sort(files.begin(), files.end(), [](const DirEntry& a, const DirEntry& b) {
            return lower(a.name) < lower(b.name);
        });
    } else if (settings_.sort_as == 1) {
        std::sort(dirs.begin(), dirs.end(), [](const DirEntry& a, const DirEntry& b) {
            return lower(a.name) > lower(b.name);
        });
        std::sort(files.begin(), files.end(), [](const DirEntry& a, const DirEntry& b) {
            return lower(a.name) > lower(b.name);
        });
    }
    // sort_as == 2 ("abc" / discovery): keep discovery order (folders first, then files).

    dir_entries_.reserve(dirs.size() + files.size());
    for (auto& d : dirs) dir_entries_.push_back(std::move(d));
    for (auto& f : files) dir_entries_.push_back(std::move(f));
}

void App::open_selected_dir_entry() {
    if (dir_entries_.empty() || selected_ < 0 || selected_ >= static_cast<int>(dir_entries_.size())) return;
    const auto& entry = dir_entries_[selected_];
    if (entry.is_dir) {
        dir_history_.push_back({dir_current_path_, selected_, scroll_});
        dir_current_path_ = entry.path.string();
        selected_ = 0;
        scroll_ = 0;
        rebuild_dir_entries();
    } else {
        start_local_track({entry.name, entry.path, entry.folder_artist});
    }
}

void App::go_back_dir() {
    if (!dir_history_.empty()) {
        DirHistoryFrame prev = std::move(dir_history_.back());
        dir_history_.pop_back();
        dir_current_path_ = std::move(prev.path);
        rebuild_dir_entries();
        if (!dir_entries_.empty()) {
            selected_ = std::clamp(prev.selected, 0, static_cast<int>(dir_entries_.size()) - 1);
            scroll_ = std::clamp(prev.scroll, 0, selected_);
        } else {
            selected_ = 0;
            scroll_ = 0;
        }
    } else if (!dir_current_path_.empty()) {
        dir_current_path_.clear();
        selected_ = 0;
        scroll_ = 0;
        rebuild_dir_entries();
    }
}

// Applied only when browsing with no active search query -- a fuzzy
// search's relevance ranking always wins over the manual sort mode.
// Duration isn't a sort option (yet): most rows only get a real duration
// once they've been lazily probed for display, so sorting by it up front
// would show mostly-unprobed rows in an arbitrary order until the
// background resolver catches up.
void App::apply_local_sort(std::vector<LocalTrack>& tracks) const {
    if (settings_.sort_as == 0) {
        std::stable_sort(tracks.begin(), tracks.end(), [](const LocalTrack& a, const LocalTrack& b) {
            return lower(a.title) < lower(b.title);
        });
    } else if (settings_.sort_as == 1) {
        std::stable_sort(tracks.begin(), tracks.end(), [](const LocalTrack& a, const LocalTrack& b) {
            return lower(a.title) > lower(b.title);
        });
    }
    // sort_as == 2 ("abc" / discovery): leave as scanned -- no-op
}

void App::refresh_local_view() {
    local_view_ = filter_and_rank_local(last_local_query_);
    // Folder filter (HKeyFilterForFolder) stacks on top of the search/sort
    // result rather than replacing it, so filtering-by-folder while a
    // search is active narrows to just that folder's matches.
    if (!folder_filter_.empty()) {
        std::vector<LocalTrack> filtered;
        filtered.reserve(local_view_.size());
        for (auto& t : local_view_) {
            if (t.path.parent_path().string() == folder_filter_) filtered.push_back(t);
        }
        local_view_ = std::move(filtered);
    }
    selected_ = 0;
    scroll_ = 0;
}

// Called on every keystroke while typing in the search box, before
// Enter is pressed — this is the "incremental search" behavior: the
// list updates live as you type instead of only after confirming. Local
// queries get filtered+ranked immediately via the same fuzzy logic
// submit_search() will commit on Enter. An "s:" (online search) prefix
// is left alone here — firing a network request on every keystroke
// would be wasteful and slow, so online search still only fires on
// Enter — but the view is reset back to whatever it was before '/' was
// pressed so a stale local preview doesn't linger behind the search box
// while an online query is being typed.
void App::update_live_search_preview() {
    std::string buf = search_buffer_;
    while (!buf.empty() && buf.front() == ' ') buf.erase(buf.begin());
    while (!buf.empty() && buf.back() == ' ') buf.pop_back();

    if (buf.size() >= 2 && lower(buf.substr(0, 2)) == "s:") {
        list_source_ = pre_search_list_source_;
        local_view_ = filter_and_rank_local(pre_search_local_query_);
        selected_ = 0;
        scroll_ = 0;
        return;
    }

    list_source_ = ListSource::Local;
    local_view_ = filter_and_rank_local(buf);
    selected_ = 0;
    scroll_ = 0;
}

void App::submit_search() {
    std::string buf = search_buffer_;
    // trim
    while (!buf.empty() && buf.front() == ' ') buf.erase(buf.begin());
    while (!buf.empty() && buf.back() == ' ') buf.pop_back();

    if (buf.size() >= 2 && lower(buf.substr(0, 2)) == "s:") {
        std::string query = buf.substr(2);
        while (!query.empty() && query.front() == ' ') query.erase(query.begin());
        last_online_query_ = query;
        list_source_ = ListSource::Online;
        if (search_in_progress_.load()) {
            status_line_ = "still searching, hang on ...";
            return;
        }
        launch_search_async(query.empty() ? "music" : query);
    } else {
        last_local_query_ = buf;
        list_source_ = ListSource::Local;
        refresh_local_view();
    }
}

// ---------------------------------------------------------------------
// Playback start
// ---------------------------------------------------------------------

void App::write_load_timing_log(const std::string& title, bool is_local, double t_resolve,
                                 double t_probe, double t_total, const std::string& error) {
    const char* home = std::getenv("HOME");
    if (!home) return;
    fs::path dir = fs::path(home) / ".cache" / "mousiki";
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::ofstream log(dir / "load_timing.log", std::ios::app);
    if (!log.is_open()) return;

    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tmv{};
    localtime_r(&now, &tmv);
    char timebuf[32];
    std::strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", &tmv);

    log << timebuf << " track=\"" << title << "\" source=" << (is_local ? "local" : "online");
    if (!is_local) log << " resolve=" << t_resolve << "s";
    // This is now "time to first sound", not "time to fully decoded" —
    // decode itself streams in after this point, off the critical path.
    log << " probe=" << t_probe << "s time_to_playback=" << t_total << "s";
    if (!error.empty()) log << " ERROR=\"" << error << "\"";
    log << "\n";
}

void App::launch_load_async(fs::path local_path, std::string title, std::string artist,
                             std::string location_label, bool is_local, std::string video_id) {
    if (load_thread_.joinable()) load_thread_.join(); // previous job already signaled done, safe to reap
    load_ctrl_.reset();
    load_in_progress_ = true;
    load_ready_ = false;
    load_stage_ = is_local ? 4 : 1;
    load_started_at_ = std::chrono::steady_clock::now();
    if (!is_local) status_line_ = "resolving \"" + title + "\" ...";

    // This thread ONLY resolves (online) and probes metadata/duration —
    // both fast, no full decode. It publishes a result and returns. Full
    // decode runs on a SEPARATE, cancellable joinable thread spawned at
    // the bottom, so switching tracks quickly never blocks here.
    load_thread_ = std::thread([this, local_path, title, artist, location_label, is_local, video_id]() {
        using clock = std::chrono::steady_clock;
        auto t_start = clock::now();
        auto elapsed_s = [](clock::time_point from) {
            return std::chrono::duration<double>(clock::now() - from).count();
        };

        PendingLoad pl;
        pl.title = title;
        pl.artist = artist;
        pl.location_label = location_label;
        pl.is_local = is_local;
        pl.video_id = video_id;

        double t_resolve = 0.0, t_probe = 0.0;

        fs::path path = local_path;
        if (!is_local) {
            load_stage_ = 1;
            auto t0 = clock::now();
            std::string err;
            auto resolved = youtube_.resolve_by_id(video_id, title, artist, &err);
            t_resolve = elapsed_s(t0);
            if (!resolved) {
                pl.error = format_error(ErrorCode::PLY002, "download failed: " + err);
                write_load_timing_log(title, is_local, t_resolve, 0, elapsed_s(t_start), pl.error);
                std::lock_guard<std::mutex> lk(load_mutex_);
                pending_load_ = std::move(pl);
                load_ready_ = true;
                return;
            }
            path = resolved->cached_path;
            pl.title = resolved->title;
            pl.artist = resolved->artist;
        }
        pl.path = path;

        load_stage_ = 4;
        auto t2 = clock::now();
        pl.metadata = probe_metadata(path, pl.title, pl.artist, pl.location_label, &load_ctrl_);
        
        // Ensure lyrics fetch uses the real metadata tags instead of the filename/folder
        if (is_local) {
            if (!pl.metadata.name.empty() && pl.metadata.name != "-") {
                pl.title = pl.metadata.name;
            }
            if (!pl.metadata.artist.empty() && pl.metadata.artist != "-") {
                pl.artist = pl.metadata.artist;
            }
        }
        
        // Reuse duration from probe_metadata() instead of spawning a second ffprobe.
        double duration = pl.metadata.duration_sec;
        if (duration <= 0.0) {
            uint32_t native_dur = probe_duration_native(path);
            duration = native_dur > 0 ? static_cast<double>(native_dur) : probe_duration_seconds(path, &load_ctrl_);
        }
        t_probe = elapsed_s(t2);
        pl.total_sec = duration > 0 ? static_cast<size_t>(duration) : 0;
        if (is_local && (duration > 0.0 || (!pl.metadata.artist.empty() && pl.metadata.artist != "-"))) {
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            std::string key = path.string();
            RowMeta rm;
            row_meta_cache_.get(key, rm);
            if (duration > 0.0) rm.duration_sec = duration;
            if (!pl.metadata.artist.empty() && pl.metadata.artist != "-") rm.artist = pl.metadata.artist;
            row_meta_cache_.put(key, std::move(rm));
            quickstart_dirty_.store(true, std::memory_order_relaxed);
        }

        pl.pcm = std::make_shared<StreamingPcm>();
        pl.pcm->reserve_for_seconds(duration > 0 ? duration : 300.0, 44100);
        pl.success = true;

        write_load_timing_log(pl.title, is_local, t_resolve, t_probe, elapsed_s(t_start), "");

        {
            std::lock_guard<std::mutex> lk(load_mutex_);
            pending_load_ = pl;
            load_ready_ = true;
        }

        // Decode runs on a managed, cancellable, joinable worker thread
        // (start_decode_async) whose subprocess group is terminated and reaped
        // cleanly on track switch or shutdown.
        std::shared_ptr<StreamingPcm> pcm = pl.pcm;
        fs::path decode_path = path;
        std::string wtitle = pl.title, wartist = pl.artist;
        bool waveform_smooth = settings_.waveform_smooth; // captured by value — avoids a cross-thread read of settings_
        int my_wf_epoch = ++waveform_epoch_;
        size_t est_frames = (pl.total_sec > 0)
                                ? pl.total_sec * static_cast<size_t>(std::max(1, pcm->sample_rate))
                                : 0;
        if (!shutting_down_.load(std::memory_order_acquire)) {
            start_decode_async(decode_path, pcm, waveform_smooth, my_wf_epoch, est_frames);
        }
    });
}

void App::lyrics_worker_loop() {
    for (;;) {
        LyricsRequest req;
        {
            std::unique_lock<std::mutex> lk(lyrics_req_mutex_);
            lyrics_cv_.wait(lk, [this]() { return lyrics_worker_stop_ || lyrics_has_pending_; });
            if (lyrics_worker_stop_) return;
            req = std::move(lyrics_pending_req_);
            lyrics_has_pending_ = false;
            lyrics_active_cancel_ = req.cancel;
        }
        if (req.cancel && req.cancel->load(std::memory_order_acquire)) continue;
        LyricsResult r = fetch_synced_lyrics(req.title, req.artist, req.path,
                                             req.force_network, req.cancel.get());
        if (req.cancel && req.cancel->load(std::memory_order_acquire)) continue;
        std::lock_guard<std::mutex> lock(lyrics_mutex_);
        if (req.epoch != lyrics_epoch_.load(std::memory_order_acquire)) continue;
        lyrics_result_ = std::move(r);
        lyrics_ready_.store(true, std::memory_order_release);
    }
}

void App::stop_lyrics_worker() {
    {
        std::lock_guard<std::mutex> lk(lyrics_req_mutex_);
        lyrics_worker_stop_ = true;
        lyrics_has_pending_ = false;
        if (lyrics_active_cancel_) lyrics_active_cancel_->store(true, std::memory_order_release);
        if (lyrics_pending_req_.cancel) lyrics_pending_req_.cancel->store(true, std::memory_order_release);
        ++lyrics_epoch_;
    }
    lyrics_cv_.notify_all();
    if (lyrics_worker_thread_.joinable()) lyrics_worker_thread_.join();
}

void App::launch_lyrics_fetch(std::string title, std::string artist, fs::path path, bool force_network) {
    if (shutting_down_.load(std::memory_order_acquire)) return;
    lyrics_ready_.store(false, std::memory_order_release);
    int my_epoch = ++lyrics_epoch_;
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard<std::mutex> lk(lyrics_req_mutex_);
        if (lyrics_worker_stop_) return;
        if (lyrics_active_cancel_) lyrics_active_cancel_->store(true, std::memory_order_release);
        if (lyrics_pending_req_.cancel) lyrics_pending_req_.cancel->store(true, std::memory_order_release);
        if (!lyrics_worker_thread_.joinable()) {
            lyrics_worker_thread_ = std::thread(&App::lyrics_worker_loop, this);
        }
        lyrics_pending_req_ = LyricsRequest{
            std::move(title), std::move(artist), std::move(path), force_network, my_epoch, std::move(cancel)
        };
        lyrics_has_pending_ = true;
    }
    lyrics_cv_.notify_one();
}

void App::poll_pending_load() {
    if (!load_ready_.load()) return;
    PendingLoad pl;
    {
        std::lock_guard<std::mutex> lk(load_mutex_);
        // BUG FIX #4: clear the flag while still holding load_mutex_ so
        // the load thread cannot race-write pending_load_ again in the
        // window between the copy and the flag reset.
        if (!load_ready_.load()) return; // re-check under lock (spurious wakeup guard)
        pl = pending_load_;
        load_ready_ = false;
    }
    load_in_progress_ = false;
    load_stage_ = 0;

    if (!pl.success) {
        status_line_ = pl.error;
        return;
    }

    // Player::play() stops whatever it was previously playing as its own
    // first step, so no separate explicit stop() call is needed here —
    // and doing it inside play() (below, off the main thread) is what
    // lets this whole switch never touch the main thread.
    cancel_clip_handoff();
    current_pcm_ = pl.pcm;
    total_sec_ = pl.total_sec;
    metadata_ = pl.metadata;
    current_path_ = pl.path;
    current_is_local_ = pl.is_local;
    current_video_id_ = pl.video_id;
    has_track_ = true;
    player_.clear_finished(); // see clear_finished()'s comment — closes the race that caused the double-skip bug
    reset_waveform_state();
    {
        // Keep any partial waveform already published for `pl.pcm` so the
        // very next poll_pending_waveform() picks it up immediately.
        std::lock_guard<std::mutex> lk(waveform_mutex_);
        if (pending_waveform_pcm_ != pl.pcm) {
            waveform_pending_ready_ = false;
        }
    }
    last_lyrics_status_.clear();
    fft_.reset(); // don't let the previous track's spectrum tail linger into this one's first frame

    launch_lyrics_fetch(pl.title, pl.artist, pl.path);

    // This is the whole point of the redesign: play() is handed a
    // StreamingPcm that may have zero frames decoded yet. The audio
    // callback plays silence for anything past what's been decoded and
    // self-corrects the instant more arrives — so sound starts the
    // moment decode produces its first chunk, not after the whole track.
    // Dispatched off the main thread — see launch_device_play_async().
    launch_device_play_async();
    status_line_.clear();
}

void App::request_decode_cancel() {
    std::shared_ptr<DecodeControl> ctrl;
    {
        std::lock_guard<std::mutex> lk(decode_ctrl_mutex_);
        ctrl = decode_control_;
    }
    if (ctrl) ctrl->request_cancel();
}

void App::stop_decode_thread() {
    std::lock_guard<std::mutex> lk(decode_lifecycle_mutex_);
    request_decode_cancel();
    if (decode_thread_.joinable()) decode_thread_.join();
    {
        std::lock_guard<std::mutex> clk(decode_ctrl_mutex_);
        decode_control_.reset();
    }
}

void App::start_decode_async(fs::path decode_path, std::shared_ptr<StreamingPcm> pcm,
                             bool waveform_smooth, int my_wf_epoch, size_t est_frames,
                             int handoff_gen_match) {
    std::lock_guard<std::mutex> lk(decode_lifecycle_mutex_);
    request_decode_cancel();
    if (decode_thread_.joinable()) decode_thread_.join();
    if (shutting_down_.load(std::memory_order_acquire)) {
        pcm->decode_done.store(true);
        return;
    }

    auto ctrl = std::make_shared<DecodeControl>();
    {
        std::lock_guard<std::mutex> clk(decode_ctrl_mutex_);
        decode_control_ = ctrl;
    }
    decode_thread_ = std::thread(
        [this, decode_path = std::move(decode_path), pcm = std::move(pcm),
         waveform_smooth, my_wf_epoch, est_frames, handoff_gen_match, ctrl]() {
            StreamingWaveformBuilder builder(4096, est_frames, waveform_smooth);
            stream_decode_ffmpeg(
                decode_path, *pcm,
                [&](const float* samples, size_t count) {
                    if (ctrl->is_cancelled()) return;
                    if (handoff_gen_match >= 0 && handoff_gen_match != handoff_gen_.load()) return;
                    if (my_wf_epoch != waveform_epoch_.load()) return;
                    if (builder.push_samples(samples, count)) {
                        publish_waveform_update(pcm, my_wf_epoch, builder.build_envelope(),
                                                builder.decoded_fraction());
                    }
                },
                ctrl.get());

            if (!ctrl->is_cancelled() && !pcm->decode_failed.load() &&
                (handoff_gen_match < 0 || handoff_gen_match == handoff_gen_.load()) &&
                my_wf_epoch == waveform_epoch_.load()) {
                auto envelope = WaveformQuantizer::generate_high_res_envelope(
                    pcm->snapshot(), 4096, waveform_smooth);
                publish_waveform_update(pcm, my_wf_epoch, std::move(envelope), 1.0f);
            }
        });
}

void App::device_worker_loop() {
    for (;;) {
        DevicePlayRequest req;
        {
            std::unique_lock<std::mutex> lk(device_req_mutex_);
            device_cv_.wait(lk, [this]() { return device_worker_stop_ || device_has_pending_; });
            if (device_worker_stop_) return;
            req = std::move(device_pending_req_);
            device_has_pending_ = false;
        }
        std::lock_guard<std::mutex> dlk(device_mutex_);
        if (shutting_down_.load(std::memory_order_acquire) || req.gen != device_gen_.load()) {
            continue;
        }
        player_.play(std::move(req.pcm), req.start_sec, req.vol, &fft_, req.start_paused);
    }
}

void App::stop_device_worker() {
    {
        std::lock_guard<std::mutex> lk(device_req_mutex_);
        device_worker_stop_ = true;
        device_has_pending_ = false;
        device_pending_req_.pcm.reset();
        ++device_gen_;
    }
    device_cv_.notify_all();
    if (device_thread_.joinable()) device_thread_.join();
}

void App::launch_device_play_async(bool start_paused) {
    if (shutting_down_.load(std::memory_order_acquire)) return;
    int my_gen = ++device_gen_;
    auto pcm = current_pcm_;
    int vol = muted_ ? 0 : (player_.volume() > 0 ? player_.volume() : pre_mute_volume_);
    double start_sec = resume_start_sec_;
    resume_start_sec_ = 0.0;

    {
        std::lock_guard<std::mutex> lk(device_req_mutex_);
        if (device_worker_stop_) return;
        if (!device_thread_.joinable()) {
            device_thread_ = std::thread(&App::device_worker_loop, this);
        }
        device_pending_req_ = DevicePlayRequest{std::move(pcm), vol, my_gen, start_sec, start_paused};
        device_has_pending_ = true;
    }
    device_cv_.notify_one();
}

void App::publish_waveform_update(const std::shared_ptr<StreamingPcm>& pcm, int epoch,
                                  std::vector<float> envelope, float decoded_fraction) {
    if (envelope.empty()) return;
    std::lock_guard<std::mutex> lk(waveform_mutex_);
    if (epoch != waveform_epoch_.load()) return;
    pending_waveform_envelope_ = std::move(envelope);
    pending_waveform_fraction_ = std::clamp(decoded_fraction, 0.0f, 1.0f);
    pending_waveform_epoch_ = epoch;
    pending_waveform_pcm_ = pcm;
    waveform_pending_ready_ = true;
}

void App::reset_waveform_state() {
    waveform_envelope_.clear();
    waveform_display_levels_.clear();
    waveform_reveal_front_ = 0.0f;
    waveform_decoded_fraction_ = 0.0f;
    waveform_ready_ = false;
}

void App::poll_pending_waveform() {
    if (!waveform_pending_ready_.load()) return;
    std::vector<float> envelope;
    float frac = 0.0f;
    {
        std::lock_guard<std::mutex> lk(waveform_mutex_);
        if (pending_waveform_epoch_ != waveform_epoch_.load() ||
            pending_waveform_pcm_ != current_pcm_) {
            if (pending_waveform_epoch_ < waveform_epoch_.load()) {
                waveform_pending_ready_ = false;
            }
            return;
        }
        envelope = std::move(pending_waveform_envelope_);
        frac = pending_waveform_fraction_;
        pending_waveform_pcm_.reset();
        waveform_pending_ready_ = false;
    }
    waveform_envelope_ = std::move(envelope);
    waveform_decoded_fraction_ = std::max(waveform_decoded_fraction_, frac);
    waveform_ready_ = true;
}

int App::progress_wave_width(int total_width) const {
    const int button_content_w = 9;
    const int button_total_w = button_content_w + 4; // "│ X │"
    int side_panel_w = settings_.element_dummy_buttons ? (button_total_w * 3) : 38;
    int main_total_w = std::max(24, total_width - side_panel_w);
    return main_total_w - 4;
}

void App::advance_waveform_animation(int wave_w) {
    if (!waveform_ready_ || waveform_envelope_.empty() || wave_w <= 0) return;
    auto targets = WaveformQuantizer::resample_for_ui(waveform_envelope_, wave_w);
    int unlocked = (waveform_decoded_fraction_ >= 0.999f)
                       ? wave_w
                       : static_cast<int>(
                             std::ceil(waveform_decoded_fraction_ * static_cast<float>(wave_w)));
    float front_step = (wave_w > 80) ? std::min(2.0f, static_cast<float>(wave_w) / 80.0f) : 1.0f;
    WaveformQuantizer::step_progressive_levels(waveform_display_levels_, targets,
                                               waveform_reveal_front_, unlocked, front_step);
}

void App::launch_search_async(const std::string& query) {
    if (search_thread_.joinable()) search_thread_.join();
    search_in_progress_ = true;
    search_ready_ = false;
    status_line_ = "searching online for \"" + query + "\" ...";

    search_thread_ = std::thread([this, query]() {
        auto results = online_.search(query);
        std::lock_guard<std::mutex> lk(search_mutex_);
        pending_search_results_ = std::move(results);
        search_ready_ = true;
    });
}

void App::poll_pending_search() {
    if (!search_ready_.load()) return;
    std::vector<OnlineResult> results;
    {
        std::lock_guard<std::mutex> lk(search_mutex_);
        results = std::move(pending_search_results_);
    }
    search_ready_ = false;
    search_in_progress_ = false;

    online_view_ = std::move(results);
    selected_ = 0;
    scroll_ = 0;
    status_line_ = online_view_.empty() ? "no online results" : "";
}

void App::play_selected() {
    if (is_dir_v2_active()) {
        open_selected_dir_entry();
        return;
    }
    size_t list_len = (list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size();
    if (list_len == 0 || selected_ < 0 || selected_ >= static_cast<int>(list_len)) return;
    if (list_source_ == ListSource::Local) start_local_track(local_view_[selected_]);
    else start_online_track(online_view_[selected_]);
}

// Plays the track at `idx` in the current list source directly, without
// touching selected_/scroll_ at all -- the hover cursor is a browsing
// concept, "what's playing" is a playback concept, and they used to get
// conflated (play_relative() would drag the cursor along to wherever
// playback moved). If you're hovering track A while track F plays and
// you skip forward, the next track (G) should just start playing --
// your cursor should still be on A, not silently dragged to G. Only
// play_selected() (an explicit Enter-on-the-hovered-row action) is
// supposed to make cursor and playback coincide; everything else that
// moves playback goes through this instead.
void App::play_at_list_index(int idx) {
    size_t list_len = (list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size();
    if (idx < 0 || idx >= static_cast<int>(list_len)) return;
    if (list_source_ == ListSource::Local) start_local_track(local_view_[idx]);
    else start_online_track(online_view_[idx]);
}

int App::current_track_list_index() const {
    if (!has_track_) return -1;
    if (list_source_ == ListSource::Local) {
        if (!current_is_local_) return -1; // playing an online track while browsing the local list
        for (size_t i = 0; i < local_view_.size(); ++i) {
            if (local_view_[i].path == current_path_) return static_cast<int>(i);
        }
        return -1;
    } else {
        if (current_is_local_) return -1; // playing a local track while browsing online results
        for (size_t i = 0; i < online_view_.size(); ++i) {
            if (online_view_[i].video_id == current_video_id_) return static_cast<int>(i);
        }
        return -1;
    }
}

void App::play_relative(int delta, int precomputed_base) {
    size_t list_len = (list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size();
    if (list_len == 0) return;
    // Relative to what's actually *playing*, not wherever the hover
    // cursor happens to be sitting -- falls back to the hover cursor
    // only when there's no sensible "current" position in this list
    // (nothing playing yet, or what's playing is from a different
    // source/isn't in this view at all). Either way, only playback
    // moves -- see play_at_list_index()'s comment for why selected_/
    // scroll_ are deliberately left untouched here.
    int base = (precomputed_base != kNoPrecomputedBase) ? precomputed_base : current_track_list_index();
    if (base < 0) base = selected_;
    int target = std::clamp(base + delta, 0, static_cast<int>(list_len) - 1);
    play_at_list_index(target);
}

void App::play_relative_random(int precomputed_base) {
    size_t list_len = (list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size();
    if (list_len == 0) return;
    if (list_len == 1) { play_at_list_index(0); return; }
    static std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(0, static_cast<int>(list_len) - 1);
    int base = (precomputed_base != kNoPrecomputedBase) ? precomputed_base : current_track_list_index();
    if (base < 0) base = selected_;
    int next;
    do { next = dist(rng); } while (next == base);
    play_at_list_index(next);
}

void App::play_next_from_queue() {
    // Shuffle: pick a random queue item instead of strictly FIFO order.
    // Repeat Queue: rotate the played item to the back instead of
    // discarding it, so the whole queue loops indefinitely rather than
    // draining to empty. Both apply here (not just to library playback)
    // -- this is exactly the "queue mode won't respect shuffle or
    // repeat" bug: previously advance_track()'s queue branch always did
    // plain FIFO regardless of play_mode.
    int idx = 0;
    if (settings_.play_mode == 2 /*shuffle*/ && queue_.size() > 1) {
        static std::mt19937 rng(std::random_device{}());
        std::uniform_int_distribution<int> dist(0, static_cast<int>(queue_.size()) - 1);
        idx = dist(rng);
    }
    QueueItem item = queue_[idx];
    queue_.erase(queue_.begin() + idx);
    if (settings_.play_mode == 4 /*repeat queue*/) {
        queue_.push_back(item); // rotate to the back instead of discarding -- keeps the queue looping
    }
    if (queue_selected_ >= idx && queue_selected_ > 0) --queue_selected_; // index shifted down by the erase
    clamp_queue_selected();
    if (item.is_local) {
        LocalTrack t{fs::path(item.local_path).stem().string(), item.local_path, item.artist};
        start_local_track(t);
    } else {
        OnlineResult r{item.video_id, item.title, item.artist};
        start_online_track(r);
    }
}

void App::advance_track() {
    // Captured *before* clearing has_track_ below: current_track_list_
    // index() requires has_track_ still be true to identify anything,
    // and has_track_ has to be cleared here regardless (run()'s main
    // loop only polls player_.finished() while has_track_ is true --
    // leaving it set would make this get called again every frame,
    // repeatedly skipping further, while the next track's async load is
    // still in flight). Passing this through explicitly is what lets
    // sequential/shuffle auto-advance still resolve "next" from the
    // track that actually just finished rather than falling back to
    // wherever the hover cursor happens to be sitting.
    int base_idx = current_track_list_index();
    has_track_ = false;

    // Repeat: keep replaying whatever just finished -- whether it came
    // from the queue or the library -- without touching the queue or
    // advancing through any list at all. Stop: don't auto-advance into
    // anything, queue or not. Both apply uniformly regardless of the
    // queue's state now -- previously these were only ever consulted
    // once the queue was already empty, which was the other half of the
    // "queue mode won't respect repeat" bug.
    if (settings_.play_mode == 1 /*loop*/) {
        launch_device_play_async(); // same track, already fully decoded, no reload needed
        has_track_ = true;
        player_.clear_finished();
        return;
    }
    if (settings_.play_mode == 3 /*stop*/) {
        return; // leave has_track_ false, no auto-advance -- queue or not
    }

    // The queue always takes priority over the library — it's an
    // explicit user-built-up-next list.
    if (!queue_.empty()) {
        play_next_from_queue();
        return;
    }

    switch (settings_.play_mode) {
        case 2: // shuffle
            play_relative_random(base_idx);
            break;
        default: // list (sequential) -- also where Repeat Queue (4) lands
                 // once the queue's actually empty; there's nothing left
                 // to "repeat queue" without one, so it just falls back
                 // to normal sequential playback.
            play_relative(1, base_idx);
            break;
    }
}

char App::play_mode_letter() const {
    switch (settings_.play_mode) {
        case 1: return 'R';  // repeat (loop current track)
        case 2: return 'S';  // shuffle
        case 3: return 'O';  // stop (play, then stop -- not "S", shuffle already owns that)
        case 4: return 'Q';  // repeat queue
        default: return 'L'; // list (normal sequential)
    }
}

void App::queue_add_selected() {
    if (is_dir_v2_active()) {
        if (dir_entries_.empty() || selected_ < 0 || selected_ >= static_cast<int>(dir_entries_.size())) return;
        const auto& entry = dir_entries_[selected_];
        if (!entry.is_dir) {
            queue_.push_back({true, entry.name, entry.folder_artist, entry.path, ""});
            clamp_queue_selected();
            log_event("added to queue");
            return;
        }
        std::string prefix = canonical_dir_key(entry.path);
        std::vector<LocalTrack> matches;
        for (const auto& t : all_local_tracks_) {
            std::string rel;
            if (path_has_dir_prefix(canonical_dir_key(t.path), prefix, rel)) {
                matches.push_back(t);
            }
        }
        std::sort(matches.begin(), matches.end(), [](const LocalTrack& a, const LocalTrack& b) {
            return lower(a.title) < lower(b.title);
        });
        for (const auto& t : matches) {
            queue_.push_back({true, t.title, t.folder_artist, t.path, ""});
        }
        clamp_queue_selected();
        log_event("queued " + std::to_string(matches.size()) + " songs from " + entry.name);
        return;
    }
    size_t list_len = (list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size();
    if (list_len == 0 || selected_ < 0 || selected_ >= static_cast<int>(list_len)) return;
    if (list_source_ == ListSource::Local) {
        const auto& t = local_view_[selected_];
        queue_.push_back({true, t.title, t.folder_artist, t.path, ""});
    } else {
        const auto& r = online_view_[selected_];
        queue_.push_back({false, r.title, r.uploader, {}, r.video_id});
    }
    clamp_queue_selected();
}

void App::queue_remove_last() {
    if (!queue_.empty()) queue_.pop_back();
    clamp_queue_selected();
}

void App::clamp_queue_selected() {
    if (queue_.empty()) { queue_selected_ = 0; queue_scroll_ = 0; return; }
    queue_selected_ = std::clamp(queue_selected_, 0, static_cast<int>(queue_.size()) - 1);
    if (queue_selected_ >= queue_scroll_ + list_visible_rows_) queue_scroll_ = queue_selected_ - list_visible_rows_ + 1;
    if (queue_selected_ < queue_scroll_) queue_scroll_ = queue_selected_;
}

void App::queue_remove_hovering() {
    if (queue_.empty() || queue_selected_ < 0 || queue_selected_ >= static_cast<int>(queue_.size())) return;
    queue_.erase(queue_.begin() + queue_selected_);
    clamp_queue_selected();
}

void App::queue_move_hovering(int dir) {
    if (queue_.empty()) return;
    int target = queue_selected_ + dir;
    if (target < 0 || target >= static_cast<int>(queue_.size())) return; // already at an edge
    std::swap(queue_[queue_selected_], queue_[target]);
    queue_selected_ = target;
    clamp_queue_selected();
}

// ---------------------------------------------------------------------
// Autosave / session snapshot
// ---------------------------------------------------------------------

SnapshotData App::build_snapshot() const {
    SnapshotData snap;
    snap.play_mode = settings_.play_mode;
    snap.muted = muted_;
    // Save the *real* volume, not the forced-0 muted value, so unmuting
    // next session restores to what it actually was, not silence.
    snap.volume = muted_ ? pre_mute_volume_ : player_.volume();

    if (has_track_) {
        snap.has_now_playing = true;
        snap.now_playing.is_local = current_is_local_;
        snap.now_playing.path = current_is_local_ ? current_path_.string() : std::string();
        snap.now_playing.video_id = current_is_local_ ? std::string() : current_video_id_;
        snap.now_playing.title = metadata_.name;
        snap.now_playing.artist = metadata_.artist;
        snap.position_sec = current_elapsed_sec();
    }

    for (const auto& item : queue_) {
        SnapshotTrack t;
        t.is_local = item.is_local;
        t.path = item.is_local ? item.local_path.string() : std::string();
        t.video_id = item.is_local ? std::string() : item.video_id;
        t.title = item.title;
        t.artist = item.artist;
        snap.queue.push_back(std::move(t));
    }

    // Hover cursor -- independent of now_playing (see
    // current_track_list_index()'s comment in app.h). Online results
    // are a fresh search every session, so only a local-list cursor is
    // actually meaningful to restore -- see restore_snapshot().
    snap.cursor_is_local = (list_source_ == ListSource::Local);
    snap.cursor_index = selected_;
    snap.cursor_scroll = scroll_;

    return snap;
}

void App::restore_snapshot(const SnapshotData& snap, bool load_track) {
    settings_.play_mode = std::clamp(snap.play_mode, 0, 4);
    // Apply the saved volume first, then re-apply mute on top of it --
    // mirrors what pressing 'x' does at runtime (force 0, remember the
    // real value), just seeded from the snapshot instead of live state.
    pre_mute_volume_ = std::clamp(snap.volume, 0, 100);
    player_.set_volume(pre_mute_volume_);
    if (snap.muted) {
        player_.set_volume(0);
        muted_ = true;
    }

    queue_.clear();
    for (const auto& t : snap.queue) {
        queue_.push_back({t.is_local, t.title, t.artist, t.is_local ? fs::path(t.path) : fs::path(), t.video_id});
    }
    clamp_queue_selected();

    bool missing_local_track = false;
    std::string missing_local_title;
    if (load_track && snap.has_now_playing) {
        resume_start_sec_ = std::max(0.0, snap.position_sec);
        if (snap.now_playing.is_local) {
            fs::path p(snap.now_playing.path);
            std::error_code ec;
            if (!p.empty() && fs::exists(p, ec) && fs::is_regular_file(p, ec)) {
                LocalTrack t{p.stem().string(), p, snap.now_playing.artist};
                start_local_track(t);
                log_event("resuming: " + t.title);
            } else {
                resume_start_sec_ = 0.0; // file's gone -- handle after cursor restore below
                missing_local_track = true;
                missing_local_title = !snap.now_playing.title.empty() ? snap.now_playing.title
                                                                      : p.stem().string();
            }
        } else if (!snap.now_playing.video_id.empty()) {
            OnlineResult r{snap.now_playing.video_id, snap.now_playing.title, snap.now_playing.artist};
            start_online_track(r);
        } else {
            resume_start_sec_ = 0.0;
        }
    }

    // Cursor restore happens last and independent of now_playing/queue --
    // it's a browsing-position concept, not a playback one. Only
    // restored when it was pointing at the local list (see the field's
    // comment in snapshot.h); an online-list cursor is left at the
    // default since there's no saved search to put it back into.
    // list_visible_rows_ hasn't been computed from the real terminal
    // yet at this point in startup (that only happens once render_frame
    // runs its first frame), so scroll_ is clamped against a
    // conservative bound here -- the normal up/down-key scroll-follow
    // logic will correct it on the first actual navigation regardless.
    if (snap.cursor_is_local && !local_view_.empty()) {
        selected_ = std::clamp(snap.cursor_index, 0, static_cast<int>(local_view_.size()) - 1);
        scroll_ = std::clamp(snap.cursor_scroll, 0, selected_);
    }

    if (missing_local_track) {
        handle_missing_handoff_track(missing_local_title, /*after_clip=*/false);
    }
}

void App::maybe_autosave() {
    if (!settings_.autosave_enabled) return;
    double delay = std::max(1, settings_.autosave_delay_sec);
    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - last_autosave_at_).count();
    if (elapsed < delay) return;

    last_autosave_at_ = std::chrono::steady_clock::now();
    save_snapshot(build_snapshot());
    autosave_pulse_active_ = true;
    autosave_pulse_started_at_ = last_autosave_at_;
    ConsoleLog::instance().log_basic("autosaved session snapshot");
}

std::string App::autosave_indicator_glyph() const {
    if (!settings_.autosave_enabled || !settings_.autosave_indicator) return "";

    double t = autosave_pulse_active_
             ? std::chrono::duration<double>(std::chrono::steady_clock::now() - autosave_pulse_started_at_).count()
             : kAutosavePulseSeconds + 1.0; // idle -- well past the pulse window

    std::string glyph = settings_.autosave_chr.empty() ? "\u2022" : settings_.autosave_chr;

    if (settings_.autosave_indicator_type == 0) {
        // blink: appear/disappear twice (4 half-cycles) right after a
        // save, then settle back to hidden until the next one.
        if (t >= kAutosavePulseSeconds) return ""; // idle: hidden between saves
        int half_cycle = static_cast<int>(t / (kAutosavePulseSeconds / 4.0));
        bool visible = (half_cycle % 2) == 0;
        return visible ? glyph : " ";
    }

    // color: always visible, pulses C1 -> C2 -> C1 (heartbeat) right
    // after a save, then settles to a steady C1.
    std::string c1 = ansi_for(settings_.autosave_c1.empty() ? settings_.border_color : settings_.autosave_c1, false);
    std::string c2 = ansi_for(settings_.autosave_c2.empty() ? settings_.visualizer_color : settings_.autosave_c2, false);
    if (t >= kAutosavePulseSeconds) return c1 + glyph + "\x1b[0m"; // idle: steady C1
    // Two full heartbeats across the pulse window: C1->C2->C1->C2->C1.
    double phase = std::fmod(t, kAutosavePulseSeconds / 2.0) / (kAutosavePulseSeconds / 2.0); // 0..1 within each half-beat
    bool towards_c2 = phase < 0.5;
    return (towards_c2 ? c2 : c1) + glyph + "\x1b[0m";
}

// ---------------------------------------------------------------------
// Bulk add (paste a YouTube playlist link while Queue is focused)
// ---------------------------------------------------------------------

void App::launch_bulk_add_async(const std::string& url) {
    if (bulk_add_thread_.joinable()) bulk_add_thread_.join();
    bulk_add_in_progress_ = true;
    bulk_add_ready_ = false;
    bulk_add_thread_ = std::thread([this, url]() {
        BulkAddResult res;
        res.items = online_.list_playlist(url, &res.error);
        res.success = res.error.empty() && !res.items.empty();
        std::lock_guard<std::mutex> lk(bulk_add_mutex_);
        pending_bulk_add_ = std::move(res);
        bulk_add_ready_ = true;
    });
}

void App::poll_pending_bulk_add() {
    if (!bulk_add_ready_.load()) return;
    BulkAddResult res;
    {
        std::lock_guard<std::mutex> lk(bulk_add_mutex_);
        if (!bulk_add_ready_.load()) return;
        res = std::move(pending_bulk_add_);
        bulk_add_ready_ = false;
    }
    bulk_add_in_progress_ = false;
    if (bulk_add_thread_.joinable()) bulk_add_thread_.join();

    if (!res.success) {
        status_line_ = res.error.empty() ? "couldn't load that playlist" : res.error;
        return; // stay in Mode::BulkAdd, phase 1 -- let the person edit the link and retry
    }

    // Enter phase 2: show the checklist rather than committing
    // immediately. Starts fully de-selected -- "SELECT" is meant for
    // picking your own favorites out of the playlist, so nothing is
    // pre-starred; "ALL" (the "a" key) still adds every fetched track
    // regardless of star state, unaffected by this default.
    pending_bulk_add_ = std::move(res);
    bulk_add_selected_.assign(pending_bulk_add_.items.size(), false);
    bulk_add_cursor_ = 0;
    bulk_add_scroll_ = 0;
    bulk_add_results_ready_ = true;
    status_line_.clear();
}

void App::commit_bulk_add(bool all) {
    int added = 0;
    for (size_t i = 0; i < pending_bulk_add_.items.size(); ++i) {
        if (!all && (i >= bulk_add_selected_.size() || !bulk_add_selected_[i])) continue;
        const auto& item = pending_bulk_add_.items[i];
        queue_.push_back({false, item.title, item.uploader, {}, item.video_id});
        ++added;
    }
    clamp_queue_selected();
    log_event("added " + std::to_string(added) + " track" + (added == 1 ? "" : "s") + " to queue");

    mode_ = Mode::Browse;
    bulk_add_results_ready_ = false;
    bulk_add_buffer_.clear();
    pending_bulk_add_ = BulkAddResult{};
    bulk_add_selected_.clear();
    bulk_add_cursor_ = 0;
    bulk_add_scroll_ = 0;
}

// Tab layout: 0=Colors, 1=On/Off, 2=Animation, 3=Reference, 4=About App.
// Reference-tab rows map to specific well-known hotkey action keys in
// settings_.hotkeys (a plain string->string map already), so they don't
// need their own struct fields the way Colors/On-Off/Animation do.
static const char* kRefHotkeyNames[] = {
    "HKeySetting", "HKeyNavigateUp", "HKeyNavigateDown", "HKeyPlay", "HKeyPlayNextSong",
    "HKeyPlayPreviousSong", "HKeyCyclePlayMode", "HKeySearch",
    "HKeySearchOnline", "HKeyQuit",
    // Appended so the newer default hotkeys are editable/rebindable from
    // the Settings > Reference tab too, not just settable via config.txt.
    "HKeySeekForward", "HKeySeekBackward", "HKeyIncreaseVolume", "HKeyDecreaseVolume",
    "HKeyAddHoveringSongToQueue", "HKeyRemoveHoveringSongFromQueue", "HKeySwitchBetweenCards",
    "HKeyFilterForFolder", "HKeyClearFilter", "HKeyDownloadStream",
    "HKeyRefreshUi", "HKeyConsole", "HKeyToggleMute", "HKeyCheatsheet", "HKeyRetryLyrics",
};
static constexpr int kRefRowCount = 25;

std::string* App::color_field_ptr(int row, int col) {
    switch (row) {
        case 0: return col == 0 ? &settings_.border_color : &settings_.border_color_bottom;
        case 1: return col == 0 ? &settings_.disk_color : &settings_.disk_color_end;
        case 2: return col == 0 ? &settings_.meta_key_color : &settings_.meta_val_color;
        case 3: return col == 0 ? &settings_.visualizer_color : &settings_.visualizer_color_end;
        case 4: return col == 0 ? &settings_.progress_played_color : &settings_.progress_remaining_color;
        case 5: return col == 0 ? &settings_.list_color : &settings_.list_inactive_bg_color;
        case 6: return col == 0 ? &settings_.list_playing_color : &settings_.list_playing_bg_color;
        case 7: return col == 0 ? &settings_.list_cursor_color : &settings_.list_cursor_bg_color;
        case 8: return col == 0 ? &settings_.queue_color : &settings_.queue_inactive_bg_color;
        case 9: return col == 0 ? &settings_.queue_playing_color : &settings_.queue_playing_bg_color;
        case 10: return col == 0 ? &settings_.queue_cursor_color : &settings_.queue_cursor_bg_color;
        case 11: return col == 0 ? &settings_.inactive_line_color : &settings_.inactive_line_bg_color;
        case 12: return col == 0 ? &settings_.active_line_color : &settings_.active_line_bg_color;
        case 13: return col == 0 ? &settings_.active_word_color : &settings_.active_word_bg_color;
        default: return nullptr;
    }
}

int App::settings_max_row() const {
    // Matches get_max_row(): SCHEMA.size() - 1 for each tab, extended for
    // the Reference tab's appended font-map rows and the About tab's
    // scrollable text (both computed dynamically, not hardcoded, so they
    // track the actual font_map/about_app_lines content).
    switch (settings_tab_) {
        case 0: return 13; // COLOR_SCHEMA: 14 rows
        case 1: return 6;  // ONOFF_SCHEMA: 7 rows
        case 2: return 9;  // ANIM_SCHEMA: 10 rows
        case 3: {
            int letters = 0;
            for (char c = 'A'; c <= 'Z'; ++c) if (settings_.font_map.count(c)) ++letters;
            return kRefRowCount + letters - 1; // 11 hotkeys + N font-map rows
        }
        case 4: {
            int MAX_Y = std::max(term_rows_ - 2, 10);
            int visible = std::max(1, MAX_Y - 3);
            int total = static_cast<int>(settings_.about_app_lines.size());
            return std::max(0, total - visible); // scroll range, not a field cursor
        }
        default: return 0;
    }
}

std::string App::settings_get_value(int row, int col) const {
    // Matches getVal(k): config value if set, else the hardcoded default
    // for the 7 keys that have one, else "___" (unset). Colors format
    // their own "___"-equivalent as "none" at render time instead.
    if (settings_tab_ == 0) {
        std::string* p = const_cast<App*>(this)->color_field_ptr(row, col);
        return p ? *p : "";
    }
    if (settings_tab_ == 1) {
        bool v = false;
        switch (row) {
            case 0: v = settings_.element_disk; break;
            case 1: v = settings_.element_dummy_buttons; break;
            case 2: v = settings_.element_queue; break;
            case 3: v = settings_.element_waveform; break;
            case 4: v = settings_.element_lyrics; break;
            case 5: v = settings_.element_lyrics_placeholder_ball; break;
            case 6: v = settings_.element_visualizer; break;
        }
        return v ? "true" : "false";
    }
    if (settings_tab_ == 2) {
        switch (row) {
            case 0: return std::to_string(settings_.visualizer_fluidity);
            case 1: return settings_.waveform_smooth ? "smooth" : "raw";
            case 2: return std::to_string(settings_.disk_rotation_speed).substr(0, 4);
            case 3: {
                static const char* names[] = {"list", "loop", "shuffle", "stop", "repeat queue"};
                return names[std::clamp(settings_.play_mode, 0, 4)];
            }
            case 4: return std::to_string(settings_.visualizer_degradation_speed);
            case 5: return std::to_string(settings_.visualizer_viscosity);
            case 6: return settings_.lyrics_alignment == 1 ? "left" : settings_.lyrics_alignment == 2 ? "right" : "center";
            case 7: {
                static const char* names[] = {"full", "word by word", "letter by letter", "active line only", "active word only", "line by line"};
                return names[std::clamp(settings_.lyrics_animation, 0, 5)];
            }
            case 8: return settings_.listing_style == 2 ? "new" : "legacy";
            case 9: return settings_.sort_as == 0 ? "a-z" : settings_.sort_as == 1 ? "z-a" : "discovery";
        }
    }
    if (settings_tab_ == 3 && row >= 0 && row < kRefRowCount) {
        auto it = settings_.hotkeys.find(kRefHotkeyNames[row]);
        return it != settings_.hotkeys.end() ? it->second : "";
    }
    return "";
}

// Matches g_options: the fixed value lists that Left/Right cycles
// through. Empty return = not cyclable (Colors and Reference rows,
// exactly like the reference's g_options map has no entries for those).
std::vector<std::string> App::settings_options_for(int tab, int row) const {
    if (tab == 1) return {"true", "false"};
    if (tab == 2) {
        switch (row) {
            case 0: return {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
            case 1: return {"raw", "smooth"};
            case 2: return {"0.01", "0.05", "0.10", "0.17", "0.25", "0.50", "0.75", "1.00"};
            case 3: return {"list", "loop", "shuffle", "stop", "repeat queue"};
            case 4: return {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
            case 5: return {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
            case 6: return {"left", "center", "right"};
            case 7: return {"full", "word by word", "line by line", "letter by letter", "active line only", "active word only"};
            case 8: return {"legacy", "new"};
            case 9: return {"a-z", "z-a", "discovery"};
        }
    }
    return {};
}

// Matches g_config[k] = edit_buffer -- stored close to verbatim, no
// clamping. A bool/enum field that doesn't recognize the typed text
// just leaves the setting unchanged, since there's no way to store
// arbitrary text in a typed field the way the reference's string map can.
void App::settings_commit_edit() {
    const std::string& buf = color_edit_buffer_;
    auto to_lower = [](std::string v) { for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return v; };

    if (settings_tab_ == 0) {
        std::string* p = color_field_ptr(settings_row_, settings_col_);
        if (p) *p = buf;
    } else if (settings_tab_ == 1) {
        std::string v = to_lower(buf);
        bool is_true = (v == "true"), is_false = (v == "false");
        if (!is_true && !is_false) return;
        switch (settings_row_) {
            case 0: settings_.element_disk = is_true; break;
            case 1: settings_.element_dummy_buttons = is_true; break;
            case 2: settings_.element_queue = is_true; break;
            case 3: settings_.element_waveform = is_true; break;
            case 4: settings_.element_lyrics = is_true; break;
            case 5: settings_.element_lyrics_placeholder_ball = is_true; break;
            case 6: settings_.element_visualizer = is_true; break;
        }
    } else if (settings_tab_ == 2) {
        std::string v = to_lower(buf);
        switch (settings_row_) {
            case 0: try { settings_.visualizer_fluidity = std::stoi(buf); } catch (...) {} break;
            case 1: settings_.waveform_smooth = (v == "smooth"); break;
            case 2: try { settings_.disk_rotation_speed = std::stod(buf); } catch (...) {} break;
            case 3: settings_.play_mode = (v == "loop") ? 1 : (v == "shuffle") ? 2 : (v == "stop") ? 3 : (v == "repeat queue") ? 4 : 0; break;
            case 4: try { settings_.visualizer_degradation_speed = std::stoi(buf); } catch (...) {} break;
            case 5: try { settings_.visualizer_viscosity = std::stoi(buf); } catch (...) {} break;
            case 6: settings_.lyrics_alignment = (v == "left") ? 1 : (v == "right") ? 2 : 0; break;
            case 7:
                if (v == "word by word") settings_.lyrics_animation = 1;
                else if (v == "letter by letter") settings_.lyrics_animation = 2;
                else if (v == "active line only") settings_.lyrics_animation = 3;
                else if (v == "active word only") settings_.lyrics_animation = 4;
                else if (v == "line by line") settings_.lyrics_animation = 5;
                else settings_.lyrics_animation = 0;
                break;
            case 8:
                if (v == "2" || v == "new") settings_.listing_style = 2;
                else if (v == "1" || v == "legacy") settings_.listing_style = 1;
                else break;
                dir_current_path_.clear();
                dir_history_.clear();
                if (settings_.listing_style == 2) {
                    rebuild_dir_entries();
                    selected_ = 0;
                    scroll_ = 0;
                } else {
                    refresh_local_view();
                }
                break;
            case 9:
                if (v == "az" || v == "a-z") settings_.sort_as = 0;
                else if (v == "za" || v == "z-a") settings_.sort_as = 1;
                else if (v == "abc" || v == "discovery") settings_.sort_as = 2;
                else break;
                if (settings_.listing_style == 2) {
                    rebuild_dir_entries();
                    selected_ = 0;
                    scroll_ = 0;
                } else {
                    refresh_local_view();
                }
                break;
        }
    } else if (settings_tab_ == 3 && settings_row_ >= 0 && settings_row_ < kRefRowCount) {
        settings_.hotkeys[kRefHotkeyNames[settings_row_]] = buf;
    }
}

// Matches cycle_option(): find the current value's index in its options
// list and step by `dir`, wrapping. No-op if this row has no options
// list at all.
void App::settings_cycle(int dir) {
    auto opts = settings_options_for(settings_tab_, settings_row_);
    if (opts.empty()) return;
    std::string cur = settings_get_value(settings_row_, 0);
    int idx = -1;
    for (size_t i = 0; i < opts.size(); ++i) if (opts[i] == cur) { idx = static_cast<int>(i); break; }
    idx = (idx == -1) ? 0 : (idx + dir + static_cast<int>(opts.size())) % static_cast<int>(opts.size());
    color_edit_buffer_ = opts[idx];
    settings_commit_edit();
    status_line_ = "TOGGLED -> " + opts[idx];
    if (settings_tab_ == 2 && settings_row_ == 1) recompute_waveform_for_current_track();
}

void App::open_settings() {
    settings_backup_ = settings_;
    settings_backup_valid_ = true;
    settings_session_dirty_ = false;
    mode_ = Mode::Settings;
    settings_tab_ = 0;
    settings_row_ = 0;
    settings_col_ = 0;
}

void App::handle_settings_key(int key) {
    if (mode_ == Mode::ColorEdit) {
        if (key == 27) { mode_ = Mode::Settings; return; } // cancel, discard buffer
        if (key == '\r' || key == '\n') {
            std::string key_name = (settings_tab_ == 3 && settings_row_ >= 0 && settings_row_ < kRefRowCount)
                                  ? kRefHotkeyNames[settings_row_] : "";
            // Hotkey overlap fix: if this is a Reference-tab hotkey being
            // rebound and the typed key is already owned by a different
            // action, reject the commit instead of silently creating a
            // collision where two actions fire on the same key. Clear the
            // buffer, force a redraw, and stay in ColorEdit mode so the
            // user can just repeat entry with a different key -- same
            // flow as a normal edit, just not accepted yet.
            if (!key_name.empty()) {
                std::string conflict = hotkey_conflict(color_edit_buffer_, key_name);
                if (!conflict.empty()) {
                    status_line_ = "KEY \"" + color_edit_buffer_ + "\" ALREADY USED BY " + conflict + " -- try another key";
                    color_edit_buffer_.clear();
                    force_redraw_ = true;
                    return; // stay in ColorEdit: redraw and repeat
                }
            }
            settings_commit_edit();
            settings_session_dirty_ = true;
            status_line_ = key_name.empty() ? "UPDATED" : ("UPDATED " + key_name);
            mode_ = Mode::Settings;
            return;
        }
        if (key == 127 || key == 8) { if (!color_edit_buffer_.empty()) color_edit_buffer_.pop_back(); return; }
        if (key >= 32 && key < 127 && color_edit_buffer_.size() < 18) color_edit_buffer_ += static_cast<char>(key);
        return;
    }

    if (key == 9) { // Tab
        settings_tab_ = (settings_tab_ + 1) % kSettingsTabCount;
        settings_row_ = 0;
        settings_col_ = 0;
        return;
    }
    // Explicit spec: 's' saves AND exits; Esc/q rolls back in-memory edits
    // and leaves settings_dirty_ untouched.
    if (key == 's' || key == 'S') {
        save_settings(settings_);
        settings_dirty_ = false;
        settings_session_dirty_ = false;
        settings_backup_valid_ = false;
        status_line_ = "SAVED";
        mode_ = Mode::Browse;
        return;
    }
    if (key == 27 || key == 'q' || key == 'Q') {
        if (settings_backup_valid_) {
            const bool smooth_changed = (settings_.waveform_smooth != settings_backup_.waveform_smooth);
            const bool view_changed = (settings_.listing_style != settings_backup_.listing_style) ||
                                      (settings_.sort_as != settings_backup_.sort_as);
            settings_ = settings_backup_;
            settings_backup_valid_ = false;
            settings_session_dirty_ = false;
            if (view_changed) {
                dir_current_path_.clear();
                dir_history_.clear();
                if (is_dir_v2_active()) {
                    rebuild_dir_entries();
                    selected_ = 0;
                    scroll_ = 0;
                } else {
                    refresh_local_view();
                }
            }
            if (smooth_changed) recompute_waveform_for_current_track();
        }
        mode_ = Mode::Browse;
        return;
    }
    if (settings_tab_ == 4) {
        // About App: no fields to edit, but Up/Down still scroll the text.
        if (key == KEY_UP) { if (settings_row_ > 0) --settings_row_; return; }
        if (key == KEY_DOWN) { if (settings_row_ < settings_max_row()) ++settings_row_; return; }
        return;
    }

    if (key == '\r' || key == '\n') {
        if (settings_tab_ == 3 && settings_row_ >= kRefRowCount) return; // font-map rows are read-only display
        color_edit_buffer_ = settings_get_value(settings_row_, settings_col_);
        mode_ = Mode::ColorEdit;
        return;
    }
    if (key == KEY_UP) { if (settings_row_ > 0) --settings_row_; return; }
    if (key == KEY_DOWN) { if (settings_row_ < settings_max_row()) ++settings_row_; return; }
    if (key == KEY_RIGHT) {
        if (settings_tab_ == 0) { if (color_field_ptr(settings_row_, 1)) settings_col_ = 1; }
        else settings_cycle(1);
        return;
    }
    if (key == KEY_LEFT) {
        if (settings_tab_ == 0) settings_col_ = 0;
        else settings_cycle(-1);
        return;
    }
}

void App::start_local_track(const LocalTrack& track) {
    if (load_in_progress_.load()) { status_line_ = "still loading the previous track ..."; return; }
    cancel_clip_handoff();
    fs::path parent = track.path.parent_path().filename();
    launch_load_async(track.path, track.title, track.folder_artist == "-" ? "" : track.folder_artist,
                       parent.string() + "/", /*is_local=*/true, /*video_id=*/"");
}

void App::start_online_track(const OnlineResult& result) {
    if (load_in_progress_.load()) { status_line_ = "still loading the previous track ..."; return; }
    cancel_clip_handoff();
    // Pass "" for artist so the lyrics search queries just the YouTube video title
    // (which usually contains "Artist - Song Name" perfectly), instead of appending the channel name.
    launch_load_async({}, result.title, "", "youtube", /*is_local=*/false, result.video_id);
}

// ---------------------------------------------------------------------
// Input handling
// ---------------------------------------------------------------------

void App::handle_key(int key) {
    if (key == 0) return;
    startup_user_interacted_ = true;

    if (mode_ == Mode::ColorEdit || mode_ == Mode::Settings) {
        handle_settings_key(key);
        return;
    }

    if (mode_ == Mode::Console) {
        // ESC, or the console hotkey again, closes it. Anything else is
        // ignored -- this is a read-only log view.
        int console_key = hotkey_string_to_key(settings_.hotkey("HKeyConsole"));
        bool is_console_key = (console_key != 0) &&
                              (key == console_key ||
                               (console_key >= 'a' && console_key <= 'z' &&
                                key == std::toupper(static_cast<unsigned char>(console_key))));
        if (key == 27 || is_console_key) mode_ = Mode::Browse;
        return;
    }

    if (mode_ == Mode::Cheatsheet) {
        if (key == 27 || resolve_hotkey_action(key) == "HKeyCheatsheet") mode_ = Mode::Browse;
        return;
    }

    if (mode_ == Mode::BulkAdd) {
        if (key == 27) { // cancel entirely -- discard buffer, results, and selection state
            mode_ = Mode::Browse;
            status_line_.clear();
            bulk_add_buffer_.clear();
            bulk_add_results_ready_ = false;
            pending_bulk_add_ = BulkAddResult{};
            bulk_add_selected_.clear();
            return;
        }

        if (bulk_add_results_ready_) {
            // --- Phase 2: navigate/star the fetched checklist. ---
            int total = static_cast<int>(pending_bulk_add_.items.size());
            if (key == KEY_UP && total > 0) {
                bulk_add_cursor_ = std::max(0, bulk_add_cursor_ - 1);
                if (bulk_add_cursor_ < bulk_add_scroll_) bulk_add_scroll_ = bulk_add_cursor_;
                return;
            }
            if (key == KEY_DOWN && total > 0) {
                bulk_add_cursor_ = std::min(total - 1, bulk_add_cursor_ + 1);
                if (bulk_add_cursor_ >= bulk_add_scroll_ + kBulkAddVisibleRows) bulk_add_scroll_ = bulk_add_cursor_ - kBulkAddVisibleRows + 1;
                return;
            }
            if (key == ' ' && total > 0) { // toggle star on the hovered row
                if (bulk_add_cursor_ < static_cast<int>(bulk_add_selected_.size())) {
                    bulk_add_selected_[bulk_add_cursor_] = !bulk_add_selected_[bulk_add_cursor_];
                }
                return;
            }
            if (key == 'a') { commit_bulk_add(/*all=*/true); return; }        // "ALL"
            if (key == '\r' || key == '\n') { commit_bulk_add(/*all=*/false); return; } // "[SELECT]"
            return;
        }

        // --- Phase 1: typing the link. ---
        if (key == '\r' || key == '\n') {
            if (!bulk_add_buffer_.empty() && !bulk_add_in_progress_.load()) {
                status_line_ = "fetching playlist ...";
                launch_bulk_add_async(bulk_add_buffer_);
            }
            return; // stays open -- poll_pending_bulk_add() moves to phase 2 once the fetch resolves
        }
        if (key == 127 || key == 8) { if (!bulk_add_buffer_.empty()) bulk_add_buffer_.pop_back(); return; }
        if (key >= 32 && key < 127 && bulk_add_buffer_.size() < 200) bulk_add_buffer_ += static_cast<char>(key);
        return;
    }

    if (mode_ == Mode::RetryLyrics) {
        if (key == 27) { mode_ = Mode::Browse; return; } // cancel entirely, nothing submitted

        std::vector<RLField> fields = rl_visible_fields();
        auto cur_pos = std::find(fields.begin(), fields.end(), rl_focus_);
        int idx = (cur_pos != fields.end()) ? static_cast<int>(cur_pos - fields.begin()) : 0;

        if (key == KEY_TAB || key == KEY_DOWN) { // Tab / down -- next field
            idx = (idx + 1) % static_cast<int>(fields.size());
            rl_focus_ = fields[idx];
            return;
        }
        if (key == KEY_UP) { // up -- previous field
            idx = (idx - 1 + static_cast<int>(fields.size())) % static_cast<int>(fields.size());
            rl_focus_ = fields[idx];
            return;
        }
        if (key == '\r' || key == '\n') { rl_submit(); return; } // "enter to fetch", works from any field

        if (bool* b = rl_bool_ptr(rl_focus_)) {
            if (key == ' ') { // toggle -- checkboxes are the only thing Space does anything to
                bool new_val = !*b;
                // Enforce the radio group: turning one of
                // slowed/ultra-slowed/spedup on clears the other two.
                // Reverb/remix/other stay independent of this and of
                // each other.
                if (rl_focus_ == RLField::TypeSlowed || rl_focus_ == RLField::TypeUltraSlowed || rl_focus_ == RLField::TypeSpedup) {
                    rl_slowed_ = rl_ultra_slowed_ = rl_spedup_ = false;
                }
                *b = new_val;
                // Turning RemixText/OtherText off (unchecking) drops
                // them from rl_visible_fields() -- if focus was sitting
                // on one of those now-hidden text fields, land back on
                // the checkbox that just hid it instead of a field that
                // no longer exists in the nav order.
                return;
            }
            return; // typing/backspace do nothing on a checkbox field
        }

        if (std::string* t = rl_text_ptr(rl_focus_)) {
            if (key == 127 || key == 8) { if (!t->empty()) t->pop_back(); return; }
            if (key >= 32 && key < 127 && t->size() < 200) *t += static_cast<char>(key);
            return;
        }
        return;
    }

    if (mode_ == Mode::Search) {
        if (key == 27) {
            // Cancel: put the view back exactly as it was before '/' was
            // pressed, discarding whatever the live preview below was
            // showing.
            list_source_ = pre_search_list_source_;
            last_local_query_ = pre_search_local_query_;
            refresh_local_view();
            mode_ = Mode::Browse;
            return;
        }
        if (key == '\r' || key == '\n') { submit_search(); mode_ = Mode::Browse; return; }
        if (key == 127 || key == 8) {
            if (!search_buffer_.empty()) search_buffer_.pop_back();
            update_live_search_preview();
            return;
        }
        if (key >= 32 && key < 127) {
            search_buffer_ += static_cast<char>(key);
            update_live_search_preview();
            return;
        }
        return;
    }

    // Mode::Browse
    size_t list_len = is_dir_v2_active()
                          ? dir_entries_.size()
                          : ((list_source_ == ListSource::Local) ? local_view_.size() : online_view_.size());

    const std::string action = resolve_hotkey_action(key);
    if (action == "HKeySetting") {
        open_settings();
        return;
    }
    if (action == "HKeySwitchBetweenCards") { // toggle Up/Down + reorder focus between list and queue
        queue_focus_ = !queue_focus_;
        return;
    }
    if (action == "HKeyNavigateUp") {
        if (queue_focus_) {
            if (queue_selected_ > 0) --queue_selected_;
            clamp_queue_selected();
        } else {
            if (selected_ > 0) --selected_;
            if (selected_ < scroll_) scroll_ = selected_;
        }
        return;
    }
    if (action == "HKeyNavigateDown") {
        if (queue_focus_) {
            if (!queue_.empty() && queue_selected_ < static_cast<int>(queue_.size()) - 1) ++queue_selected_;
            clamp_queue_selected();
        } else {
            if (list_len > 0 && selected_ < static_cast<int>(list_len) - 1) ++selected_;
            // BUGFIX: selection could move past the visible window without
            // the window ever following it, leaving the highlighted row
            // invisible below row 8 instead of the list scrolling up.
            if (selected_ >= scroll_ + list_visible_rows_) scroll_ = selected_ - list_visible_rows_ + 1;
        }
        return;
    }
    if (action == "HKeySeekForward") {
        if (has_track_) player_.seek_relative(5.0);
        return;
    }
    if (action == "HKeySeekBackward") {
        // Left Arrow is now isolated from Shift+D at the terminal layer, so
        // seeking works even while the Queue panel is focused.
        if (has_track_) player_.seek_relative(-5.0);
        return;
    }
    if (action == "HKeyTogglePlayPause") {
        if (has_track_) { if (player_.is_paused()) player_.resume(); else player_.pause(); }
        return;
    }
    if (action == "HKeyIncreaseVolume") {
        if (has_track_) player_.set_volume(std::min(100, player_.volume() + 5));
        return;
    }
    if (action == "HKeyDecreaseVolume") {
        if (has_track_) player_.set_volume(std::max(0, player_.volume() - 5));
        return;
    }
    if (action == "HKeyPlayNextSong") {
        // The queue (if any) takes priority, same as auto-advance-on-finish
        // does, and respects Shuffle/Repeat Queue via play_next_from_queue()
        // (a manual skip still always actually skips, though -- Repeat/Stop
        // only govern *automatic* advance, not an explicit next press).
        if (!queue_.empty()) play_next_from_queue();
        else play_relative(1);
        return;
    }
    if (action == "HKeyPlayPreviousSong") {
        // Relative to what's actually playing (see current_track_list_index()),
        // not the hover cursor. No queue equivalent: a FIFO queue has no
        // well-defined "previous" once an item's been consumed.
        play_relative(-1);
        return;
    }
    if (action == "HKeyAddHoveringSongToQueue") {
        // Add hovering song to queue (List focus) -- or, when the Queue panel
        // itself is focused, open the bulk-add panel instead (paste a YouTube
        // playlist link, queue everything in it).
        if (queue_focus_) {
            mode_ = Mode::BulkAdd;
            bulk_add_buffer_.clear();
            bulk_add_results_ready_ = false;
            pending_bulk_add_ = BulkAddResult{};
            bulk_add_selected_.clear();
            bulk_add_cursor_ = 0;
            bulk_add_scroll_ = 0;
            status_line_.clear();
        } else {
            queue_add_selected();
            if (!is_dir_v2_active()) log_event("added to queue");
        }
        return;
    }
    if (action == "HKeyRemoveHoveringSongFromQueue") {
        queue_remove_hovering();
        log_event("removed from queue");
        return;
    }
    if (action == "HKeyCyclePlayMode") {
        settings_.play_mode = (settings_.play_mode + 1) % 5;
        settings_dirty_ = true;
        {
            // Indexed 0=list,1=repeat,2=shuffle,3=stop,4=repeat queue,
            // matching play_mode's own numbering (not cycle order).
            static const char* mode_names[] = {"list", "repeat", "shuffle", "stop", "repeat queue"};
            log_event(std::string("play mode: ") + mode_names[settings_.play_mode]);
        }
        return;
    }
    if (action == "HKeyRefreshUi") {
        force_redraw_ = true;
        log_event("ui refreshed");
        return;
    }
    if (action == "HKeyConsole") {
        mode_ = Mode::Console;
        return;
    }
    if (action == "HKeyToggleMute") {
        if (!muted_) {
            pre_mute_volume_ = player_.volume();
            player_.set_volume(0);
            muted_ = true;
            log_event("muted");
        } else {
            player_.set_volume(pre_mute_volume_);
            muted_ = false;
            log_event("unmuted");
        }
        return;
    }
    if (action == "HKeyCheatsheet") {
        mode_ = Mode::Cheatsheet;
        return;
    }
    if (action == "HKeyFilterForFolder") {
        if (list_source_ == ListSource::Local && !local_view_.empty() &&
            selected_ >= 0 && selected_ < static_cast<int>(local_view_.size())) {
            folder_filter_ = local_view_[selected_].path.parent_path().string();
            refresh_local_view();
            log_event("filtered: " + fs::path(folder_filter_).filename().string());
        }
        return;
    }
    if (action == "HKeyClearFilter") {
        if (!folder_filter_.empty()) {
            folder_filter_.clear();
            refresh_local_view();
            log_event("filter cleared");
        }
        return;
    }
    if (action == "HKeyRetryLyrics") {
        if (has_track_) {
            rl_open_from_current_track();
            mode_ = Mode::RetryLyrics;
        }
        return;
    }
    if (action == "HKeyDownloadStream") {
        if (has_track_) {
            std::string rel_cache;
            const bool in_cache_dir = path_has_dir_prefix(
                canonical_dir_key(current_path_), canonical_dir_key(cache_.cache_dir()), rel_cache);
            if (in_cache_dir || metadata_.location == "youtube") {
                std::string dest_dir;
                if (!settings_.local_music_paths.empty()) {
                    dest_dir = settings_.local_music_paths[0];
                } else {
                    const char* home = std::getenv("HOME");
                    dest_dir = home ? std::string(home) + "/Music" : "./Music";
                }
                std::error_code ec;
                fs::create_directories(dest_dir, ec);

                std::string safe_artist = (metadata_.artist == "-" ? "" : metadata_.artist);
                std::string raw_stem = safe_artist.empty() ? metadata_.name : metadata_.name + " - " + safe_artist;
                std::string filename = CacheManager::sanitize(raw_stem) + current_path_.extension().string();

                fs::path dest_path = fs::path(dest_dir) / filename;
                if (fs::exists(dest_path, ec)) {
                    status_line_ = "already saved: " + dest_path.filename().string();
                } else {
                    fs::copy_file(current_path_, dest_path, fs::copy_options::overwrite_existing, ec);
                    if (!ec) {
                        fs::remove(current_path_, ec);
                        current_path_ = dest_path; // update so sidecar lyrics go to the new folder
                        metadata_.location = dest_dir;
                        status_line_ = "saved to " + dest_path.string();
                        refresh_local_view();
                    } else {
                        status_line_ = "failed to save: " + ec.message();
                    }
                }
            } else {
                status_line_ = "not a cached stream";
            }
        }
        return;
    }
    if (action == "HKeyPlay") {
        play_selected();
        return;
    }
    if (action == "HKeySearch") {
        mode_ = Mode::Search;
        search_buffer_.clear();
        pre_search_list_source_ = list_source_;
        pre_search_local_query_ = last_local_query_;
        return;
    }
    if (action == "HKeyQuit") {
        quit_ = true;
        return;
    }

    // Built-in Browse-mode keys without an HKey* entry (can still be
    // overridden above if explicitly bound to an active HKey* action).
    switch (key) {
        case 'u': case 'U': // move the hovering queue item up (only meaningful once you've Tab'd into the queue)
            queue_move_hovering(-1);
            break;
        case 'D': // Shift+D moves the hovering queue item down (isolated from Left Arrow)
            if (queue_focus_) queue_move_hovering(1);
            break;
        case 'w': case 'W': // toggle waveform style (raw/smooth) directly, without going into Settings
            settings_.waveform_smooth = !settings_.waveform_smooth;
            settings_dirty_ = true;
            recompute_waveform_for_current_track();
            log_event(settings_.waveform_smooth ? "waveform: smooth" : "waveform: raw");
            break;
        case 'r': case 'R': // return to previous directory in dir v2 mode
            if (is_dir_v2_active() && !queue_focus_) {
                go_back_dir();
            }
            break;
        case 'T': // cycle SortAs (a-z -> z-a -> discovery)
            settings_.sort_as = (settings_.sort_as + 1) % 3;
            settings_dirty_ = true;
            if (is_dir_v2_active()) {
                rebuild_dir_entries();
                selected_ = 0;
                scroll_ = 0;
            } else {
                refresh_local_view();
            }
            log_event(std::string("sort: ") + sort_mode_name(settings_.sort_as));
            break;
        case 27: // ESC -- back to the home view: full local library, no
                 // filter, from the top. Same destination regardless of
                 // how buried you are (mid search results, viewing
                 // online results, scrolled deep into the list).
            list_source_ = ListSource::Local;
            last_local_query_.clear();
            folder_filter_.clear();
            if (settings_.listing_style == 2) {
                dir_current_path_.clear();
                dir_history_.clear();
                rebuild_dir_entries();
                selected_ = 0;
                scroll_ = 0;
            } else {
                refresh_local_view();
            }
            status_line_.clear();
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------
// Lazy metadata probing for whatever's currently visible in the list
// ---------------------------------------------------------------------

// This used to call probe_row_meta() here directly — which spawns a real
// ffprobe SUBPROCESS, synchronously, on the render thread, once per
// newly-visible row, every single frame a new row scrolled into view.
// Scroll through a big library quickly (or hit one slow/hanging file —
// weird encode, flaky storage) and the whole UI thread — rendering AND
// input — blocks for however long those subprocess calls take, with no
// way to even press 'q' to get out of it. That's what was crashing the
// whole player.
//
// Fix: use the native in-process binary-header parser (native_duration.h
// — pure pread() syscalls, no subprocess, effectively can't hang) for
// duration here, directly on the render thread — genuinely safe now.
// Anything that parser can't handle (unsupported format, corrupt file)
// gets picked up by a ONE-TIME background sweep (launch_row_meta_resolver,
// started once after the initial scan) that walks the whole library
// sequentially and falls back to ffprobe there — off the main thread
// entirely, never gating rendering or input.
void App::ensure_visible_row_meta() {
    if (list_source_ != ListSource::Local) return;
    for (int i = scroll_; i < std::min<int>(local_view_.size(), scroll_ + list_visible_rows_); ++i) {
        const auto& t = local_view_[i];
        std::string key = t.path.string();
        {
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            if (row_meta_cache_.contains(key)) continue; // already resolved (native path or background sweep)
        }
        uint32_t dur = probe_duration_native(t.path);
        if (dur > 0) {
            RowMeta rm;
            rm.duration_sec = static_cast<double>(dur);
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            row_meta_cache_.put(key, rm);
        }
        // else: leave unresolved — native parsing is cheap enough to just
        // retry next frame, and the background sweep will fill it in via
        // ffprobe regardless, so there's no real cost to not caching a miss.
    }
}

// Re-runs quantization on the already-decoded PCM for whatever's
// currently playing — used when the smooth/raw toggle changes mid-track,
// so the effect shows up right away instead of only on the next track.
// No re-decode needed: current_pcm_ already holds everything decoded so
// far (streaming decode may still be filling it in, hence the acquire
// load of `available` rather than assuming it's complete).
void App::waveform_worker_loop() {
    for (;;) {
        WaveformRequest req;
        {
            std::unique_lock<std::mutex> lk(waveform_req_mutex_);
            waveform_cv_.wait(lk, [this]() { return waveform_worker_stop_ || waveform_has_pending_; });
            if (waveform_worker_stop_) return;
            req = std::move(waveform_pending_req_);
            waveform_has_pending_ = false;
        }
        if (!req.pcm || req.epoch != waveform_epoch_.load(std::memory_order_acquire)) continue;
        std::vector<float> snapshot = req.pcm->snapshot();
        if (snapshot.empty()) continue;
        if (req.epoch != waveform_epoch_.load(std::memory_order_acquire)) continue;
        auto envelope = WaveformQuantizer::generate_high_res_envelope(snapshot, 4096, req.smooth);
        publish_waveform_update(req.pcm, req.epoch, std::move(envelope), 1.0f);
    }
}

void App::stop_waveform_worker() {
    {
        std::lock_guard<std::mutex> lk(waveform_req_mutex_);
        waveform_worker_stop_ = true;
        waveform_has_pending_ = false;
        waveform_pending_req_.pcm.reset();
        ++waveform_epoch_;
    }
    waveform_cv_.notify_all();
    if (waveform_thread_.joinable()) waveform_thread_.join();
}

void App::recompute_waveform_for_current_track() {
    if (!has_track_ || !current_pcm_ || shutting_down_.load(std::memory_order_acquire)) return;
    std::shared_ptr<StreamingPcm> pcm = current_pcm_;
    bool smooth = settings_.waveform_smooth;
    int my_epoch = ++waveform_epoch_;
    {
        std::lock_guard<std::mutex> lk(waveform_req_mutex_);
        if (waveform_worker_stop_) return;
        if (!waveform_thread_.joinable()) {
            waveform_thread_ = std::thread(&App::waveform_worker_loop, this);
        }
        waveform_pending_req_ = WaveformRequest{std::move(pcm), smooth, my_epoch};
        waveform_has_pending_ = true;
    }
    waveform_cv_.notify_one();
}

void App::stop_row_meta_resolver() {
    std::lock_guard<std::mutex> lk(row_meta_lifecycle_mutex_);
    row_meta_ctrl_.request_cancel();
    if (row_meta_thread_.joinable()) row_meta_thread_.join();
    row_meta_resolver_started_.store(false, std::memory_order_release);
}

void App::launch_row_meta_resolver() {
    if (shutting_down_.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lifecycle_lk(row_meta_lifecycle_mutex_);
    if (row_meta_resolver_started_.exchange(true)) return;
    std::vector<fs::path> paths;
    paths.reserve(all_local_tracks_.size());
    {
        std::lock_guard<std::mutex> lk(row_meta_mutex_);
        for (const auto& t : all_local_tracks_) {
            RowMeta rm;
            if (row_meta_cache_.peek(t.path.string(), rm) && rm.duration_sec > 0.0) continue;
            paths.push_back(t.path);
        }
    }
    if (paths.empty()) {
        row_meta_resolver_started_.store(false, std::memory_order_release);
        return;
    }

    row_meta_ctrl_.reset();
    row_meta_thread_ = std::thread([this, paths = std::move(paths)]() {
        for (const auto& p : paths) {
            if (shutting_down_.load(std::memory_order_acquire) || row_meta_ctrl_.is_cancelled()) break;
            std::string key = p.string();
            {
                std::lock_guard<std::mutex> lk(row_meta_mutex_);
                RowMeta existing;
                if (row_meta_cache_.peek(key, existing) && existing.duration_sec > 0.0) continue;
            }
            RowMeta rm = probe_row_meta(p, &row_meta_ctrl_);
            if (shutting_down_.load(std::memory_order_acquire) || row_meta_ctrl_.is_cancelled()) break;
            std::lock_guard<std::mutex> lk(row_meta_mutex_);
            row_meta_cache_.put(key, rm);
            if (rm.duration_sec > 0.0 || !rm.artist.empty()) {
                quickstart_dirty_.store(true, std::memory_order_relaxed);
            }
        }
    });
}

// ---------------------------------------------------------------------
// Panel builders
// ---------------------------------------------------------------------

std::vector<std::string> App::build_metadata_panel(int total_width) const {
    const int inner = total_width - 4;
    const int disk_w = settings_.element_disk ? disk_.width() : 0;
    const int panel_h = disk_.height();
    
    std::string sep = "  " + settings_.meta_separator + "  ";
    int sep_w = display_width(sep);
    const int fixed_extra = settings_.element_disk ? sep_w : 2;

    int avail = std::max(10, inner - disk_w - fixed_extra);
    int meta_w = avail;
    int lyrics_w = 0;
    if (settings_.element_lyrics) {
        meta_w = std::min(42, std::max(10, avail - 10));
        meta_w = std::min(meta_w, avail);
        lyrics_w = std::max(0, avail - meta_w);
    }

    std::vector<std::string> disk_frame;
    if (settings_.element_disk) {
        disk_frame = disk_.frame(angle_);
        while (static_cast<int>(disk_frame.size()) < panel_h) disk_frame.emplace_back(std::string(disk_w, ' '));
        for (size_t row_i = 0; row_i < disk_frame.size(); ++row_i) {
            float t = disk_frame.size() > 1 ? static_cast<float>(row_i) / static_cast<float>(disk_frame.size() - 1) : 0.0f;
            std::string disk_end = settings_.disk_color_end;
            std::string row_ansi = gradient_ansi(settings_.disk_color, disk_end, t);
            disk_frame[row_i] = row_ansi + disk_frame[row_i] + "\x1b[0m";
        }
    }

    double elapsed = current_elapsed_sec();
    fft_.set_fluidity(settings_.visualizer_fluidity);
    fft_.set_degradation_speed(settings_.visualizer_degradation_speed);
    fft_.set_viscosity(settings_.visualizer_viscosity);

    // meta content rows
    std::vector<std::string> meta_rows(panel_h, std::string());
    bool viz_rows_colored = false;
    std::vector<int> bars; // computed once below, reused by the sphere visualizer fallback further down
    if (has_track_) {
        std::string k_col = settings_.meta_key_color.empty() ? ansi_for(settings_.list_color) : ansi_for(settings_.meta_key_color);
        std::string v_col = settings_.meta_val_color.empty() ? ansi_for(settings_.list_color) : ansi_for(settings_.meta_val_color);
        auto kv = [&](int row, const std::string& label, const std::string& value) {
            std::string mapped_label = remap_glyphs(label, settings_);
            std::string mapped_val = remap_glyphs(value, settings_);
            int avail_v = std::max(0, meta_w - 12);
            std::string l_pad = pad_right(mapped_label, 10);
            std::string v_tr = truncate_str(mapped_val, avail_v);
            std::string plain = l_pad + ": " + v_tr;
            std::string ansi = k_col + l_pad + "\x1b[0m" + ": " + v_col + v_tr + "\x1b[0m";
            ansi += std::string(std::max(0, meta_w - display_width(plain)), ' ');
            meta_rows[row] = ansi;
        };
        kv(1, "Name", metadata_.name);
        kv(2, "Artist", metadata_.artist);
        kv(3, "year", metadata_.year);
        kv(4, "sampling", metadata_.sampling);
        kv(5, "type", metadata_.type);
        kv(6, "format", metadata_.format);
        kv(7, "file size", metadata_.file_size);
        kv(8, "location", metadata_.location);
        if (!metadata_.extra_label.empty()) kv(9, metadata_.extra_label, metadata_.extra_value);

        // Real spectrum visualizer (KISS FFT), not a copy of the progress
        // bar's RMS envelope. Three rows (levels 0..12, 4 sub-cells each)
        // anchored to the bottom of the metadata panel so bars have room
        // to move and breathe across all three layers.
        if (settings_.element_visualizer && panel_h >= FftVisualizer::kLayers) {
            int viz_w = std::min(meta_w, 48);
            bars = fft_.compute_bars(viz_w, viz_dt_);
            std::string viz_top, viz_mid, viz_bottom;
            int nbars = static_cast<int>(bars.size());
            for (int i = 0; i < nbars; ++i) {
                int level = bars[i];
                float t = nbars > 1 ? static_cast<float>(i) / static_cast<float>(nbars - 1) : 0.0f;
                std::string bar_ansi;
                if (!settings_.viz_center_color.empty()) {
                    bar_ansi = multi_stop_gradient_ansi(settings_.viz_left_color, settings_.viz_center_color, settings_.viz_right_color, t);
                } else {
                    bar_ansi = gradient_ansi(settings_.visualizer_color, settings_.visualizer_color_end, t);
                }
                viz_bottom += bar_ansi;
                viz_bottom += fft_glyph(std::clamp(level, 0, 4));
                viz_mid += bar_ansi;
                viz_mid += fft_glyph(std::clamp(level - 4, 0, 4));
                viz_top += bar_ansi;
                viz_top += fft_glyph(std::clamp(level - 8, 0, 4));
            }
            viz_top += "\x1b[0m";
            viz_mid += "\x1b[0m";
            viz_bottom += "\x1b[0m";
            if (viz_w < meta_w) {
                std::string tail(meta_w - viz_w, ' ');
                viz_top += tail;
                viz_mid += tail;
                viz_bottom += tail;
            }
            meta_rows[panel_h - 3] = viz_top;
            meta_rows[panel_h - 2] = viz_mid;
            meta_rows[panel_h - 1] = viz_bottom;
            viz_rows_colored = true;
        } else {
            bars = fft_.compute_bars(48, viz_dt_);
        }
    } else {
        meta_rows[0] = "no track loaded - press / to search, Enter to play";
    }
    for (int i = 0; i < static_cast<int>(meta_rows.size()); ++i) {
        if (meta_rows[i].empty()) {
            meta_rows[i] = std::string(meta_w, ' ');
        } else if (!has_track_ && i == 0) {
            meta_rows[i] = pad_right(meta_rows[i], meta_w);
        }
        // all other rows (kv data, visualizer) are already perfectly padded
        // by their respective builders, and padding them again would miscount 
        // their ANSI color escapes as visible columns, truncating them.
    }

    // lyrics window: word-wrapped, center-aligned, word-level highlight on
    // the active line — windowed so the active line's wrapped block is
    // always vertically centered, blank-padded at the edges.
    std::vector<std::string> lyric_rows(panel_h, std::string(lyrics_w, ' '));
    bool lyrics_avail = false;
    bool has_multi_agent = false;
    std::vector<LyricLine> lines_copy;
    std::string lyrics_status;
    {
        std::lock_guard<std::mutex> lock(lyrics_mutex_);
        if (lyrics_ready_) {
            lines_copy = lyrics_result_.lines;
            has_multi_agent = lyrics_result_.has_multi_agent;
            lyrics_status = lyrics_result_.message;
            lyrics_avail = !lines_copy.empty();
        } else if (has_track_) {
            lyrics_status = "fetching lyrics ...";
        }
    }

    if (!lyrics_avail) {
        // A status message ("fetching...", "no lyrics found", etc.) is
        // only shown for the first 10s after it appears — after that the
        // sphere gets the whole panel to itself instead of a permanently
        // stuck caption line. Each distinct message content gets its own
        // fresh 10s window (so "fetching..." showing, then later
        // changing to "no lyrics found", each get their moment) rather
        // than one timer for the whole track.
        if (lyrics_status != last_lyrics_status_) {
            last_lyrics_status_ = lyrics_status;
            lyrics_status_shown_at_ = std::chrono::steady_clock::now();
        }
        double status_age = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - lyrics_status_shown_at_).count();
        bool show_caption = status_age < 10.0 && !lyrics_status.empty();

        if (has_track_ && lyrics_w >= 6 && panel_h >= 3 && settings_.element_lyrics_placeholder_ball) {
            // Fill the panel with the audio-reactive sphere instead of
            // leaving it blank — reuses `bars` (already computed for the
            // main spectrum strip above, same frame) rather than running
            // a second independent audio analysis.
            int sphere_rows_h = show_caption ? panel_h - 1 : panel_h;
            auto sphere_rows = sphere_.render(lyrics_w, sphere_rows_h, bars, viz_dt_);
            std::string sphere_ansi = gradient_ansi(settings_.visualizer_color, settings_.visualizer_color_end, 0.5f);
            for (int i = 0; i < static_cast<int>(sphere_rows.size()) && i < panel_h; ++i) {
                lyric_rows[i] = sphere_ansi + pad_right(sphere_rows[i], lyrics_w) + "\x1b[0m";
            }
            if (show_caption) {
                int pad = std::max(0, (lyrics_w - display_width(lyrics_status)) / 2);
                lyric_rows[panel_h - 1] = pad_right(std::string(pad, ' ') + lyrics_status, lyrics_w);
            }
        } else if (show_caption) {
            int pad = std::max(0, (lyrics_w - display_width(lyrics_status)) / 2);
            lyric_rows[0] = pad_right(std::string(pad, ' ') + lyrics_status, lyrics_w);
        }
    } else {
        lyric_rows = render_lyrics_panel(lines_copy, has_multi_agent, elapsed, lyrics_w, panel_h, settings_);
    }

    // --- assemble bordered block ---
    // NOTE: lyric_rows may contain ANSI color codes (word-highlighting),
    // so this assembles rows by direct concatenation of pre-padded pieces
    // rather than routing through box_line()/pad_right() — those count
    // UTF-8 codepoints for width, and ANSI escape bytes would be
    // miscounted as visible columns, throwing off alignment. Every piece
    // here (disk_frame/meta_rows/lyric_rows) is already padded to its own
    // exact width, so the concatenation is guaranteed to equal `inner`.
    std::vector<std::string> out;
    std::string border_ansi = ansi_for(settings_.border_color, false);
    std::string border_ansi_bottom = ansi_for(settings_.border_color_bottom, false);
    out.push_back(box_top("", total_width, border_ansi));

    std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
    std::string sep_ansi = ansi_for(settings_.border_color, false) + sep + "\x1b[0m";
    for (int row = 0; row < panel_h; ++row) {
        std::string content = "";
        if (settings_.element_disk) {
            content += disk_frame[row] + sep_ansi;
        } else {
            content += "  ";
        }
        content += meta_rows[row];
        if (settings_.element_lyrics) {
            content += lyric_rows[row];
        }
        out.push_back(bar + " " + content + " " + bar);
    }

    out.push_back(box_bottom(total_width, "", border_ansi_bottom));
    return out;
}

std::vector<std::string> App::build_progress_panel(int total_width) const {
    const int button_content_w = 9;
    const int button_total_w = button_content_w + 4; // "│ X │"
    int side_panel_w = settings_.element_dummy_buttons ? (button_total_w * 3) : 38;
    int main_total_w = std::max(24, total_width - side_panel_w);
    int wave_w = progress_wave_width(total_width);

    double elapsed = current_elapsed_sec();
    int active_cols = (total_sec_ > 0) ? static_cast<int>((elapsed / static_cast<double>(total_sec_)) * wave_w) : 0;
    active_cols = std::clamp(active_cols, 0, wave_w);

    std::string color_played = ansi_for(settings_.progress_played_color);
    std::string color_unplayed = ansi_for(settings_.progress_remaining_color);
    std::string color_reset = "\x1b[0m";

    std::string top_wave, mid_wave, bot_wave;
    for (int i = 0; i < wave_w; ++i) {
        int level = (waveform_ready_ && i < static_cast<int>(waveform_display_levels_.size()))
                        ? std::clamp(waveform_display_levels_[i], 0, 5)
                        : 0;
        BrailleColumn col = WaveformQuantizer::get_column(level);
        if (i == 0) {
            std::string c = (i < active_cols) ? color_played : color_unplayed;
            top_wave += c; mid_wave += c; bot_wave += c;
        } else if (i == active_cols) {
            top_wave += color_unplayed; mid_wave += color_unplayed; bot_wave += color_unplayed;
        }
        top_wave += col.top; mid_wave += col.mid; bot_wave += col.bot;
    }
    top_wave += color_reset; mid_wave += color_reset; bot_wave += color_reset;

    // Generic fallback bar for when the waveform element is switched
    // off: a plain "[#####-------]" fill on the middle row, blank above
    // and below it, instead of leaving the panel showing a stray braille
    // waveform on two of its three rows (top_wave/mid_wave used to render
    // unconditionally regardless of this setting -- only the bottom row
    // respected the toggle, which is the "turning off waveform doesn't
    // actually turn it off" bug).
    std::string generic_blank(wave_w, ' ');
    std::string generic_bar;
    if (!settings_.element_waveform) {
        int inner_w = std::max(0, wave_w - 2); // account for the '[' and ']'
        int filled = (total_sec_ > 0) ? static_cast<int>((elapsed / static_cast<double>(total_sec_)) * inner_w) : 0;
        filled = std::clamp(filled, 0, inner_w);
        generic_bar = "[" + color_played + std::string(filled, '#') + color_reset
                     + color_unplayed + std::string(inner_w - filled, '-') + color_reset + "]";
    }

    std::string border_ansi = ansi_for(settings_.border_color, false);
    std::string border_ansi_bottom = ansi_for(settings_.border_color_bottom, false);
    // Buttons (<<< PLAY >>>) and the volume bar now match the border
    // color rather than the separate (and, for these two elements,
    // effectively unused/inert) button_color field.
    std::string button_ansi = border_ansi;

    auto button_mid = [&](const std::string& text) {
        std::string centered = button_ansi + center_pad(text, button_content_w) + "\x1b[0m";
        std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
        return bar + " " + centered + " " + bar;
    };
    std::string play_label = (has_track_ && player_.is_paused()) ? "PLAY" : (has_track_ ? "PAUSE" : "PLAY");

    std::vector<std::string> out;
    if (settings_.element_dummy_buttons) {
        out.push_back(box_top("PROGRESS BAR", main_total_w, border_ansi)
                      + box_top("", button_total_w, border_ansi) + box_top("", button_total_w, border_ansi)
                      + box_top("", button_total_w, border_ansi));
    } else {
        out.push_back(box_top("PROGRESS BAR", main_total_w, border_ansi));
    }
    
    std::string row1_content = settings_.element_waveform ? top_wave : generic_blank;
    std::string row2_content = settings_.element_waveform ? mid_wave : generic_bar;
    std::string row3_content = settings_.element_waveform ? bot_wave : generic_blank;

    std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
    if (settings_.element_dummy_buttons) {
        out.push_back(bar + " " + row1_content + " " + bar
                      + button_mid("<<<") + button_mid(play_label) + button_mid(">>>"));
        out.push_back(bar + " " + row2_content + " " + bar
                      + box_bottom(button_total_w, "", border_ansi_bottom) + box_bottom(button_total_w, "", border_ansi_bottom)
                      + box_bottom(button_total_w, "", border_ansi_bottom));
    } else {
        out.push_back(bar + " " + row1_content + " " + bar);
        out.push_back(bar + " " + row2_content + " " + bar);
    }

    int vol = player_.volume();
    int vol_hashes = (vol * 20) / 100;
    // "#" (filled) matches the waveform's played color, "-" (empty)
    // matches its unplayed/remaining color -- color_played/color_unplayed
    // are already computed above from progress_played_color/
    // progress_remaining_color for the waveform itself, reused here so
    // the volume bar visually reads as the same kind of fill. The
    // "VOLUME BAR:[...]" label and brackets use the border color, same
    // as the buttons above.
    std::string vol_bar_colored = color_played + std::string(vol_hashes, '#') + "\x1b[0m"
                                 + color_unplayed + std::string(20 - vol_hashes, '-') + "\x1b[0m";
    std::string vol_bar_text = std::string(vol_hashes, '#') + std::string(20 - vol_hashes, '-'); // plain, for width math only
    std::string vol_tail = border_ansi + "VOLUME BAR:[" + "\x1b[0m" + vol_bar_colored
                          + border_ansi + "]" + "\x1b[0m" + " " + std::to_string(vol) + "%";
    int side_w = total_width - main_total_w;
    // pad_left counts raw bytes, so it can't be used once vol_tail carries
    // ANSI bytes -- pad by the *visible* width instead (the volume-bar
    // color fix below is what introduced the mismatch).
    int visible_w = display_width("VOLUME BAR:[" + vol_bar_text + "] " + std::to_string(vol) + "%");
    int gap = std::max(0, side_w - visible_w);

    if (!settings_.autosave_enabled) {
        // AutoSave fully off: no indicator, and the blank gap moves to
        // the *right* of the text instead of sitting between the
        // border and it -- "│VOLUME BAR" touching the border directly,
        // same total line width either way so nothing else has to
        // change to stay aligned.
        if (gap > 0) vol_tail = vol_tail + std::string(gap, ' ');
    } else {
        // AutoSave on: keep the existing gap (│  VOLUME BAR), but let
        // the indicator glyph occupy the first character of it when
        // enabled -- │• VOLUME BAR with room to spare, or │•VOLUME BAR
        // once the gap is down to exactly one column.
        std::string pad(gap, ' ');
        if (gap >= 1) {
            std::string glyph = autosave_indicator_glyph();
            if (!glyph.empty()) pad = glyph + pad.substr(1);
        }
        vol_tail = pad + vol_tail;
    }

    std::string time_plain = "[ " + fmt_mmss(elapsed) + " ]" + settings_.box_horizontal + "[ " + fmt_mmss(static_cast<double>(total_sec_)) + " ]";
    // Manual box-bottom construction (rather than the shared box_bottom()
    // helper) so the timestamp text can carry its own color: box_bottom()
    // measures/pads the footer as plain text, and embedding ANSI bytes
    // into that path would get miscounted as visible columns.
    std::string ts_ansi = ansi_for(settings_.progress_timestamp_color.empty() ? settings_.border_color : settings_.progress_timestamp_color, false);
    std::string time_colored = ts_ansi + time_plain + "\x1b[0m";
    std::string prefix_plain = settings_.box_lower_left + settings_.box_horizontal + " " + time_plain + " ";
    int used = display_width(prefix_plain);
    int dashes_n = std::max(0, main_total_w - used - 1);
    std::string bottom_line = border_ansi_bottom + settings_.box_lower_left + settings_.box_horizontal + " "
                             + time_colored + border_ansi_bottom + " "; // re-apply border color -- time_colored's own reset above would otherwise leave the rest of this line uncolored
    for (int i = 0; i < dashes_n; ++i) bottom_line += settings_.box_horizontal;
    bottom_line += settings_.box_lower_right;
    bottom_line += "\x1b[0m";
    out.push_back(bar + " " + row3_content + " " + bar + vol_tail);
    out.push_back(bottom_line);
    return out;
}
std::vector<std::string> App::build_search_bar(int total_width) const {
    std::string label = (list_source_ == ListSource::Online) ? "SEARCH ONLINE" : "SEARCH LOCAL";

    std::string content;
    if (mode_ == Mode::Search) {
        content = "/" + search_buffer_ + "\u2588"; // block cursor
    } else if (list_source_ == ListSource::Online) {
        content = "/s:" + last_online_query_;
    } else {
        content = "/l:" + last_local_query_;
    }

    std::string border_ansi = ansi_for(settings_.border_color, false);
    std::string border_ansi_bottom = ansi_for(settings_.border_color_bottom, false);
    std::vector<std::string> out;
    int search_w = total_width - 5;
    out.push_back(box_top(label, search_w, border_ansi) + border_ansi + "╭───╮\x1b[0m");
    // Play-mode indicator: L=list, R=repeat, S=shuffle, Q=repeat queue,
    // O=stop -- one letter for whichever of the five settings_.play_mode
    // states is active, cycled with a single "m" press
    // (HKeyCyclePlayMode) rather than a separate toggle per mode.
    std::string mode_letter(1, play_mode_letter());
    out.push_back(box_line(content, search_w, border_ansi) + border_ansi + settings_.box_vertical
                  + " " + mode_letter + " " + settings_.box_vertical + "\x1b[0m");
    out.push_back(box_bottom(search_w, "", border_ansi_bottom) + border_ansi_bottom + "╰───╯\x1b[0m");
    return out;
}

std::vector<std::string> App::build_list_panel(int total_width, int height) const {
    bool online = (list_source_ == ListSource::Online);
    bool dir_v2 = is_dir_v2_active();
    std::string label = online ? "ONLINE RESULTS"
                                : (dir_v2 ? "LOCAL AUDIO FILES (dir v2: " + std::string(sort_mode_name(settings_.sort_as)) + ")"
                                          : "LOCAL AUDIO FILES (sort: " + std::string(sort_mode_name(settings_.sort_as)) + ")");
    if (!online && !startup_scan_done_.load(std::memory_order_relaxed)) {
        static const char* kSpinner[] = {"\u280b", "\u2819", "\u2839", "\u2838", "\u283c",
                                         "\u2834", "\u2826", "\u2827", "\u2807", "\u280f"};
        double secs = std::chrono::duration<double>(
                          std::chrono::steady_clock::now() - startup_spinner_start_)
                          .count();
        int idx = static_cast<int>(secs * 10.0) % 10;
        label = std::string("LOCAL AUDIO FILES [") + kSpinner[idx] + " syncing";
        if (startup_removed_count_ > 0 || startup_added_count_ > 0) {
            label += " -" + std::to_string(startup_removed_count_) + "/+" +
                     std::to_string(startup_added_count_);
        }
        label += "]";
    }
    size_t total = online ? online_view_.size() : (dir_v2 ? dir_entries_.size() : local_view_.size());
    int inner = total_width - 4;
    int rule_w = std::max(0, total_width - 2);
    std::string border_ansi = ansi_for(settings_.border_color, false);
    std::string border_ansi_bottom = ansi_for(settings_.border_color_bottom, false);
    std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
    std::string sep = settings_.list_separator;
    int sep_w = display_width(sep);

    std::vector<std::string> out;
    out.push_back(box_top(label, total_width, border_ansi));

    std::string top_header;
    if (dir_v2) {
        if (dir_current_path_.empty()) {
            top_header = "root/";
        } else {
            std::string fn = fs::path(dir_current_path_).filename().string();
            top_header = (fn.empty() ? dir_current_path_ : fn) + "/";
        }
    }
    out.push_back(bar + border_ansi + build_dashed_rule(rule_w, top_header) + "\x1b[0m" + bar);

    int now_playing_idx = online ? current_track_list_index() : -1;
    if (!online && !dir_v2) now_playing_idx = current_track_list_index();

    const int idx_w = std::max(3, static_cast<int>(std::to_string(std::max<size_t>(1, total)).size()));
    for (int row = 0; row < height; ++row) {
        int idx = scroll_ + row;
        std::string content;
        bool is_playing_row = false;
        if (idx < static_cast<int>(total)) {
            if (online) {
                const auto& r = online_view_[idx];
                const int uploader_w = (inner >= 50) ? 18 : std::max(8, inner / 3);
                int div_cost = 2 * (sep_w + 1);
                int title_w = std::max(5, inner - idx_w - div_cost - uploader_w);
                std::string t_idx = remap_glyphs(std::to_string(idx + 1), settings_);
                std::string t_title = remap_glyphs(r.title, settings_);
                std::string t_uploader = remap_glyphs(r.uploader, settings_);
                content = pad_right(t_idx, idx_w) + sep + " "
                        + pad_right(truncate_dots(t_title, title_w), title_w) + sep + " "
                        + pad_right(truncate_dots(t_uploader, uploader_w), uploader_w);
                is_playing_row = (idx == now_playing_idx);
            } else if (dir_v2) {
                const auto& e = dir_entries_[idx];
                const std::string branch = (idx + 1 == static_cast<int>(total)) ? "   \u2514\u2500\u2500 " : "   \u251c\u2500\u2500 ";
                const int branch_w = display_width(branch);
                const int pos_w = std::max(2, static_cast<int>(std::to_string(std::max<size_t>(1, total)).size()));
                const bool compact = (inner < 48);
                const int col2_w = compact ? 9 : 11;
                const int col3_w = compact ? 6 : 8;
                const std::string div = compact ? (sep + " ") : (" " + sep + " ");
                const int div_w = display_width(div);
                int name_w = std::max(5, inner - branch_w - col2_w - col3_w - pos_w - 3 * div_w);

                std::string t_name = remap_glyphs(e.name, settings_);
                std::string col2, col3;
                if (e.is_dir) {
                    col2 = std::to_string(e.song_count) + (e.song_count == 1 ? " song" : " songs");
                    if (e.total_duration_sec > 0.0) {
                        col3 = std::to_string(static_cast<long long>(std::llround(e.total_duration_sec / 60.0))) + " min";
                    } else {
                        col3 = "- min";
                    }
                } else {
                    col2 = e.folder_artist.empty() ? "-" : e.folder_artist;
                    col3 = fmt_mmss(e.duration_sec);
                    is_playing_row = has_track_ && current_is_local_ && e.path == current_path_;
                }
                std::string t_col2 = remap_glyphs(col2, settings_);
                std::string t_col3 = remap_glyphs(col3, settings_);
                std::string t_pos = remap_glyphs(format_two_digit_idx(idx + 1), settings_);
                content = branch
                        + pad_right(truncate_dots(t_name, name_w), name_w) + div
                        + pad_right(truncate_dots(t_col2, col2_w), col2_w) + div
                        + pad_right(truncate_dots(t_col3, col3_w), col3_w) + div
                        + pad_right(t_pos, pos_w);
            } else {
                // dir v1 (default refined flat view)
                const auto& t = local_view_[idx];
                const int dur_w = 5;
                const bool spacious = (inner >= 48);
                const std::string div = spacious ? (" " + sep + " ") : (sep + " ");
                const int div_w = display_width(div);
                const int artist_w = spacious ? 12 : (inner >= 36 ? 9 : 6);
                int title_w = std::max(5, inner - idx_w - artist_w - dur_w - 3 * div_w);
                double dur = -1;
                std::string artist = t.folder_artist;
                {
                    std::lock_guard<std::mutex> lk(row_meta_mutex_);
                    RowMeta rm;
                    if (row_meta_cache_.peek(t.path.string(), rm)) {
                        dur = rm.duration_sec;
                        if (!rm.artist.empty()) artist = rm.artist;
                    }
                }
                std::string t_idx = remap_glyphs(std::to_string(idx + 1), settings_);
                std::string t_title = remap_glyphs(t.title, settings_);
                std::string t_artist = remap_glyphs(artist, settings_);
                std::string t_dur = remap_glyphs(fmt_mmss(dur), settings_);
                content = pad_right(t_idx, idx_w) + div
                        + pad_right(truncate_dots(t_title, title_w), title_w) + div
                        + pad_right(truncate_dots(t_artist, artist_w), artist_w) + div
                        + t_dur;
                is_playing_row = (idx == now_playing_idx);
            }
        }
        bool sel = (idx == selected_) && idx < static_cast<int>(total);
        std::string padded = pad_right(truncate_dots(content, inner), inner);
        if (sel) {
            std::string cursor_ansi = ansi_for(settings_.list_cursor_color) + bg_ansi_for(settings_.list_cursor_bg_color);
            out.push_back(bar + " " + cursor_ansi + padded + "\x1b[0m " + bar);
        } else if (is_playing_row) {
            const std::string& play_bg = !settings_.pl_active_bg_color.empty()
                                             ? settings_.pl_active_bg_color
                                             : settings_.list_playing_bg_color;
            std::string playing_ansi = ansi_for(settings_.list_playing_color) + bg_ansi_for(play_bg);
            out.push_back(bar + " " + playing_ansi + padded + "\x1b[0m " + bar);
        } else {
            std::string list_ansi = ansi_for(settings_.list_color, false) + bg_ansi_for(settings_.list_inactive_bg_color);
            out.push_back(bar + " " + list_ansi + padded + "\x1b[0m " + bar);
        }
    }

    out.push_back(bar + border_ansi + build_dashed_rule(rule_w, "") + "\x1b[0m" + bar);

    std::string footer;
    int remaining = static_cast<int>(total) - (scroll_ + height);
    if (remaining > 0) footer = "( " + std::to_string(remaining) + " more )";
    if (dir_v2 && (!dir_history_.empty() || !dir_current_path_.empty())) {
        footer = footer.empty() ? "[r] back" : (footer + " [r] back");
    }
    out.push_back(box_bottom(total_width, footer, border_ansi_bottom));
    return out;
}

std::vector<std::string> App::build_queue_panel(int total_width, int height) const {
    int inner = total_width - 4;
    std::string border_ansi = ansi_for(settings_.border_color, false);
    std::string border_ansi_bottom = ansi_for(settings_.border_color_bottom, false);
    std::string bar = border_ansi + settings_.box_vertical + "\x1b[0m";
    std::vector<std::string> out;
    std::string title = queue_focus_ ? "QUEUE (focused)" : "QUEUE";
    int rule_w = std::max(0, total_width - 2);
    out.push_back(box_top(title, total_width, border_ansi));
    out.push_back(bar + border_ansi + build_dashed_rule(rule_w, "") + "\x1b[0m" + bar);

    if (queue_.empty()) {
        int mid_row = height / 2;
        for (int row = 0; row < height; ++row) {
            std::string content;
            if (row == mid_row) {
                std::string text = remap_glyphs("ADD TRACKS TO QUEUE", settings_);
                int left = std::max(0, (inner - display_width(text)) / 2);
                content = std::string(left, ' ') + text;
            }
            std::string padded = pad_right(truncate_str(content, inner), inner);
            std::string queue_ansi = ansi_for(settings_.queue_color, false);
            out.push_back(bar + " " + queue_ansi + padded + "\x1b[0m " + bar);
        }
    } else {
        for (int row = 0; row < height; ++row) {
            int idx = queue_scroll_ + row;
            std::string content;
            bool is_row_playing = false;
            bool is_row_hovering = false;
            if (idx < static_cast<int>(queue_.size())) {
                const auto& q = queue_[idx];
                std::string t_idx = remap_glyphs(std::to_string(idx + 1), settings_);
                std::string t_title = remap_glyphs(q.title, settings_);
                content = pad_right(t_idx, 3) + settings_.list_separator + " " + t_title;
                is_row_playing = has_track_ &&
                                 (q.is_local ? (current_is_local_ && q.local_path == current_path_)
                                             : (!current_is_local_ && q.video_id == current_video_id_));
                is_row_hovering = queue_focus_ && (idx == queue_selected_);
            }
            std::string padded = pad_right(truncate_str(content, inner), inner);
            std::string color_ansi;
            if (is_row_hovering) color_ansi = ansi_for(settings_.queue_cursor_color) + bg_ansi_for(settings_.queue_cursor_bg_color);
            else if (is_row_playing) color_ansi = ansi_for(settings_.queue_playing_color, true) + bg_ansi_for(settings_.queue_playing_bg_color);
            else color_ansi = ansi_for(settings_.queue_color, false) + bg_ansi_for(settings_.queue_inactive_bg_color);
            out.push_back(bar + " " + color_ansi + padded + "\x1b[0m " + bar);
        }
    }

    out.push_back(bar + border_ansi + build_dashed_rule(rule_w, "") + "\x1b[0m" + bar);
    out.push_back(box_bottom(total_width, "", border_ansi_bottom));
    return out;
}

// ---------------------------------------------------------------------
// Settings panel
// ---------------------------------------------------------------------

// main_frame_height() used to live here -- it estimated the Browse view's
// total line count (from the fixed kListVisibleRows constant, among
// other things) so the Settings/Console/Cheatsheet/BulkAdd overlays
// could size themselves to "roughly the same height as the player
// view". That was never actually tied to the real terminal size, which
// is exactly what let all of those overlays overflow a short terminal
// and scroll-duplicate just like the Browse view did (see term_rows_'s
// comment in app.h). Every caller now sizes directly off term_rows_
// (the real, current ioctl-reported row count) instead, so this
// function no longer has a reason to exist.

void App::build_settings_screen(std::ostringstream& frame, int W, int player_h) const {
    // Literal port of the reference SettingsEngine::render() -- same
    // columns, same labels, same schema text, same group-blanking, same
    // divider, same tab-wrap algorithm, same gradient border (applied to
    // this panel's own chrome too, not just the preview swatches), same
    // preview formulas, same bottom hint/status lines, same cursor
    // placement formula. Deliberately not "improved" or restructured.
    if (W < 80) W = 80;
    const bool no_color = no_color_enabled();
    const std::string R = "\x1b[0m", HI = "\x1b[7m";
    const std::string ED = no_color ? "" : "\x1b[41;37m";
    const std::string HINT_DIM = no_color ? "" : "\x1b[90m";
    const std::string STATUS_OK = no_color ? "" : "\x1b[32m";
    // MAX_Y is the row of this panel's own bottom border; the hint line
    // and status line render below it (rows MAX_Y+1, MAX_Y+2), so the
    // total screen rows used here is MAX_Y+2 -- set to exactly match
    // player_h (total rows the Browse-mode view renders), never taller,
    // never shorter, per explicit requirement. Floored modestly so a
    // pathologically small player view still leaves room to render the
    // tab bar/hint/status at all.
    int MAX_Y = std::max(player_h - 2, 10);
    auto B = [&](int y) {
        return gradient_ansi(settings_.border_color, settings_.border_color_bottom,
                              (MAX_Y > 1) ? static_cast<float>(y - 1) / (MAX_Y - 1) : 0.0f, false);
    };
    auto pos = [&](int y, int x, const std::string& s) { frame << "\x1b[" << y << ";" << x << "H" << s; };
    auto repeat = [](const std::string& s, int n) {
        std::string r; r.reserve(s.size() * static_cast<size_t>(std::max(0, n)));
        for (int i = 0; i < n; ++i) r += s;
        return r;
    };
    // Matches pad(): no truncation if s is already >= width, just like
    // the reference -- a longer-than-expected value overflows into the
    // next column rather than getting cut off. Values here are always
    // short in practice (numbers, true/false, single-char hotkeys).
    auto pad = [](const std::string& s, int width, bool left_align = true) {
        int ulen = display_width(s);
        if (ulen >= width) return s;
        std::string spaces(width - ulen, ' ');
        return left_align ? (s + spaces) : (spaces + s);
    };

    static const char* kTabNames[] = {"COLORS", "ON/OFF", "ANIMATION", "REFERENCE", "ABOUT APP"};

    // 1. Tab-wrap algorithm.
    std::vector<int> top_tabs, bot_tabs;
    int w_track = 22;
    for (int i = 0; i < 5; ++i) {
        int t_len = static_cast<int>(std::string(kTabNames[i]).size()) + 10;
        if (w_track + t_len < W - 2) { top_tabs.push_back(i); w_track += t_len; }
        else bot_tabs.push_back(i);
    }
    int w = 0;
    std::string l1, l2;
    auto add = [&](const std::string& t, const std::string& b, int width) { l1 += t; l2 += b; w += width; };
    add("\u250c\u2500 SETTINGS \u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2510", "\u2502                    \u2514", 22);
    for (size_t idx = 0; idx < top_tabs.size(); ++idx) {
        int i = top_tabs[idx];
        std::string lab = (i == settings_tab_) ? ("[" + std::string(kTabNames[i]) + "]") : kTabNames[i];
        int lab_len = static_cast<int>(lab.size());
        bool is_last = (idx == top_tabs.size() - 1);
        add("  " + lab + "  \u250c", repeat("\u2500", 4 + lab_len) + "\u2518", 5 + lab_len);
        if (is_last) add("\u2500", " ", 1);
        else add("\u2500\u2500\u2510", "  \u2514", 3);
    }
    if (w < W - 1) add(repeat("\u2500", W - 1 - w), repeat(" ", W - 1 - w), W - 1 - w);
    add("\u2510", "\u2502", 1);
    pos(1, 1, B(1) + l1 + R);
    pos(2, 1, B(2) + l2 + R);

    // 2. Content.
    int y = 3;
    if (settings_tab_ == 0) {
        static const char* grp[14]  = {"BORDER_COLOR", "DISK", "METADATA", "VIZ", "PROGRESS_BAR",
                                        "LIST", "", "", "QUEUE", "", "", "LYRICS", "", ""};
        static const char* l1n[14]  = {"TOP", "TOP", "KEY", "LEFT", "PLAYED",
                                        "INACTIVE  FG", "PLAYING   FG", "CURSOR    FG",
                                        "INACTIVE  FG", "PLAYING   FG", "CURSOR    FG",
                                        "INACTIVE  FG", "ACTIVE L  FG", "ACTIVE W  FG"};
        static const char* l2n[14]  = {"BOTTOM", "BOTTOM", "VAL", "RIGHT", "PENDING",
                                        "BG", "BG", "BG", "BG", "BG", "BG", "BG", "BG", "BG"};
        for (int i = 0; i < 14; ++i) {
            if (i == 5) { pos(y, 1, B(y) + "\u251c" + repeat("\u2500", W - 2) + "\u2524" + R); y++; }
            pos(y, 1, B(y) + "\u2502" + R); pos(y, W, B(y) + "\u2502" + R);

            pos(y, 3, pad(grp[i], 15)); pos(y, 18, ":");

            pos(y, 20, pad(l1n[i], 14, false)); pos(y, 35, ":");
            {
                bool sel = (i == settings_row_ && settings_col_ == 0 && mode_ != Mode::ColorEdit);
                bool ed = (i == settings_row_ && settings_col_ == 0 && mode_ == Mode::ColorEdit);
                std::string v = ed ? pad(color_edit_buffer_, 7) : pad(settings_get_value(i, 0), 7);
                pos(y, 38, (sel ? HI : "") + (ed ? ED : "") + v + R);
            }

            pos(y, 48, pad(l2n[i], 7, false)); pos(y, 56, ":");
            {
                bool sel = (i == settings_row_ && settings_col_ == 1 && mode_ != Mode::ColorEdit);
                bool ed = (i == settings_row_ && settings_col_ == 1 && mode_ == Mode::ColorEdit);
                std::string v = ed ? pad(color_edit_buffer_, 7) : pad(settings_get_value(i, 1), 7);
                pos(y, 59, (sel ? HI : "") + (ed ? ED : "") + v + R);
            }

            std::string valA = settings_get_value(i, 0), valB = settings_get_value(i, 1);
            std::string rt;
            if (i == 0) rt = gradient_preview_bar(valA, valB, 23);
            else if (i == 1) rt = gradient_preview_bar(valA, valB, 23);
            else if (i == 2) rt = ansi_for(valA, false) + "NAME : " + R + ansi_for(valB, false) + "SONG.MP3" + R;
            else if (i == 3) rt = gradient_preview_bar(valA, valB, 23);
            else if (i == 4) rt = ansi_for(valA, false) + "[###########" + R + ansi_for(valB, false) + "----------]" + R;
            else if (i >= 5 && i <= 12) rt = bg_ansi_for(valB) + ansi_for(valA, false) + "THIS IS AN EXAMPLE TEXT" + R;
            else if (i == 13) {
                std::string aL_F = ansi_for(settings_.active_line_color, false), aL_B = bg_ansi_for(settings_.active_line_bg_color);
                std::string aW_F = ansi_for(valA, false), aW_B = bg_ansi_for(valB);
                std::string iN_F = ansi_for(settings_.inactive_line_color, false), iN_B = bg_ansi_for(settings_.inactive_line_bg_color);
                rt = aL_B + aL_F + "THIS IS " + R + aW_B + aW_F + "AN " + R + iN_B + iN_F + "EXAMPLE TEXT" + R;
            }
            if (!rt.empty()) pos(y, 72, rt);
            y++;
        }
    } else if (settings_tab_ == 1 || settings_tab_ == 2) {
        static const char* onoff_l[7] = {"Eliment Disk", "Dummy Buttons", "Queue Display", "WaveForm",
                                          "Lyrics Engine", "Lyric Ball", "Visualizer"};
        static const char* anim_l[10] = {"Vis. Fluidity", "Waveform Style", "Disk Speed", "Playback Mode",
                                          "Vis. Degradation", "Vis. Viscosity", "Lyrics Alignment", "Lyrics Animation",
                                          "Listing Style", "Sort As"};
        int count = (settings_tab_ == 1) ? 7 : 10;
        const char* const* labels = (settings_tab_ == 1) ? onoff_l : anim_l;
        for (int i = 0; i < count; ++i) {
            pos(y, 1, B(y) + "\u2502" + R); pos(y, W, B(y) + "\u2502" + R);
            pos(y, 6, pad(labels[i], 25)); pos(y, 32, ":");

            bool sel = (i == settings_row_ && mode_ != Mode::ColorEdit);
            bool ed = (i == settings_row_ && mode_ == Mode::ColorEdit);
            std::string v = ed ? pad(color_edit_buffer_, 20) : pad(settings_get_value(i, 0), 20);
            pos(y, 35, (sel ? HI : "") + (ed ? ED : "") + v + R);

            if (sel && !settings_options_for(settings_tab_, i).empty()) pos(y, 57, HINT_DIM + "< \u2194 >" + R);
            y++;
        }
    } else if (settings_tab_ == 3) {
        // Reference tab: the 11 editable hotkeys, then a blank divider,
        // then a read-only display of the font-mapping table (section 4
        // of the config, "A={A,a}" style) loaded from config.txt -- as
        // "A = A, a" rows. Combined they're usually taller than the
        // player view, so this scrolls as one list (viewport follows
        // settings_row_, centered) rather than ever growing the panel
        // past player_h.
        static const char* ref_l[kRefRowCount] = {"Open Settings", "Navigate Up", "Navigate Down", "Play / Pause",
                                                    "Next Track", "Prev Track", "Cycle Play Mode",
                                                    "Search Local", "Search Online", "Quit Application",
                                                    "Seek Forward", "Seek Backward", "Volume Up", "Volume Down",
                                                    "Add To Queue", "Remove From Queue", "Switch Cards",
                                                    "Filter By Folder", "Clear Filter", "Download Stream",
                                                    "Refresh UI", "Console / Logs", "Toggle Mute", "Cheatsheet",
                                                    "Retry Lyrics"};
        std::vector<char> letters;
        for (char c = 'A'; c <= 'Z'; ++c) if (settings_.font_map.count(c)) letters.push_back(c);
        int display_count = kRefRowCount + 1 + static_cast<int>(letters.size()); // +1 for the divider row
        int visible = std::max(1, MAX_Y - 3);
        auto to_display_row = [&](int selectable_row) {
            return (selectable_row < kRefRowCount) ? selectable_row : selectable_row + 1;
        };
        int cur_display = to_display_row(settings_row_);
        int scroll = std::clamp(cur_display - visible / 2, 0, std::max(0, display_count - visible));

        for (int r = 0; r < visible; ++r) {
            int disp = scroll + r;
            if (disp >= display_count) break;
            pos(y, 1, B(y) + "\u2502" + R); pos(y, W, B(y) + "\u2502" + R);
            if (disp == kRefRowCount) { y++; continue; } // blank divider row
            if (disp < kRefRowCount) {
                int i = disp;
                pos(y, 6, pad(ref_l[i], 25)); pos(y, 32, ":");
                bool sel = (i == settings_row_ && mode_ != Mode::ColorEdit);
                bool ed = (i == settings_row_ && mode_ == Mode::ColorEdit);
                std::string v = ed ? pad(color_edit_buffer_, 20) : pad(settings_get_value(i, 0), 20);
                pos(y, 35, (sel ? HI : "") + (ed ? ED : "") + v + R);
            } else {
                int li = disp - kRefRowCount - 1;
                char c = letters[li];
                const auto& pair = settings_.font_map.at(c);
                int selectable_row = kRefRowCount + li;
                bool sel = (selectable_row == settings_row_);
                std::string line = std::string(1, c) + " = " + pair.first + ", " + pair.second;
                pos(y, 6, (sel ? HI : "") + line + R);
            }
            y++;
        }
    } else if (settings_tab_ == 4) {
        // About App: shows settings_.about_app_lines (loaded verbatim
        // from config.txt's trailing ClassTextAboutApp={...}; block, not
        // a hardcoded string), scrolled so it never exceeds player_h.
        int visible = std::max(1, MAX_Y - 3);
        int total = static_cast<int>(settings_.about_app_lines.size());
        int scroll = std::clamp(settings_row_, 0, std::max(0, total - visible));
        for (int r = 0; r < visible; ++r) {
            pos(y, 1, B(y) + "\u2502" + R); pos(y, W, B(y) + "\u2502" + R);
            int idx = scroll + r;
            if (idx < total) pos(y, 6, settings_.about_app_lines[idx]);
            y++;
        }
    }

    while (y < MAX_Y) { pos(y, 1, B(y) + "\u2502" + R); pos(y, W, B(y) + "\u2502" + R); y++; }

    // 3. Bottom frame & overflow tabs.
    if (bot_tabs.empty()) {
        pos(y, 1, B(y) + "\u2514" + repeat("\u2500", W - 2) + "\u2518" + R);
    } else {
        std::string bot = "\u2514\u2500";
        for (int i : bot_tabs) bot += (i == settings_tab_ ? " [" + std::string(kTabNames[i]) + "] \u2500" : "  " + std::string(kTabNames[i]) + "  \u2500");
        int rem_bot = W - static_cast<int>(bot.size()); if (rem_bot < 1) rem_bot = 1;
        pos(y, 1, B(y) + bot + repeat("\u2500", rem_bot - 1) + "\u2518" + R);
    }
    y++;

    pos(y, 1, HINT_DIM + "[TAB] Switch | [\u2191\u2193\u2190\u2192] Navigate/Cycle | [ENTER] Edit | [S] Save | [Q] Quit" + R);
    y++;
    if (!status_line_.empty()) pos(y, 1, STATUS_OK + status_line_ + R);

    // 4. In-place text editing cursor placement.
    if (mode_ == Mode::ColorEdit) {
        if (settings_tab_ == 0) {
            int cy = 3 + settings_row_ + (settings_row_ >= 5 ? 1 : 0);
            int cx = (settings_col_ == 0) ? 38 : 59;
            frame << "\x1b[" << cy << ";" << (cx + static_cast<int>(color_edit_buffer_.size())) << "H\x1b[?25h";
        } else {
            int cy = 3 + settings_row_;
            if (settings_tab_ == 3) {
                // Reference tab scrolls once its row list exceeds the
                // visible window -- now the common case, since it holds
                // 26 hotkey rows plus any font-map rows. Recompute the
                // same scroll offset used when rendering (see the
                // settings_tab_==3 branch above) so the text cursor
                // lands on the row actually drawn there instead of one
                // that's already scrolled off-screen.
                int visible = std::max(1, MAX_Y - 3);
                auto to_display_row = [](int selectable_row) {
                    return (selectable_row < kRefRowCount) ? selectable_row : selectable_row + 1;
                };
                int cur_display = to_display_row(settings_row_);
                std::vector<char> letters;
                for (char c = 'A'; c <= 'Z'; ++c) if (settings_.font_map.count(c)) letters.push_back(c);
                int display_count = kRefRowCount + 1 + static_cast<int>(letters.size());
                int scroll = std::clamp(cur_display - visible / 2, 0, std::max(0, display_count - visible));
                cy = 3 + (cur_display - scroll);
            }
            frame << "\x1b[" << cy << ";" << (35 + static_cast<int>(color_edit_buffer_.size())) << "H\x1b[?25h";
        }
    }
}
// ---------------------------------------------------------------------
// Console / log overlay (HKeyConsole)
// ---------------------------------------------------------------------

void App::build_console_screen(std::ostringstream& frame, int W, int target_height) const {
    std::string border = ansi_for(settings_.border_color, false);
    frame << box_top("CONSOLE / LOGS", W, border) << "\n";

    std::vector<std::string> log_lines = ConsoleLog::instance().lines();
    // Must always equal the player view's own height (target_height,
    // computed by player_view_height() -- see its comment in app.h),
    // never just "whatever the terminal happens to fit". A terminal much
    // taller than the actual Browse-mode view would otherwise leave this
    // overlay awkwardly mismatched from the view it's standing in for.
    int visible = std::max(1, target_height - 2); // minus this overlay's own top/bottom border rows
    int total = static_cast<int>(log_lines.size());
    int start = std::max(0, total - visible); // always shows the tail, newest at the bottom

    for (int r = 0; r < visible; ++r) {
        int idx = start + r;
        std::string line = (idx < total) ? log_lines[idx] : "";
        frame << box_line(line, W, border) << "\n";
    }
    frame << box_bottom(W, "[t / ESC] close", border) << "\n";
}

// ---------------------------------------------------------------------
// Cheatsheet overlay (HKeyCheatsheet)
// ---------------------------------------------------------------------

void App::build_cheatsheet_screen(std::ostringstream& frame, int W) const {
    std::string border = ansi_for(settings_.border_color, false);
    frame << box_top("CHEATSHEET", W, border) << "\n";

    // action, human-readable description -- key shown is whatever the
    // user actually has bound (config.txt / rebound in Settings), not a
    // hardcoded assumption, so this stays accurate after remapping.
    static const std::pair<const char*, const char*> rows[] = {
        {"HKeySearch",                      "Search local folder"},
        {"HKeySearchOnline",                "Search online (YouTube)"},
        {"HKeyDownloadStream",              "Download stream to 1st local path"},
        {"HKeyTogglePlayPause",             "Play / pause"},
        {"HKeyPlayNextSong",                "Play next in list/queue"},
        {"HKeyPlayPreviousSong",            "Play previous in list"},
        {"HKeySeekForward",                 "Seek forward 5s"},
        {"HKeySeekBackward",                "Seek backward 5s"},
        {"HKeyIncreaseVolume",              "Volume up"},
        {"HKeyDecreaseVolume",              "Volume down"},
        {"HKeyCyclePlayMode",               "Cycle play mode (list/repeat/shuffle/repeat queue/stop)"},
        {"HKeyRefreshUi",                   "Refresh UI (redraw)"},
        {"HKeyConsole",                     "Console / logs"},
        {"HKeySwitchBetweenCards",          "Switch between panels"},
        {"HKeyAddHoveringSongToQueue",      "Add hovering track to queue"},
        {"HKeyRemoveHoveringSongFromQueue", "Remove hovering track from queue"},
        {"HKeyFilterForFolder",             "Filter by folder"},
        {"HKeyClearFilter",                 "Clear filter"},
        {"HKeyQuit",                        "Quit"},
        {"HKeySetting",                     "Settings panel"},
        {"HKeyNavigateUp",                  "Explore list (up)"},
        {"HKeyNavigateDown",                "Explore list (down)"},
        {"HKeyToggleMute",                  "Mute (without pausing)"},
        {"HKeyCheatsheet",                  "This cheatsheet"},
        {"HKeyRetryLyrics",                 "Retry lyrics"},
    };

    int height = std::max(term_rows_ - 4, 8); // real terminal height, minus this overlay's own top/bottom border rows
    int visible = std::max(1, height - 2);
    int total = static_cast<int>(std::size(rows));
    for (int r = 0; r < visible; ++r) {
        if (r >= total) { frame << box_line("", W, border) << "\n"; continue; }
        auto it = settings_.hotkeys.find(rows[r].first);
        std::string key = (it != settings_.hotkeys.end() && !it->second.empty()) ? it->second : "-";
        std::string line = pad_right(key, 14) + rows[r].second;
        frame << box_line(line, W, border) << "\n";
    }
    frame << box_bottom(W, "[? / ESC] close", border) << "\n";
}

// ---------------------------------------------------------------------
// Bulk add overlay (paste-a-playlist-link panel, "a" while Queue focused)
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
// Bulk add overlay (paste-a-playlist-link panel, "a" while Queue focused)
// ---------------------------------------------------------------------
// Deliberately NOT sized like Console/Settings/Cheatsheet -- those match
// the player view or the terminal on purpose (real overlays meant to
// take over the screen). This one is a small floating panel that only
// takes as many rows as it actually has content for: an input row while
// typing, then a short starred checklist once results come in. It never
// grows to fill the terminal.

// ---------------------------------------------------------------------
// Floating panels (Bulk Add, Retry Lyrics) -- see app.h's comment on
// draw_floating_panel() for why these don't clear the screen.
// ---------------------------------------------------------------------

void App::draw_floating_panel(std::ostringstream& frame, const std::vector<std::string>& lines, int panel_w, int W) const {
    int panel_h = static_cast<int>(lines.size());
    int start_col = 1 + std::max(0, (W - panel_w) / 2);
    int start_row = 1 + std::max(0, (term_rows_ - panel_h) / 2 - kFloatingPanelUpShift);
    start_row = std::clamp(start_row, 1, std::max(1, term_rows_ - panel_h));
    for (int i = 0; i < panel_h; ++i) {
        frame << "\x1b[" << (start_row + i) << ";" << start_col << "H" << lines[i];
    }
}

std::vector<std::string> App::build_bulk_add_panel() const {
    const int W = kBulkAddPanelWidth;   // 62, matches the reference design
    const int inner_w = W - 2;          // 60 -- nested box width, flush against the outer border (no gap)
    std::string border = ansi_for(settings_.border_color, false);
    std::string obar = border.empty() ? settings_.box_vertical : (border + settings_.box_vertical + "\x1b[0m");
    auto wrap = [&](const std::string& inner_line) { return obar + inner_line + obar; };

    std::vector<std::string> lines;
    lines.push_back(box_top("BULK ADD", W, border));

    // --- input box (nested) ---
    lines.push_back(wrap(box_top("", inner_w, border)));
    std::string cursor_line = bulk_add_buffer_.empty()
        ? "//:paste yt playlist link here"
        : bulk_add_buffer_ + "\u2588"; // block cursor once typing starts, matches the Search bar's style
    lines.push_back(wrap(box_line(cursor_line, inner_w, border)));
    lines.push_back(wrap(box_bottom(inner_w, "", border)));

    // --- results box (nested) -- always present at a fixed row count so
    // the panel's total footprint never changes between phase 1 (typing)
    // and phase 2 (results in) -- unused rows are just blank, not
    // omitted, which is what keeps draw_floating_panel()'s fixed-
    // rectangle overwrite artifact-free without ever needing a clear. ---
    lines.push_back(wrap(box_top("", inner_w, border)));

    const auto& items = pending_bulk_add_.items;
    int total = static_cast<int>(items.size());
    int show = bulk_add_results_ready_ ? std::min(total, kBulkAddVisibleRows) : 0;
    int scroll = bulk_add_results_ready_ ? std::clamp(bulk_add_scroll_, 0, std::max(0, total - show)) : 0;

    // Column widths measured directly from the reference design at its
    // 56-column content width (inner_w - 4): title=27, channel=15, the
    // rest is mark + " | " separators + the unpadded time text.
    const int title_w = 27, chan_w = 15;

    for (int r = 0; r < kBulkAddVisibleRows; ++r) {
        if (r >= show) { lines.push_back(wrap(box_line("", inner_w, border))); continue; }
        int idx = scroll + r;
        const auto& it = items[idx];
        bool starred = idx < static_cast<int>(bulk_add_selected_.size()) && bulk_add_selected_[idx];
        bool hovering = idx == bulk_add_cursor_;

        std::string mark = starred ? "*" : " ";
        std::string title = truncate_str(it.title, title_w);
        std::string chan = truncate_str(it.uploader.empty() ? "-" : it.uploader, chan_w);
        std::string time_str = "-";
        if (it.duration_sec >= 0) {
            int secs = static_cast<int>(it.duration_sec);
            time_str = std::to_string(secs / 60) + ":" + (secs % 60 < 10 ? "0" : "") + std::to_string(secs % 60);
        }

        std::string line = mark + " | " + pad_right(title, title_w) + " | " + pad_right(chan, chan_w) + " | " + time_str;
        // Built plain first, then box_line() pads/truncates it (its
        // truncate_str/pad_right count raw bytes, not display columns --
        // they don't skip ANSI escapes), and only *after* that do we
        // splice the reverse-video hover highlight into the already-
        // finished bar+content+bar string. Wrapping `line` in "\x1b[7m"
        // before handing it to box_line() would get its own length
        // miscounted against the ANSI bytes and risk truncate_str
        // slicing straight through the trailing "\x1b[0m" reset,
        // leaking reverse-video onto every line after it -- exactly the
        // bug build_list_panel avoids by coloring after padding, not
        // before (see its own hover/cursor rendering).
        std::string boxed = box_line(line, inner_w, border);
        if (hovering) {
            std::string vbar_len = border.empty() ? settings_.box_vertical : (border + settings_.box_vertical + "\x1b[0m");
            size_t start = vbar_len.size() + 1; // past "bar + ' '"
            size_t end = boxed.size() - vbar_len.size() - 1; // before "' ' + bar"
            boxed = boxed.substr(0, start) + "\x1b[7m" + boxed.substr(start, end - start) + "\x1b[0m" + boxed.substr(end);
        }
        lines.push_back(wrap(boxed));
    }

    // Bottom border of the results box carries two plain-text labels --
    // "[ N more ]" on the left (only once there's more than fits), "ALL"
    // and "SELECT" on the right as the two commit actions. Just text, no
    // button/tab border art.
    int more = bulk_add_results_ready_ ? (total - show) : 0;
    std::string left_label = more > 0 ? ("[ " + std::to_string(more) + " more ]") : "";
    std::string right_label = bulk_add_results_ready_ ? "ALL   SELECT" : "";
    std::string prefix = settings_.box_lower_left + settings_.box_horizontal;
    if (!left_label.empty()) prefix += " " + left_label + " ";
    std::string suffix = right_label.empty() ? "" : (" " + right_label + " ");
    suffix += settings_.box_lower_right;
    int used = display_width(prefix) + display_width(suffix);
    int dashes = std::max(0, inner_w - used);
    std::string bottom = prefix;
    for (int i = 0; i < dashes; ++i) bottom += settings_.box_horizontal;
    bottom += suffix;
    bottom = pad_right(bottom, inner_w);
    lines.push_back(wrap(border.empty() ? bottom : (border + bottom + "\x1b[0m")));

    // Outer box's own bottom border carries "[ESC] cancel" directly.
    lines.push_back(box_bottom(W, "[ESC] cancel", border));
    return lines;
}

// ---------------------------------------------------------------------
// Retry Lyrics (HKeyRetryLyrics, 'l') -- manual title/artist override
// ---------------------------------------------------------------------

std::vector<App::RLField> App::rl_visible_fields() const {
    std::vector<RLField> f = {
        RLField::Title, RLField::Artist, RLField::Ft,
        RLField::TypeReverb, RLField::TypeSlowed, RLField::TypeUltraSlowed,
        RLField::TypeSpedup, RLField::TypeRemix, RLField::TypeOther,
    };
    if (rl_remix_) f.push_back(RLField::RemixText);
    if (rl_other_) f.push_back(RLField::OtherText);
    return f;
}

bool* App::rl_bool_ptr(RLField f) {
    switch (f) {
        case RLField::TypeReverb: return &rl_reverb_;
        case RLField::TypeSlowed: return &rl_slowed_;
        case RLField::TypeUltraSlowed: return &rl_ultra_slowed_;
        case RLField::TypeSpedup: return &rl_spedup_;
        case RLField::TypeRemix: return &rl_remix_;
        case RLField::TypeOther: return &rl_other_;
        default: return nullptr;
    }
}

std::string* App::rl_text_ptr(RLField f) {
    switch (f) {
        case RLField::Title: return &rl_title_;
        case RLField::Artist: return &rl_artist_;
        case RLField::Ft: return &rl_ft_;
        case RLField::RemixText: return &rl_remix_text_;
        case RLField::OtherText: return &rl_other_text_;
        default: return nullptr;
    }
}

// Pre-fills from the current track's metadata_ rather than opening
// blank, and resets every other bit of state -- so reopening after a
// previous override (or a previous cancel) never leaks stale values
// from last time.
void App::rl_open_from_current_track() {
    rl_title_ = metadata_.name;
    rl_artist_ = (metadata_.artist == "-") ? "" : metadata_.artist;
    rl_ft_.clear();

    // Best-effort ft./feat. split: if the title itself carries a
    // "feat."/"ft." tag, pull it out into its own field rather than
    // leaving it embedded (so it doesn't get double-appended once the
    // TYPE tags get tacked on after the title at submit time).
    static const std::vector<std::string> markers = {" feat. ", " feat ", " ft. ", " ft "};
    std::string lower_title = metadata_.name;
    std::transform(lower_title.begin(), lower_title.end(), lower_title.begin(),
                    [](unsigned char c) { return std::tolower(c); });
    for (const auto& marker : markers) {
        size_t pos = lower_title.find(marker);
        if (pos != std::string::npos) {
            rl_title_ = metadata_.name.substr(0, pos);
            rl_ft_ = metadata_.name.substr(pos + marker.size());
            // trim a trailing ')' if the split landed inside "(feat. X)"
            if (!rl_ft_.empty() && rl_ft_.back() == ')') rl_ft_.pop_back();
            while (!rl_title_.empty() && (rl_title_.back() == ' ' || rl_title_.back() == '(')) rl_title_.pop_back();
            break;
        }
    }

    rl_remix_text_.clear();
    rl_other_text_.clear();
    rl_reverb_ = rl_slowed_ = rl_ultra_slowed_ = rl_spedup_ = rl_remix_ = rl_other_ = false;
    rl_focus_ = RLField::Title;
}

// Builds "title [ft. X] [tags...]" and launches the override fetch --
// this is the actual point of the whole form: feeding a corrected
// query into fetch_synced_lyrics() instead of the track's real
// metadata, for tracks whose auto-fetched lyrics are wrong/missing.
void App::rl_submit() {
    std::string query = rl_title_;
    if (!rl_ft_.empty()) query += " ft. " + rl_ft_;

    // Tags go after the title (per your note: "you usually need to place
    // them after title in url"). Slowed/Ultra Slowed/Spedup are mutually
    // exclusive so at most one of these three contributes; Reverb/Remix/
    // Other are independent and can stack with it and each other.
    if (rl_slowed_) query += " slowed";
    else if (rl_ultra_slowed_) query += " ultra slowed";
    else if (rl_spedup_) query += " sped up";
    if (rl_reverb_) query += " reverb";
    if (rl_remix_) query += rl_remix_text_.empty() ? " remix" : (" " + rl_remix_text_ + " remix");
    if (rl_other_ && !rl_other_text_.empty()) query += " " + rl_other_text_;

    launch_lyrics_fetch(query, rl_artist_, current_path_, /*force_network=*/true);
    log_event("retrying lyrics: \"" + query + "\"");

    mode_ = Mode::Browse;
}

std::vector<std::string> App::build_retry_lyrics_panel() const {
    const int W = kRetryLyricsPanelWidth; // 62, matches the reference design
    const int label_w = 14;               // left label column, blank on box top/bottom rows
    const int box_w = W - 2 - label_w;    // 46 -- nested input box width
    std::string border = ansi_for(settings_.border_color, false);
    std::string obar = border.empty() ? settings_.box_vertical : (border + settings_.box_vertical + "\x1b[0m");
    auto wrap = [&](const std::string& left, const std::string& right) { return obar + left + right + obar; };
    auto label = [&](const std::string& text) { return pad_left(text, label_w - 2) + " :"; };
    auto blank_label = [&] { return std::string(label_w, ' '); };

    // A text field: label appears only on the middle (content) row, the
    // nested box's own top/bottom rows get a blank label column.
    // `placeholder` shows only when the field is both empty AND not
    // currently focused -- e.g. REMIX/OTHER's "NOT SELECTED". While
    // actively editing an empty field, show just the cursor rather than
    // the placeholder text glued to it (which would otherwise look like
    // "NOT SELECTED" was real, already-typed content).
    auto text_field = [&](RLField f, const std::string& lbl, const std::string& value,
                           const std::string& placeholder, std::vector<std::string>& out) {
        out.push_back(wrap(blank_label(), box_top("", box_w, border)));
        bool focused = (rl_focus_ == f);
        std::string shown = (value.empty() && !focused) ? placeholder : value;
        if (focused) shown += "\u2588"; // block cursor, same convention as Search/Bulk Add
        out.push_back(wrap(label(lbl), box_line(shown, box_w, border)));
        out.push_back(wrap(blank_label(), box_bottom(box_w, "", border)));
    };

    std::vector<std::string> lines;
    lines.push_back(box_top("Retry Lyrics", W, border));

    text_field(RLField::Title, "SONG TITLE", rl_title_, "", lines);
    text_field(RLField::Artist, "ARTIST NAME", rl_artist_, "", lines);
    text_field(RLField::Ft, "FT  ( opt )", rl_ft_, "", lines);

    // TYPE: two rows of plain (non-boxed) checkbox-style toggles.
    // Slowed/Ultra Slowed/Spedup are a radio group (only one can show
    // "[o]" at a time); Reverb/Remix/Other are independent.
    //
    // Built and measured as plain ASCII first, then the focus highlight
    // is spliced in by byte offset *after* pad_right/truncate_str has
    // already run -- same reasoning as the bulk-add hover fix above:
    // those two don't skip ANSI escapes when counting width, so
    // wrapping an option in "\x1b[7m" before truncating/padding the row
    // risks slicing through the reset code and leaking reverse-video
    // onto the rest of the panel. Every word here is plain ASCII, so a
    // byte offset is also a column offset -- no UTF-8 width subtleties
    // to worry about.
    auto opt_plain = [&](bool checked, const std::string& word) { return (checked ? "[o] " : " o  ") + word; };
    auto type_row = [&](std::initializer_list<std::tuple<RLField, bool, std::string>> opts) {
        std::string plain = " ";
        int focus_start = -1, focus_len = 0;
        for (const auto& [f, checked, word] : opts) {
            std::string s = opt_plain(checked, word);
            if (rl_focus_ == f) { focus_start = static_cast<int>(plain.size()); focus_len = static_cast<int>(s.size()); }
            plain += s;
            plain += " ";
        }
        std::string padded = pad_right(truncate_str(plain, box_w), box_w);
        if (focus_start >= 0 && focus_start + focus_len <= static_cast<int>(padded.size())) {
            padded = padded.substr(0, focus_start) + "\x1b[7m" + padded.substr(focus_start, focus_len) +
                     "\x1b[0m" + padded.substr(focus_start + focus_len);
        }
        return padded;
    };
    lines.push_back(wrap(label("TYPE"),
        type_row({{RLField::TypeReverb, rl_reverb_, "reverb"},
                  {RLField::TypeSlowed, rl_slowed_, "slowed"},
                  {RLField::TypeUltraSlowed, rl_ultra_slowed_, "ultra slowed"}})));
    lines.push_back(wrap(blank_label(),
        type_row({{RLField::TypeSpedup, rl_spedup_, "spedup"},
                  {RLField::TypeRemix, rl_remix_, "remix"},
                  {RLField::TypeOther, rl_other_, "other /pls specify"}})));

    // REMIX / OTHER: dynamically present -- only when their TYPE toggle
    // is on. When hidden, still reserve their 3 rows as blank (not
    // omitted) so the panel's total height never changes frame to frame
    // -- draw_floating_panel() stamps a fixed rectangle every frame with
    // no clear, so a shrinking panel would otherwise leave stale
    // characters behind at the edges it used to cover.
    if (rl_remix_) {
        text_field(RLField::RemixText, "REMIX", rl_remix_text_, "NOT SELECTED", lines);
    } else {
        for (int i = 0; i < 3; ++i) lines.push_back(wrap(blank_label(), std::string(box_w, ' ')));
    }
    if (rl_other_) {
        text_field(RLField::OtherText, "OTHER", rl_other_text_, "NOT SELECTED", lines);
    } else {
        for (int i = 0; i < 3; ++i) lines.push_back(wrap(blank_label(), std::string(box_w, ' ')));
    }

    std::string fetch_word = "enter to fetch";
    std::string hint = pad_left(fetch_word, W - 2 - 2); // 2 trailing spaces before the border, matching the reference
    lines.push_back(wrap("", pad_right(hint, W - 2)));

    lines.push_back(box_bottom(W, "[ESC] cancel", border));
    return lines;
}

// The Console and Settings overlays must always be exactly as tall as
// the Browse-mode player view -- see the comment on this declaration in
// app.h. This recomputes the same panel line counts render_frame()'s
// Browse-mode branch does, plus list_visible_rows_ (already kept
// up to date each frame -- see render_frame()) for the list/queue
// panel's share.
int App::player_view_height(int w) const {
    int h = static_cast<int>(build_metadata_panel(w).size());
    h += static_cast<int>(build_progress_panel(w).size());
    h += static_cast<int>(build_search_bar(w).size());
    h += list_visible_rows_;
    h += 1; // blank separator line
    h += 1; // status/loading line -- reserved even when currently empty, so this doesn't jitter frame to frame
    return h;
}

// ---------------------------------------------------------------------
// Frame assembly
// ---------------------------------------------------------------------

std::string App::render_frame(TerminalIO& term) {
    // Notifications ("ui refreshed", "saved session snapshot", ...) are
    // meant to be a brief pulse, not a permanent fixture. status_line_ is
    // set from dozens of call sites throughout this file (log_event(),
    // plus many direct "status_line_ = ..." assignments for errors/
    // inline feedback) -- rather than requiring every one of them to
    // remember to also stamp a timestamp, this detects the *change*
    // itself: whenever status_line_ differs from what was seen last
    // frame, the clock restarts; once it's held the same text for
    // kStatusLineLifetimeSec, it's cleared.
    if (status_line_ != last_seen_status_line_) {
        status_line_set_at_ = std::chrono::steady_clock::now();
        last_seen_status_line_ = status_line_;
    } else if (!status_line_.empty() &&
               std::chrono::duration<double>(std::chrono::steady_clock::now() - status_line_set_at_).count() >= kStatusLineLifetimeSec) {
        status_line_.clear();
        last_seen_status_line_.clear();
    }

    int term_cols = term.cols();
    // Was clamped to a minimum of 80 regardless of the real terminal
    // width -- on a narrower phone terminal (the screenshots suggest
    // something closer to 40-46 visible columns), every line rendered
    // here would already be wider than the physical screen and get
    // wrapped by the terminal itself before the next frame's cursor-home
    // redraw overwrites it. That reads exactly like "truncated mid-word"
    // or "garbled" text even though nothing in this file actually cut it
    // off -- the terminal did, one line later than expected. Lowering the
    // floor so the app actually renders to the real width instead of
    // always assuming at least 80 columns are available.
    int W = std::clamp(term_cols, 40, 200);

    // Real terminal row count -- see term_rows_'s comment in app.h for
    // the full story on why this now actually gets consulted. rows()
    // itself already falls back to a sane default (40) if the ioctl
    // fails, so no extra guarding needed here beyond a floor against
    // truly pathological values feeding into subtraction below.
    term_rows_ = std::max(term.rows(), 4);

    // Browse/BulkAdd/RetryLyrics all share the same live background (the
    // latter two float a small panel on top of it -- see
    // draw_floating_panel()'s comment in app.h), so switching between
    // them never needs a full clear for the *background* itself, only a
    // redraw. But the floating panel's own footprint is positioned via
    // absolute cursor writes that can land on cells the background's
    // normal top-to-bottom sequential draw never touches at all (rows
    // below its last line, or columns past what list/queue naturally
    // fill) -- so entering *or leaving* one of those specifically still
    // needs a hard clear, or its content (or an old copy of it) is left
    // on screen forever with nothing ever overwriting it again. Settings/
    // Console/Cheatsheet are still genuine full-screen takeovers, so
    // entering or leaving any of *those* still forces one too, same as a
    // real mode change always has.
    auto mode_family = [](Mode m) {
        switch (m) {
            case Mode::Browse: case Mode::Search: return 0;
            case Mode::BulkAdd: return 1;
            case Mode::RetryLyrics: return 2;
            case Mode::Settings: case Mode::ColorEdit: return 3;
            case Mode::Console: return 4;
            case Mode::Cheatsheet: return 5;
        }
        return 0;
    };
    bool hard_clear = (W != last_render_w_) || (mode_family(mode_) != mode_family(last_render_mode_)) || force_redraw_;
    if (last_render_w_ != -1 && W != last_render_w_) {
        // Verbose-only: raw ioctl terminal size alongside the clamped
        // app-usable width, i.e. "what the OS actually told us" versus
        // what we did with it.
        ConsoleLog::instance().log_verbose(
            "terminal resized: " + std::to_string(last_render_w_) + " -> " + std::to_string(W) +
            " cols (raw ioctl cols=" + std::to_string(term_cols) + ", rows=" + std::to_string(term_rows_) + ")");
    }
    force_redraw_ = false; // one-shot -- consumed by this frame
    last_render_w_ = W;
    last_render_mode_ = mode_;
    const char* clear_prefix = hard_clear ? "\x1b[2J\x1b[H" : "\x1b[H";

    if (mode_ == Mode::Settings || mode_ == Mode::ColorEdit) {
        std::ostringstream frame;
        frame << "\x1b[2J\x1b[H\x1b[?25l";
        build_settings_screen(frame, W, player_view_height(W));
        return clamp_output_rows(frame.str(), term_rows_);
    }

    if (mode_ == Mode::Console) {
        std::ostringstream frame;
        frame << "\x1b[2J\x1b[H\x1b[?25l";
        build_console_screen(frame, W, player_view_height(W));
        return clamp_output_rows(frame.str(), term_rows_);
    }

    if (mode_ == Mode::Cheatsheet) {
        std::ostringstream frame;
        frame << "\x1b[2J\x1b[H\x1b[?25l";
        build_cheatsheet_screen(frame, W);
        return clamp_output_rows(frame.str(), term_rows_);
    }

    // --- Browse mode (and the background behind BulkAdd/RetryLyrics):
    // figure out how many list/queue rows actually fit before building
    // anything, so the panel is sized right the first time instead of
    // being built tall and then chopped.
    auto metadata_lines = build_metadata_panel(W);
    auto progress_lines = build_progress_panel(W);
    auto search_lines = build_search_bar(W);
    int fixed_h = static_cast<int>(metadata_lines.size() + progress_lines.size() + search_lines.size())
                + 4  // list/queue top border, top dashed rule, bottom dashed rule, bottom border
                + 1  // blank separator line
                + 1; // status/loading line (reserved even when empty, so it doesn't jitter frame to frame)
    // -1 extra margin: leave the terminal's very last row untouched so a
    // trailing '\n' after the final printed line can never itself force
    // a scroll (see clamp_output_rows()'s comment for the same reasoning
    // applied as a hard backstop).
    int available_for_list = term_rows_ - fixed_h - 1;
    list_visible_rows_ = std::clamp(available_for_list, 0, kListVisibleRows);

    ensure_visible_row_meta();

    std::ostringstream frame;
    frame << clear_prefix;

    for (auto& l : metadata_lines) frame << l << "\n";
    for (auto& l : progress_lines) frame << l << "\n";
    for (auto& l : search_lines) frame << l << "\n";

    int list_h = list_visible_rows_;
    if (settings_.element_queue) {
        int list_w = W / 2;
        int queue_w = W - list_w; // exact 50/50, remainder (odd W) goes to queue
        auto list_lines = build_list_panel(list_w, list_h);
        auto queue_lines = build_queue_panel(queue_w, list_h);
        size_t rows = std::max(list_lines.size(), queue_lines.size());
        for (size_t i = 0; i < rows; ++i) {
            std::string l = (i < list_lines.size()) ? list_lines[i] : std::string(list_w, ' ');
            std::string r = (i < queue_lines.size()) ? queue_lines[i] : std::string(queue_w, ' ');
            frame << l << r << "\n";
        }
    } else {
        for (auto& l : build_list_panel(W, list_h)) frame << l << "\n";
    }

    frame << "\n";
    if (load_in_progress_.load() && load_stage_.load() == 1) {
        // Only the online resolve/download step shows a live status —
        // local loads are probe-only now (near-instant) and deliberately
        // silent, no "loading..." flash.
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - load_started_at_).count();
        frame << "  resolving/downloading... (" << static_cast<int>(secs) << "s)\n";
    } else if (!status_line_.empty()) {
        frame << "  " << status_line_ << "\n";
    }

    frame << "\x1b[0J";

    // Bulk Add / Retry Lyrics: stamp their floating panel on top of the
    // still-live background just built above, rather than replacing it.
    // Uses absolute positioning (draw_floating_panel()), so it's simply
    // appended after the background's own sequential top-to-bottom
    // writes -- whichever content lands on a given screen cell last in
    // the stream wins, and the panel is emitted after, so it draws over
    // the background wherever they overlap without needing a clear.
    if (mode_ == Mode::BulkAdd) {
        draw_floating_panel(frame, build_bulk_add_panel(), kBulkAddPanelWidth, W);
    } else if (mode_ == Mode::RetryLyrics) {
        draw_floating_panel(frame, build_retry_lyrics_panel(), kRetryLyricsPanelWidth, W);
    }

    // Hard safety net on top of the list_visible_rows_ sizing above: even
    // if the fixed chrome alone (metadata+progress+search bar) is taller
    // than the terminal -- a case list_visible_rows_ can't do anything
    // about, since it only controls the list panel -- this guarantees
    // the actual byte stream handed to the terminal never contains more
    // rows than the terminal has, so it structurally cannot scroll no
    // matter what future panels/config combinations produce. Only
    // applied to the background portion's line count implicitly (the
    // floating panel's absolute-positioned writes come after and are
    // already bounds-checked by draw_floating_panel() itself, so
    // clamping here by counting trailing '\n's is still correct -- the
    // panel's writes don't add any that would trip this).
    return clamp_output_rows(frame.str(), term_rows_);
}

// Keeps at most (term_rows - 1) lines of `frame` (the -1 leaves the
// terminal's last row untouched, so the final line's trailing '\n' can
// never itself trigger a scroll) and drops everything after that,
// escape-code prefixes and all -- this is the hard backstop described
// in term_rows_'s comment in app.h: whatever the panel-sizing logic
// above computed, the actual printed output can never exceed what the
// real terminal can show without scrolling. Content past the cutoff is
// simply not drawn this frame rather than causing any corruption.
std::string App::clamp_output_rows(const std::string& frame, int term_rows) const {
    int max_lines = std::max(1, term_rows - 1);
    int newlines_seen = 0;
    for (size_t i = 0; i < frame.size(); ++i) {
        if (frame[i] == '\n') {
            ++newlines_seen;
            if (newlines_seen >= max_lines) return frame.substr(0, i + 1);
        }
    }
    return frame; // already within budget
}

// ---------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------

int App::run() {
    ConsoleLog::instance().init(settings_.console_verbosity == 1 ? LogVerbosity::Verbose : LogVerbosity::Basic);
    {
        // Verbose-only startup facts -- "what the OS provided" at the
        // very start of the session, before anything else has run.
#ifdef _WIN32
        ConsoleLog::instance().log_verbose("os: Windows");
#else
        struct utsname uts{};
        if (uname(&uts) == 0) {
            ConsoleLog::instance().log_verbose(std::string("os: ") + uts.sysname + " " + uts.release + " " + uts.machine);
        }
#endif
        ConsoleLog::instance().log_verbose("home: " + std::string(std::getenv("HOME") ? std::getenv("HOME") : "(unset)"));
    }

    // Enter alternate screen and render the very first frame immediately so
    // startup feels instant; cached 7s resume clip starts right away while the
    // full track and library scan run in the background.
    TerminalIO term;
    startup_spinner_start_ = std::chrono::steady_clock::now();
    last_frame_time_ = startup_spinner_start_;
    last_autosave_at_ = startup_spinner_start_;
    ConsoleLog::instance().log_verbose("terminal: " + std::to_string(term.rows()) + "x" + std::to_string(term.cols()) + " (rows x cols, raw ioctl)");

    std::cout << render_frame(term) << std::flush;

    // Load saved session snapshot and 7s quickstart resume clip (each consumed once).
    SnapshotData snap;
    bool has_snap = false;
    QuickstartClip clip;
    bool has_clip = false;
    if (settings_.autosave_enabled) {
        has_snap = load_snapshot(snap);
        std::error_code clip_ec;
        const bool clip_existed = fs::exists(quickstart_clip_path(), clip_ec);
        has_clip = load_quickstart_clip(clip) && !clip.samples.empty();
        if (has_clip || clip_existed) delete_quickstart_clip();
    }
    if (has_snap) {
        restore_snapshot(snap, /*load_track=*/!has_clip);
        if (!has_clip) session_restored_ = true;
        delete_snapshot();
        log_event("restored previous session");
    }
    if (has_clip) {
        start_from_quickstart_clip(clip);
    }

    launch_startup_scan_async();

    while (!quit_) {
        int key = term.poll_key();
        handle_key(key);

        poll_startup_scan();
        poll_clip_handoff();
        poll_pending_search();
        poll_pending_load();
        poll_pending_waveform();
        advance_waveform_animation(progress_wave_width(std::clamp(term.cols(), 40, 200)));
        poll_pending_bulk_add();
        maybe_autosave();

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last_frame_time_).count();
        last_frame_time_ = now;
        viz_dt_ = dt;

        if (has_track_) {
            current_elapsed_sec();
            if (!clip_active_ && player_.finished()) advance_track();
        }
        // Disk only spins while something is actually playing — frozen
        // when idle or paused, per instruction.
        if (has_track_ && !player_.is_paused()) {
            angle_ = std::fmod(angle_ + kAngularVelocity * settings_.disk_rotation_speed * dt,
                               2.0 * 3.14159265358979323846);
        }

        std::cout << render_frame(term) << std::flush;
        // 25fps (was 12.5fps) — the 700ms waveform reveal animation only
        // got ~9 frames to work with at the old 80ms cadence, which
        // showed as a handful of visible ~11% jumps rather than a smooth
        // continuous expansion. Also smooths disk rotation and the
        // visualizer's motion generally. Text-frame rendering is cheap
        // enough that doubling the rate here is not a meaningful CPU/
        // battery concern.
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }

    // Signal shutdown and join all background/decode/device workers BEFORE
    // reading player state for the resume clip or tearing down miniaudio.
    shutdown_workers();

    // Cache up to 7s of upcoming audio before stopping the player so the next
    // session starts playing immediately from memory.
    save_resume_clip();
    {
        std::lock_guard<std::mutex> lk(device_mutex_);
        player_.stop();
    }
    term.restore();
    if (settings_dirty_) {
        save_settings(settings_);
        settings_dirty_ = false;
    }
    // Final snapshot on a clean quit -- same single-canonical-file
    // save_snapshot() the 30s autosave tick uses, just with the exact
    // position at the moment of quitting rather than up to 30s stale.
    if (settings_.autosave_enabled) {
        save_snapshot(build_snapshot());
        ConsoleLog::instance().log_basic("saved session snapshot on exit");
    }
    if (startup_scan_done_.load(std::memory_order_acquire) &&
        quickstart_dirty_.load(std::memory_order_relaxed)) {
        persist_quickstart_cache();
    }
    if (search_thread_.joinable()) search_thread_.join();
    if (bulk_add_thread_.joinable()) bulk_add_thread_.join();
    std::cout << "\nbye.\n";
    return 0;
}

} // namespace muisc
