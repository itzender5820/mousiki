// Modified by Salman Basheer M S, 2026: native Windows support.
#include "process_util.h"
#include "common/logging/console_log.h"
#include "common/xdg_paths.h"
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>
#ifdef _WIN32
#include "common/win/process_win.h"
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace muisc {

namespace fs = std::filesystem;

#ifndef _WIN32
void ProcessControl::request_cancel() {
    cancel.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lk(pid_mutex);
    if (active_pid > 0) {
        if (::kill(-active_pid, SIGTERM) != 0) {
            ::kill(active_pid, SIGTERM);
        }
    }
}

static void kill_group_locked(pid_t pid, int sig) {
    if (pid <= 0) return;
    if (::kill(-pid, sig) != 0) {
        ::kill(pid, sig);
    }
}

int reap_process_group(pid_t pid, bool cancel_now, ProcessControl* ctrl) {
    int status = 0;
    if (pid <= 0) return -1;

    auto try_reap_nonblock = [&](bool& reaped) -> bool {
        for (;;) {
            pid_t wrc = ::waitpid(pid, &status, WNOHANG);
            if (wrc == pid) {
                reaped = true;
                return true;
            }
            if (wrc < 0) {
                if (errno == EINTR) continue;
                reaped = true;
                status = -1;
                return false;
            }
            return false;
        }
    };

    if (cancel_now) {
        if (ctrl) {
            std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
            if (ctrl->active_pid == pid) kill_group_locked(pid, SIGTERM);
        } else {
            kill_group_locked(pid, SIGTERM);
        }

        bool reaped = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
            if (ctrl) {
                std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
                if (ctrl->active_pid != pid) {
                    reaped = true;
                    break;
                }
                if (try_reap_nonblock(reaped)) {
                    ctrl->active_pid = -1;
                    return status;
                }
                if (reaped) {
                    ctrl->active_pid = -1;
                    return -1;
                }
            } else {
                if (try_reap_nonblock(reaped)) return status;
                if (reaped) return -1;
            }
            usleep(10000);
        }

        if (!reaped) {
            if (ctrl) {
                std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
                if (ctrl->active_pid == pid) kill_group_locked(pid, SIGKILL);
            } else {
                kill_group_locked(pid, SIGKILL);
            }
        }
    }

    // Reap unconditionally before clearing active_pid so PID reuse cannot race
    // with ProcessControl::request_cancel().
    for (;;) {
        pid_t wrc = ::waitpid(pid, &status, 0);
        if (wrc == pid) {
            if (ctrl) {
                std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
                if (ctrl->active_pid == pid) ctrl->active_pid = -1;
            }
            return status;
        }
        if (wrc < 0 && errno == EINTR) continue;
        if (ctrl) {
            std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
            if (ctrl->active_pid == pid) ctrl->active_pid = -1;
        }
        return -1;
    }
}

#endif // !_WIN32

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string ytdlp_binary() {
    if (const char* env = std::getenv("MOUSIKI_YTDLP_PATH")) {
        std::error_code ec;
        if (env[0] != '\0' && fs::exists(env, ec)) return shell_quote(env);
    }

#ifdef _WIN32
    fs::path p = xdg_data_dir() / "bin" / "yt-dlp.exe";
#else
    fs::path p = xdg_data_dir() / "bin" / "yt-dlp";
#endif
    std::error_code ec;
    if (fs::exists(p, ec)) return shell_quote(p.string());

    return "yt-dlp";
}

#ifdef _WIN32
ProcResult run_capture(const std::string& cmd, bool merge_stderr, ProcessControl* ctrl) {
    ProcResult result;
    std::string out;
    result.exit_code = run_process_win(cmd, merge_stderr, ctrl,
                                       [&](const char* d, size_t n) { out.append(d, n); });
    result.cancelled = ctrl && ctrl->is_cancelled();
    if (!result.cancelled) result.out = std::move(out);
    ConsoleLog::instance().log_command(cmd, result.cancelled ? "(cancelled)" : result.out,
                                       result.exit_code);
    return result;
}
#else
// Uses posix_spawnp() (safe from multithreaded processes) with stdin redirected
// to /dev/null and POSIX_SPAWN_SETPGROUP so cancellation kills the entire
// child process group (sh + ffprobe/ffmpeg/etc.).
ProcResult run_capture(const std::string& cmd, bool merge_stderr, ProcessControl* ctrl) {
    ProcResult result;
    if (ctrl && ctrl->is_cancelled()) {
        result.cancelled = true;
        return result;
    }

    int out_pipe[2];
    if (pipe(out_pipe) != 0) {
        result.exit_code = -1;
        return result;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    if (merge_stderr) {
        posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDERR_FILENO);
    } else {
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    }
    posix_spawn_file_actions_addclose(&actions, out_pipe[1]);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);

    const char* argv[] = {"sh", "-c", cmd.c_str(), nullptr};
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "sh", &actions, &attr, const_cast<char* const*>(argv), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    close(out_pipe[1]);

    if (rc != 0) {
        close(out_pipe[0]);
        result.exit_code = -1;
        ConsoleLog::instance().log_command(cmd, std::string("spawn failed: ") + std::strerror(rc), result.exit_code);
        return result;
    }

    bool cancelled = false;
    if (ctrl) {
        std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
        ctrl->active_pid = pid;
        if (ctrl->is_cancelled()) {
            cancelled = true;
            kill_group_locked(pid, SIGTERM);
        }
    }

    std::array<char, 4096> buf{};
    std::ostringstream oss;
    while (!cancelled) {
        if (ctrl && ctrl->is_cancelled()) {
            cancelled = true;
            break;
        }
        if (ctrl) {
            struct pollfd pfd{};
            pfd.fd = out_pipe[0];
            pfd.events = POLLIN;
            int prc = poll(&pfd, 1, 25);
            if (prc < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (prc == 0) continue;
        }
        ssize_t n = read(out_pipe[0], buf.data(), buf.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        oss.write(buf.data(), static_cast<std::streamsize>(n));
    }
    close(out_pipe[0]);
    if (!cancelled) {
        result.out = oss.str();
    }

    int status = reap_process_group(pid, cancelled, ctrl);
    result.cancelled = cancelled;
    if (!cancelled && status >= 0 && WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    } else {
        result.exit_code = -1;
    }
    ConsoleLog::instance().log_command(cmd, cancelled ? "(cancelled)" : result.out, result.exit_code);
    return result;
}

#endif // _WIN32

} // namespace muisc
