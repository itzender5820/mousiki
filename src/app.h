#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "frontend/artworks/disk_art.h"
#include "frontend/visualizer/fft_visualizer.h"
#include "backend/online_music/local_source.h"
#include "backend/lyrics/lyrics_fetcher.h"
#include "backend/metadata_probe/metadata_probe.h"
#include "backend/audio_pipeline/native_duration.h"
#include "backend/online_music/online_source.h"
#include "backend/audio_pipeline/player.h"
#include "common/error_codes.h"
#include "common/lru_cache.h"
#include "common/process_util.h"
#include "common/settings.h"
#include "backend/snapshot/snapshot.h"
#include "frontend/visualizer/sphere_visualizer.h"
#include "backend/audio_pipeline/streaming_pcm.h"
#include "frontend/terminal_ui/terminal_ui.h"
#include "frontend/progress_bar/waveform.h"
#include "backend/online_music/youtube_source.h"
#include "backend/cache_management/cache_manager.h"
#include "backend/cache_management/quickstart_cache.h"

namespace muisc {

enum class Mode { Browse, Search, Settings, ColorEdit, Console, Cheatsheet, BulkAdd, RetryLyrics };
enum class ListSource { Local, Online };

struct QueueItem {
    bool is_local;
    std::string title;
    std::string artist;
    fs::path local_path;   // valid if is_local
    std::string video_id;  // valid if !is_local
};

class App {
    friend struct AppTestAccess;
public:
    App();
    ~App();
    int run();

private:
    // --- infrastructure ---
    CacheManager cache_;
    YoutubeSource youtube_{cache_};
    OnlineSource online_;
    LocalSource local_source_;
    DiskArt disk_;
    mutable Player player_;
    // (lyrics_script_ was removed -- lyrics fetching is native C++/libcurl
    // now, see lyrics_fetcher.cpp/http_client.cpp, no script to locate.)

    // --- lists / navigation ---
    Mode mode_ = Mode::Browse;
    ListSource list_source_ = ListSource::Local;
    std::vector<LocalTrack> all_local_tracks_;
    std::vector<LocalTrack> local_view_;     // filtered
    std::vector<OnlineResult> online_view_;
    int selected_ = 0;
    int scroll_ = 0;
    std::string search_buffer_;
    std::string last_local_query_;
    ListSource pre_search_list_source_ = ListSource::Local;
    std::string pre_search_local_query_;
    std::string last_online_query_;
    static constexpr int kListVisibleRows = 8; // the *maximum*/preferred list height when there's room for it

    // --- dir v2 (A-Z directory explorer) --------------------------------
    struct DirEntry {
        bool is_dir = false;
        std::string name;
        fs::path path;             // directory path (is_dir) or audio file path (!is_dir)
        std::string folder_artist; // fallback artist for file entries
        int song_count = 0;        // recursive count for directory entries
        double total_duration_sec = 0.0; // sum of known durations for directory entries
        double duration_sec = -1.0;      // file duration (-1 if unknown)
    };
    struct DirHistoryFrame {
        std::string path;
        int selected = 0;
        int scroll = 0;
    };
    std::string dir_current_path_; // empty = virtual "root/"
    std::vector<DirEntry> dir_entries_;
    std::vector<DirHistoryFrame> dir_history_;
    bool is_dir_v2_active() const;
    void rebuild_dir_entries();
    void open_selected_dir_entry();
    void go_back_dir();

