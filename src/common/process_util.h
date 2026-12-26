// Modified by Salman Basheer M S, 2026: native Windows support.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <sys/types.h>

namespace muisc {

// Cooperative cancellation handle for subprocesses spawned via run_capture()
// and stream_decode_ffmpeg(). Children run in their own process group
// (POSIX_SPAWN_SETPGROUP) so cancelling terminates both `sh` and its child
// (e.g. ffprobe / ffmpeg). `pid_mutex` serializes signalling and reaping so
// PID reuse cannot occur.
struct ProcessControl {
    std::atomic<bool> cancel{false};
    std::mutex pid_mutex;
#ifdef _WIN32
    void* job = nullptr; // Windows job object of the running child
#else
    pid_t active_pid = -1;
#endif

    void request_cancel();
    void reset() { cancel.store(false, std::memory_order_release); }
    bool is_cancelled() const { return cancel.load(std::memory_order_acquire); }
};

struct ProcResult {
    std::string out;   // combined stdout (stderr redirected away unless merge_stderr=true)
    int exit_code = -1;
    bool cancelled = false;
    bool ok() const { return exit_code == 0 && !cancelled; }
};

// Runs `cmd` through the shell and captures stdout. Caller is responsible
// for shell-quoting any interpolated arguments (see shell_quote()).
// If `ctrl` is non-null, cancelling `ctrl` terminates the child process group
// and reaps it before returning.
ProcResult run_capture(const std::string& cmd, bool merge_stderr = false,
                       ProcessControl* ctrl = nullptr);

// Wraps a string in single quotes, safely escaping any embedded quotes,
// so it can be dropped into a shell command line.
std::string shell_quote(const std::string& s);

// Resolves the yt-dlp binary to invoke -- already shell-quoted.
// Prefers $MOUSIKI_YTDLP_PATH, then $XDG_DATA_HOME/mousiki/bin/yt-dlp
// (falling back to $HOME/.local/share/mousiki/bin/yt-dlp), then PATH.
std::string ytdlp_binary();

// Shared helper to terminate (SIGTERM -> bounded wait -> SIGKILL) and reap
// a spawned child process group without PID-reuse races.
#ifndef _WIN32
int reap_process_group(pid_t pid, bool cancel_now, ProcessControl* ctrl);
#endif

} // namespace muisc