    // --- terminal-height awareness --------------------------------------
    // The render loop used to only ever look at term.cols() (see the
    // comment on the width clamp in render_frame()) and unconditionally
    // emitted a fixed-height frame — metadata panel + progress + search
    // bar + a hardcoded kListVisibleRows-row list/queue panel + status
    // line — redrawn purely with "\x1b[H" + "\x1b[0J" and no alternate-
    // screen buffer. On a terminal shorter than that fixed height, each
    // frame overflows the viewport and scrolls; the next frame's
    // "\x1b[H" then homes to the top of the *new* scrolled-into-view
    // position rather than the top of the previous frame, so it draws a
    // fresh copy further down, which overflows again, forever — visible
    // as the panel endlessly re-duplicating itself downward.
    //
    // term_rows_ is the real, current terminal row count (from
    // TerminalIO::rows(), which does read the OS via ioctl(TIOCGWINSZ)
    // correctly -- it just wasn't being consulted anywhere). Refreshed
    // once per frame at the top of render_frame(). list_visible_rows_ is
    // how many list/queue rows *actually* fit this frame -- clamped
    // between 0 and kListVisibleRows based on how much room term_rows_
    // leaves after the fixed chrome (metadata/progress/search bar/status
    // line). Every place that used to scroll-clamp or size against the
    // kListVisibleRows constant now uses this instead, so what's
    // rendered and what the scroll math thinks is visible never
    // disagree. render_frame() also applies a hard line-count safety net
    // (see clamp_output_rows()) on top of this, so even a terminal too
    // short for the fixed chrome alone (metadata+progress+search bar)
    // still can never scroll — the two mechanisms are independent, not
    // "either/or".
    int term_rows_ = 24;
    int list_visible_rows_ = kListVisibleRows;
    std::string clamp_output_rows(const std::string& frame, int term_rows) const;

    static constexpr size_t kRowMetaCacheCapacity = 16384;
    mutable std::mutex row_meta_mutex_;
    mutable LruCache<std::string, RowMeta> row_meta_cache_{kRowMetaCacheCapacity};
    std::mutex row_meta_lifecycle_mutex_;
    std::thread row_meta_thread_;
    ProcessControl row_meta_ctrl_;
    std::atomic<bool> row_meta_resolver_started_{false};
    void launch_row_meta_resolver();
    void stop_row_meta_resolver();
    std::vector<std::string> runtime_scan_paths(bool include_cache = false) const;

    struct PendingLoad {
        bool success = false;
        std::string title, artist, location_label, error;
        fs::path path;
        std::shared_ptr<StreamingPcm> pcm;
        size_t total_sec = 0;
        TrackMetadata metadata;
        bool is_local = true;   // for snapshot/resume identity -- which of path/video_id is authoritative
        std::string video_id;   // valid if !is_local
    };

    // --- quickstart cache & 7s instant-resume clip ----------------------
    std::vector<QuickstartEntry> quickstart_entries_;
    std::atomic<bool> quickstart_dirty_{false};
    std::chrono::steady_clock::time_point startup_spinner_start_;
    bool session_restored_ = false;
    bool startup_scan_finalized_ = false;
    bool startup_user_interacted_ = false;
    int startup_removed_count_ = 0;
    int startup_added_count_ = 0;

    bool clip_active_ = false;
    double clip_base_sec_ = 0.0;
    bool handoff_in_progress_ = false;
    bool handoff_skip_when_ready_ = false;
    std::shared_ptr<StreamingPcm> handoff_pcm_;
    TrackMetadata handoff_metadata_;
    fs::path handoff_path_;
    size_t handoff_total_sec_ = 0;
    bool handoff_is_local_ = true;
    std::string handoff_video_id_;
    std::string handoff_title_;
    std::atomic<int> handoff_gen_{0};
    std::mutex handoff_mutex_;
    std::atomic<bool> handoff_load_ready_{false};
    std::atomic<bool> handoff_missing_ready_{false};
    PendingLoad pending_handoff_;
    std::string handoff_missing_title_;
    std::thread handoff_thread_;
    ProcessControl handoff_ctrl_;

    std::thread startup_scan_thread_;
    std::mutex startup_mutex_;
    std::atomic<bool> startup_stop_{false};
    std::atomic<bool> startup_scan_done_{false};
    std::vector<std::string> pending_startup_removed_;
    std::vector<QuickstartEntry> pending_startup_updated_;
    std::vector<std::pair<LocalTrack, QuickstartEntry>> pending_startup_added_;
    void launch_startup_scan_async();
    void poll_startup_scan();
    void persist_quickstart_cache();
    void save_resume_clip();
    void start_from_quickstart_clip(const QuickstartClip& clip);
    void launch_clip_handoff_async(const QuickstartClip& clip);
    void poll_clip_handoff();
    void cancel_clip_handoff();
    void handle_missing_handoff_track(const std::string& title, bool after_clip = true);
    double current_elapsed_sec() const;

    // --- queue ---
    std::vector<QueueItem> queue_;
    int queue_selected_ = 0;   // cursor/"hovering" row, only meaningful once queue_focus_ has been used
    int queue_scroll_ = 0;
    bool queue_focus_ = false; // Tab toggles which panel Up/Down navigates

    // --- now playing ---
    bool has_track_ = false;
    fs::path current_path_;
    bool current_is_local_ = true;  // for snapshot identity -- current_path_ alone is ambiguous
                                     // (online tracks resolve to a cache path too)
    std::string current_video_id_;  // valid when !current_is_local_
    TrackMetadata metadata_;
    std::vector<float> waveform_envelope_;
    std::vector<int> waveform_display_levels_;
    float waveform_reveal_front_ = 0.0f;
    float waveform_decoded_fraction_ = 0.0f;
    bool waveform_ready_ = false;
    std::shared_ptr<StreamingPcm> current_pcm_;
    size_t total_sec_ = 0;
    double angle_ = 0.0;
    std::chrono::steady_clock::time_point last_frame_time_;
    static constexpr double kAngularVelocity = (2.0 * 3.14159265358979323846 / 48.0) / 0.035;
    mutable FftVisualizer fft_;
    mutable SphereVisualizer sphere_;
    mutable std::string last_lyrics_status_;
    mutable std::chrono::steady_clock::time_point lyrics_status_shown_at_;
    mutable double viz_dt_ = 0.08;

    // --- lyrics (background-fetched, dedicated joinable worker) ---
    struct LyricsRequest {
        std::string title;
        std::string artist;
        fs::path path;
        bool force_network = false;
        int epoch = 0;
        std::shared_ptr<std::atomic<bool>> cancel;
    };
    mutable std::mutex lyrics_mutex_;
    mutable LyricsResult lyrics_result_;
    std::atomic<bool> lyrics_ready_{false};
    std::atomic<int> lyrics_epoch_{0};
    std::mutex lyrics_req_mutex_;
    std::condition_variable lyrics_cv_;
    std::thread lyrics_worker_thread_;
    bool lyrics_worker_stop_ = false;
    bool lyrics_has_pending_ = false;
    LyricsRequest lyrics_pending_req_;
    std::shared_ptr<std::atomic<bool>> lyrics_active_cancel_;
    void lyrics_worker_loop();
    void stop_lyrics_worker();
    void launch_lyrics_fetch(std::string title, std::string artist, fs::path path, bool force_network = false);

    std::string status_line_;
    // Cleared automatically 5s after last changing (see the check at the
    // top of render_frame()) -- notifications like "ui refreshed" or
    // "saved session snapshot" are meant to be a brief pulse, not a
    // permanent fixture at the bottom of the screen until something else
    // happens to overwrite them. last_seen_status_line_ is how that
    // check detects "did this actually just change" across the dozens of
    // call sites that set status_line_ directly, without requiring each
    // of them to remember to stamp a timestamp themselves.
    std::string last_seen_status_line_;
    std::chrono::steady_clock::time_point status_line_set_at_;
    static constexpr double kStatusLineLifetimeSec = 5.0;
    bool quit_ = false;
    bool force_redraw_ = false;
    int last_render_w_ = -1;
    Mode last_render_mode_ = Mode::Browse;

    // --- mute (volume forced to 0 without touching pause state) --------
    bool muted_ = false;
    int pre_mute_volume_ = 70;

    // --- folder filter (HKeyFilterForFolder / HKeyClearFilter) ---------
    // Parent-directory path of the currently filtered folder, or empty
    // for "no folder filter". Applied on top of whatever the search/sort
    // already produced, in refresh_local_view().
    std::string folder_filter_;

    // --- floating panels (Bulk Add, Retry Lyrics) ------------------------
    // Unlike Console/Settings/Cheatsheet (full-screen overlays that
    // replace the whole view), these render *on top of* the still-live
    // Browse view behind them: render_frame() draws the normal
    // metadata/progress/search/list/status background exactly as always,
    // then this stamps a pre-built block of lines over it at an absolute
    // screen position via "\x1b[{row};{col}H" writes -- no clear, so
    // whatever was already drawn underneath stays visible around the
    // panel's edges. `lines` must already be exactly `panel_w` display
    // columns wide (pad_right them before calling) since this does no
    // width accounting of its own, just placement.
    //
    // Horizontally centered against the background's own width (W), not
    // the raw terminal width -- if the terminal's wider than W the
    // background content itself is left-anchored, and centering against
    // the full terminal would visually detach the panel from the
    // content it's supposed to be floating over. Vertically centered
    // against term_rows_, nudged up a few rows rather than dead-center.
    void draw_floating_panel(std::ostringstream& frame, const std::vector<std::string>& lines, int panel_w, int W) const;
    static constexpr int kFloatingPanelUpShift = 3; // rows nudged above true vertical center

    // --- console / log overlay (HKeyConsole) ----------------------------
    // Backed by the global ConsoleLog (console_log.h/.cpp), which owns
    // both the on-disk $HOME/.cache/mousiki/logs/console.log and the
    // in-memory buffer this overlay renders -- see log_event() and
    // build_console_screen().
    void log_event(const std::string& msg);
    void build_console_screen(std::ostringstream& frame, int W, int target_height) const;

    // --- cheatsheet overlay (HKeyCheatsheet) ----------------------------
    void build_cheatsheet_screen(std::ostringstream& frame, int W) const;

    // The Console and Settings overlays must always be exactly as tall as
    // the Browse-mode player view actually renders at right now -- not
    // just "whatever fits the terminal" (that's term_rows_, an upper
    // bound, not the target). Rebuilds the same panels Browse mode would
    // and sums their line counts, using the *current* list_visible_rows_
    // (itself already term_rows_-aware) for the list/queue panel's share,
    // so this always matches frame-for-frame regardless of which panels
    // are currently enabled/how tall lyrics or disk art are configured.
    int player_view_height(int w) const;

    // --- hotkey rebinding conflict check --------------------------------
    // Returns the action name already bound to key_str (excluding
    // except_action), or "" if key_str is free. Used by the Settings
    // Reference tab so rebinding a hotkey to a key another action already
    // owns is rejected instead of silently creating an overlap.
    std::string hotkey_conflict(const std::string& key_str, const std::string& except_action) const;

    // --- autosave / session snapshot ------------------------------------
    // Consumed exactly once, right after a startup restore: the very
    // first launch_device_play_async() call for the restored track uses
    // this as its start position instead of 0.0, then zeroes it out so
    // every normal track change afterwards starts at 0 like always.
    double resume_start_sec_ = 0.0;
    std::chrono::steady_clock::time_point last_autosave_at_;
    // Drives the indicator's brief "something just saved" animation --
    // ticks for kAutosavePulseSeconds after each save, then goes idle.
    std::chrono::steady_clock::time_point autosave_pulse_started_at_;
    bool autosave_pulse_active_ = false;
    static constexpr double kAutosavePulseSeconds = 1.2;
    SnapshotData build_snapshot() const;
    // Applies a loaded snapshot: queue, play_mode, mute/volume, and optionally
    // kicks off loading the saved "now playing" track at resume_start_sec_.
    // Called once at startup, before the render loop starts.
    void restore_snapshot(const SnapshotData& snap, bool load_track = true);
    // Called every frame from run(); saves (and pulses the indicator)
    // once settings_.autosave_delay_sec has elapsed since the last save.
    void maybe_autosave();
    // Builds the little "•" (or configured glyph) indicator string for
    // the volume-bar row, honoring AutoSave/AutoSaveIndicator/
    // AutoSaveIndicatorType. Returns "" when there's no room or the
    // feature's fully off (see build_progress_panel()'s comment on why
    // that also collapses the gap rather than just hiding a char in it).
    std::string autosave_indicator_glyph() const;

    // --- bulk add (paste a YouTube playlist link while Queue is
    // focused; hovering-song add on 'a' stays the List-panel behavior) --
    // Floating panel (see draw_floating_panel()), fixed total line count
    // across both phases -- unused rows are just blank-padded rather
    // than the panel changing size -- so its on-screen footprint never
    // moves/resizes frame to frame while open. Two phases:
    //   1. Input: bulk_add_results_ready_ == false -- typing the link.
    //   2. Results: fetch succeeded -- a compact starred checklist,
    //      navigable with Up/Down, toggled per-row with Space. "a" adds
    //      every fetched track regardless of star state ("ALL"); Enter
    //      adds only the starred ones ("[SELECT]").
    std::string bulk_add_buffer_;
    bool bulk_add_results_ready_ = false;
    std::vector<bool> bulk_add_selected_;   // parallel to pending_bulk_add_.items, default all-starred
    int bulk_add_cursor_ = 0;
    int bulk_add_scroll_ = 0;
    static constexpr int kBulkAddVisibleRows = 9; // preview list height cap -- this is what keeps the panel "tiny"
    struct BulkAddResult {
        bool success = false;
        std::string error;
        std::vector<OnlineResult> items;
    };
    std::thread bulk_add_thread_;
    std::mutex bulk_add_mutex_;
    std::atomic<bool> bulk_add_in_progress_{false};
    std::atomic<bool> bulk_add_ready_{false};
    BulkAddResult pending_bulk_add_;
    void launch_bulk_add_async(const std::string& url);
    void poll_pending_bulk_add();
    void commit_bulk_add(bool all); // all=true -> every fetched track; all=false -> only starred ones
    static constexpr int kBulkAddPanelWidth = 62; // matches the reference design exactly
    std::vector<std::string> build_bulk_add_panel() const; // returns fixed-width, fixed-height lines for draw_floating_panel()

    // --- retry lyrics (HKeyRetryLyrics, 'l') ------------------------------
    // A manual override form: rather than instantly re-fetching with the
    // track's own metadata, this lets the person edit the title/artist
    // mousiki searches with and tack on edit-qualifier tags (slowed,
    // reverb, ...) -- for tracks whose auto-fetched lyrics are wrong or
    // missing because the real upload's title doesn't match what's
    // playing. Opens pre-filled from the current track's metadata_ (with
    // a best-effort "ft./feat." split out of the title into its own
    // field) rather than blank.
    enum class RLField {
        Title, Artist, Ft,
        TypeReverb, TypeSlowed, TypeUltraSlowed, TypeSpedup, TypeRemix, TypeOther,
        RemixText, OtherText,
    };
    std::string rl_title_, rl_artist_, rl_ft_;
    std::string rl_remix_text_, rl_other_text_;
    // TypeSlowed/TypeUltraSlowed/TypeSpedup are mutually exclusive (a
    // radio group -- at most one true); TypeReverb/TypeRemix/TypeOther
    // are independent toggles, any combination.
    bool rl_reverb_ = false, rl_slowed_ = false, rl_ultra_slowed_ = false;
    bool rl_spedup_ = false, rl_remix_ = false, rl_other_ = false;
    RLField rl_focus_ = RLField::Title;
    static constexpr int kRetryLyricsPanelWidth = 62; // matches the reference design exactly
    // The fields actually navigable right now, in on-screen order --
    // RemixText/OtherText only appear in this list once their checkbox
    // is on, which is what makes them "dynamically available".
    std::vector<RLField> rl_visible_fields() const;
    void rl_open_from_current_track();     // pre-fill + reset state, called when 'l' opens the panel
    void rl_submit();                       // builds the override query and launches the fetch
    bool* rl_bool_ptr(RLField f);           // nullptr for non-checkbox fields
    std::string* rl_text_ptr(RLField f);    // nullptr for checkbox fields
    std::vector<std::string> build_retry_lyrics_panel() const; // fixed-width, fixed-height lines for draw_floating_panel()

    // --- async track loading ---
    std::thread load_thread_;
    ProcessControl load_ctrl_;
    std::mutex load_mutex_;
    std::atomic<bool> load_ready_{false};
    std::atomic<bool> load_in_progress_{false};
    std::atomic<int> load_stage_{0};
    std::chrono::steady_clock::time_point load_started_at_;
    std::atomic<bool> shutting_down_{false};

    // Serialized joinable audio-device worker (no detached device threads).
    struct DevicePlayRequest {
        std::shared_ptr<StreamingPcm> pcm;
        int vol = 70;
        int gen = 0;
        double start_sec = 0.0;
        bool start_paused = false;
    };
    std::thread device_thread_;
    std::mutex device_mutex_;     // guards player_ play/stop lifecycle
    std::mutex device_req_mutex_; // guards device_pending_req_/device_has_pending_/device_worker_stop_
    std::condition_variable device_cv_;
    bool device_worker_stop_ = false;
    bool device_has_pending_ = false;
    DevicePlayRequest device_pending_req_;
    std::atomic<int> device_gen_{0}; // incremented each launch; stale requests are skipped
    void device_worker_loop();
    void stop_device_worker();
    void launch_device_play_async(bool start_paused = false);

    // Tracked, cancellable decode worker (terminates/reaps fallback ffmpeg on cancel/exit).
    std::mutex decode_lifecycle_mutex_;
    std::mutex decode_ctrl_mutex_;
    std::thread decode_thread_;
    std::shared_ptr<DecodeControl> decode_control_;
    void start_decode_async(fs::path decode_path, std::shared_ptr<StreamingPcm> pcm,
                            bool waveform_smooth, int my_wf_epoch, size_t est_frames,
                            int handoff_gen_match = -1);
    void request_decode_cancel();
    void stop_decode_thread();
    void shutdown_workers();

    PendingLoad pending_load_;
    void launch_load_async(fs::path local_path, std::string title, std::string artist,
                            std::string location_label, bool is_local, std::string video_id);
    void poll_pending_load();
    static void write_load_timing_log(const std::string& title, bool is_local, double t_resolve,
                                       double t_probe, double t_total, const std::string& error);

    // --- incremental / deferred mini-waveform pass (dedicated joinable worker) ---
    struct WaveformRequest {
        std::shared_ptr<StreamingPcm> pcm;
        bool smooth = true;
        int epoch = 0;
    };
    std::mutex waveform_mutex_;
    std::atomic<bool> waveform_pending_ready_{false};
    std::atomic<int> waveform_epoch_{0}; // incremented on new load or recompute; stale work discards
    std::vector<float> pending_waveform_envelope_;
    float pending_waveform_fraction_ = 0.0f;
    int pending_waveform_epoch_ = 0;
    std::shared_ptr<StreamingPcm> pending_waveform_pcm_;
    std::mutex waveform_req_mutex_;
    std::condition_variable waveform_cv_;
    std::thread waveform_thread_;
    bool waveform_worker_stop_ = false;
    bool waveform_has_pending_ = false;
    WaveformRequest waveform_pending_req_;
    void waveform_worker_loop();
    void stop_waveform_worker();
    void publish_waveform_update(const std::shared_ptr<StreamingPcm>& pcm, int epoch,
                                 std::vector<float> envelope, float decoded_fraction);
    void reset_waveform_state();
    void poll_pending_waveform();
    void advance_waveform_animation(int wave_w);
    int progress_wave_width(int total_width) const;

    // --- async online search ---
    std::thread search_thread_;
    std::mutex search_mutex_;
    std::atomic<bool> search_ready_{false};
    std::atomic<bool> search_in_progress_{false};
    std::vector<OnlineResult> pending_search_results_;
    void launch_search_async(const std::string& query);
    void poll_pending_search();

    // --- settings panel (5 tabs: Colors, On/Off, Animation, Reference, About App) ---
    // Rendering uses absolute cursor positioning (\x1b[y;xH) rather than
    // building padded strings line by line -- each field goes exactly
    // where it's told regardless of what else is on that row, which is
    // what actually fixes the truncation-corrupts-everything fragility
    // class of bug (a mis-sized pad on one row used to bleed into
    // whatever the next escape code was).
    Settings settings_;
    Settings settings_backup_;
    bool settings_dirty_ = false;
    bool settings_backup_valid_ = false;
    bool settings_session_dirty_ = false;
    static constexpr int kSettingsTabCount = 5; // Colors, On/Off, Animation, Reference, About App
    int settings_tab_ = 0;
    int settings_row_ = 0;   // resets to 0 on every tab switch
    int settings_col_ = 0;   // 0 or 1 -- only the Colors tab has 2-cell rows
    std::string color_edit_buffer_;      // live text while mode_==ColorEdit
    // Returns the current value of (tab, row, col) as plain text, for
    // display and as the starting buffer when editing.
    // Returns a pointer to the color field for (row, col) on the Colors
    // tab (tab 0), or nullptr if that row/col isn't a real cell.
    std::string* color_field_ptr(int row, int col);
    std::string settings_get_value(int row, int col) const;
    // Commits color_edit_buffer_ into (settings_tab_, settings_row_,
    // settings_col_). Colors are clamped/validated as a 0-255 code;
    // everything else is stored close to verbatim.
    void settings_commit_edit();
    // Left/Right quick-cycle for rows with a fixed set of options (bools,
    // enums). No-op for rows that don't have one (colors, hotkeys) --
    // those are Enter-to-type only.
    void settings_cycle(int dir);
    std::vector<std::string> settings_options_for(int tab, int row) const;
    int settings_max_row() const; // last valid row index for the current tab
    // (main_frame_height() was removed -- see the comment where it used to
    // live in app.cpp, right before build_settings_screen(). Every overlay
    // now sizes off term_rows_ directly instead.)
    void build_settings_screen(std::ostringstream& frame, int W, int player_h) const;
    void open_settings();
    void handle_settings_key(int key);

    // Max row count per tab (set in build_settings_screen)


    // --- hotkey support ---
    // Resolves a key code from poll_key() to the hotkey action name.
    // Returns empty string if no match.
    std::string resolve_hotkey_action(int key) const;
    // Returns the key code that a hotkey string maps to for poll_key().
    static int hotkey_string_to_key(const std::string& s);

    // --- helpers ---
    void refresh_local_view();
    void update_live_search_preview();
    std::vector<LocalTrack> filter_and_rank_local(const std::string& query) const;
    void apply_local_sort(std::vector<LocalTrack>& tracks) const;
    static const char* sort_mode_name(int mode);
    void submit_search();
    void start_local_track(const LocalTrack& track);
    void start_online_track(const OnlineResult& result);
    void play_selected();
    // `precomputed_base` lets a caller supply the "advance from" index
    // directly instead of having this look it up itself via
    // current_track_list_index() -- needed by advance_track(), which
    // must clear has_track_ before calling this (see its own comment for
    // why), but current_track_list_index() requires has_track_ still be
    // true to identify anything. kNoPrecomputedBase (the default) means
    // "look it up yourself" -- used by every other caller (the manual
    // "n"/"b" keys), where has_track_ is still perfectly valid.
    static constexpr int kNoPrecomputedBase = -2;
    void play_relative(int delta, int precomputed_base = kNoPrecomputedBase);
    void play_relative_random(int precomputed_base = kNoPrecomputedBase);
    void play_at_list_index(int idx); // plays without moving the hover cursor -- see its own comment in app.cpp
    void advance_track();
    // Where the currently-playing track sits within *this list source's*
    // current view (local_view_ or online_view_, whichever list_source_
    // is showing), by identity match (path for local, video_id for
    // online) rather than by whatever row happens to be hovered. -1 if
    // nothing's playing, or what's playing came from a different source
    // than the one currently displayed (e.g. playing local while
    // browsing online results) -- there's no meaningful "relative to
    // current" position in that case. This is what play_relative() uses
    // instead of the hover cursor, so "next" always means "next after
    // what's actually playing", not "next after wherever you happen to
    // be looking".
    int current_track_list_index() const;
    // Pops (or, in Repeat Queue mode, rotates to the back instead of
    // discarding) the next item to play from queue_, honoring the
    // current play_mode: Shuffle picks a random queue item rather than
    // strictly FIFO order, Repeat Queue keeps the queue looping
    // indefinitely instead of draining it. Shared by advance_track()
    // (auto-advance on finish) and the manual "n" key (explicit skip),
    // so both respect the queue exactly the same way. Caller must check
    // !queue_.empty() first.
    void play_next_from_queue();
    // Single letter for the mode-indicator button after the search bar:
    // L=list, R=repeat, S=shuffle, Q=repeat queue, O=stop (play-and-stop
    // -- not "S", that's shuffle's letter already).
    char play_mode_letter() const;
    void queue_add_selected();
    void queue_remove_last();
    void queue_remove_hovering();
    void queue_move_hovering(int dir); // dir=-1 up, +1 down
    void clamp_queue_selected();
    void handle_key(int key);
    void ensure_visible_row_meta();
    void recompute_waveform_for_current_track();
    std::string render_frame(TerminalIO& term);

    // --- box drawing helpers (use configured border chars) ---
    std::string box_top(const std::string& label, int total_width, const std::string& border_ansi = "") const;
    std::string box_bottom(int total_width, const std::string& footer = "", const std::string& border_ansi = "") const;
    std::string box_line(const std::string& content, int total_width, const std::string& border_ansi = "") const;

    // panel builders
    std::vector<std::string> build_metadata_panel(int width) const;
    std::vector<std::string> build_progress_panel(int width) const;
    std::vector<std::string> build_search_bar(int width) const;
    std::vector<std::string> build_list_panel(int width, int height) const;
    std::vector<std::string> build_queue_panel(int width, int height) const;
};

} // namespace muisc
