#include "process_util.h"
#include "console_log.h"
#include "platform.h"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace muisc {

namespace fs = std::filesystem;

std::string shell_quote(const std::string& s) {
#ifdef _WIN32
    // No cmd.exe is involved on Windows (run_capture goes straight to
    // CreateProcessW), so this only has to satisfy the target's own CRT
    // argument parsing: wrap in double quotes. A literal '"' cannot
    // appear in Windows file paths (illegal filename character) and the
    // URLs quoted here don't contain one, so no escaping is needed.
    // There is no shell to interpret '&' or '|' anyway.
    return "\"" + s + "\"";
#else
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
#endif
}

std::string ytdlp_binary() {
    // MOUSIKI_YTDLP_PATH is an explicit override for development/testing
    // -- not part of the normal resolution chain, and not something
    // setup.sh sets (same reasoning as MOUSIKI_PIPX_PATH before it:
    // nothing in the install flow persists an env var through to the
    // binary's later invocations, so this only ever matters if someone
    // exports it themselves in the shell that launches mousiki).
    if (const char* env = std::getenv("MOUSIKI_YTDLP_PATH")) {
        std::error_code ec;
        if (fs::exists(env, ec)) return shell_quote(env);
    }

#ifdef _WIN32
    // Portable/installer layout: a yt-dlp.exe shipped right next to
    // mousiki.exe wins over everything except the explicit env override
    // (both the .zip and the NSIS installer use this layout).
    {
        wchar_t exe_path[MAX_PATH] = {};
        DWORD n = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            fs::path candidate = fs::path(exe_path).parent_path() / L"yt-dlp.exe";
            std::error_code ec;
            if (fs::exists(candidate, ec)) {
                int len = WideCharToMultiByte(CP_UTF8, 0, candidate.c_str(), -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    std::string utf8(static_cast<size_t>(len - 1), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, candidate.c_str(), -1, utf8.data(), len, nullptr, nullptr);
                    return shell_quote(utf8);
                }
            }
        }
    }
#endif

#ifndef _WIN32
    const char* home = std::getenv("HOME");
    if (home) {
        fs::path p = fs::path(home) / ".local" / "share" / "mousiki" / "bin" / "yt-dlp";
        std::error_code ec;
        if (fs::exists(p, ec)) return shell_quote(p.string());
    }

    // System package locations: .deb/.rpm installs bundle the standalone
    // yt-dlp here (downloaded at package-build time, same asset setup.sh
    // fetches) so packaged installs work out of the box without the user
    // ever running setup.sh.
    for (const char* sys : {"/usr/lib/mousiki/bin/yt-dlp",
                            "/usr/libexec/mousiki/yt-dlp",
                            "/usr/local/lib/mousiki/bin/yt-dlp"}) {
        std::error_code ec;
        if (fs::exists(sys, ec)) return shell_quote(sys);
    }
#endif

    return "yt-dlp"; // PATH fallback -- Termux's pkg-installed copy, or a manual install
}

// True if an executable called `name` is on PATH. Plain PATH walk -- no
// shell involved, so no quoting concerns.
static bool on_path(const char* name) {
#ifdef _WIN32
    return SearchPathW(nullptr, utf8_to_wide(name).c_str(), L".exe", 0, nullptr, nullptr) != 0;
#else
    const char* path_env = std::getenv("PATH");
    if (!path_env) return false;
    std::stringstream ss(path_env);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty()) continue;
        std::string full = dir + "/" + name;
        if (access(full.c_str(), X_OK) == 0) return true;
    }
    return false;
#endif
}

std::string ytdlp_youtube_download_args() {
    static const bool has_deno = on_path("deno");
    if (has_deno) {
        return "--extractor-args \"youtube:player_client=default,web\"";
    }
    return "--extractor-args \"youtube:player_client=android;player_skip=webpage,configs,js\"";
}

// Deliberately NOT popen()/fork()+exec() — popen() forks, and fork()ing a
// multithreaded process is unsafe: if another thread holds a libc lock
// (malloc's arena lock, etc.) at the instant of fork(), the child
// inherits that lock permanently held with no thread left alive to
// release it, and can hang forever the next time it needs that lock —
// intermittently, depending on timing. That's invisible in a
// single-threaded program but became a real, hard-to-reproduce hang the
// moment loading/search/lyrics started running on background threads
// concurrently. posix_spawn() is specified to be safe to call from a
// multithreaded process (no full fork() semantics), which is why this
// swaps to it instead of trying to patch around popen().
#ifdef _WIN32

ProcResult run_capture(const std::string& cmd, bool merge_stderr) {
    ProcResult result;

    // No shell on Windows: every mousiki command line is a plain
    // `program "arg" "arg"` line (none of them use &&, pipes, redirection
    // or variables -- the callers build them that way on purpose), and
    // CreateProcessW parses the first quote-aware token of lpCommandLine
    // as the executable, resolving bare names (ffprobe, ffmpeg,
    // yt-dlp.exe) through PATH exactly like a shell would. Going straight
    // to CreateProcess instead of cmd.exe /c also keeps yt-dlp's
    // --print "%(title)s" templates and the '&' inside quoted filter
    // strings byte-exact -- cmd.exe would expand or eat both.

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;
    HANDLE out_read = nullptr, out_write = nullptr;
    if (!CreatePipe(&out_read, &out_write, &sa, 0)) {
        result.exit_code = -1;
        return result;
    }
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0); // child must not keep the read end

    // NUL stands in for /dev/null: children never see our console, so
    // ffmpeg can't read keystrokes and leave the console in a state that
    // breaks our input loop (the exact bug the POSIX stdin redirect
    // fixes -- see the long comment in the POSIX branch below).
    HANDLE h_nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
    if (h_nul == INVALID_HANDLE_VALUE) {
        CloseHandle(out_read);
        CloseHandle(out_write);
        result.exit_code = -1;
        return result;
    }
    SetHandleInformation(h_nul, HANDLE_FLAG_INHERIT, TRUE);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = h_nul;
    si.hStdOutput = out_write;
    si.hStdError  = merge_stderr ? out_write : h_nul;

    std::wstring cmdline = utf8_to_wide(cmd);
    std::vector<wchar_t> cmdline_buf(cmdline.begin(), cmdline.end());
    cmdline_buf.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdline_buf.data(), nullptr, nullptr, TRUE,
                        0, nullptr, nullptr, &si, &pi)) {
        DWORD err = GetLastError();
        CloseHandle(h_nul);
        CloseHandle(out_read);
        CloseHandle(out_write);
        result.exit_code = -1;
        ConsoleLog::instance().log_command(cmd, "CreateProcess failed (win32 error " + std::to_string(err) + ")", result.exit_code);
        return result;
    }
    CloseHandle(h_nul);
    CloseHandle(out_write); // parent never writes; the child has its own inherited copy

    std::array<char, 4096> buf{};
    std::ostringstream oss;
    DWORD n = 0;
    while (ReadFile(out_read, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr) && n > 0) {
        oss.write(buf.data(), static_cast<std::streamsize>(n));
    }
    CloseHandle(out_read);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    result.out = oss.str();
    result.exit_code = static_cast<int>(exit_code);
    ConsoleLog::instance().log_command(cmd, result.out, result.exit_code);
    return result;
}

#else  // !_WIN32

ProcResult run_capture(const std::string& cmd, bool merge_stderr) {
    ProcResult result;

    int out_pipe[2];
    if (pipe(out_pipe) != 0) {
        result.exit_code = -1;
        return result;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    // Every subprocess we spawn was inheriting our own stdin -- i.e. the
    // terminal, in raw mode, which is exactly what poll_key() reads
    // from. That's harmless for something like ffprobe that never
    // touches stdin, but ffmpeg specifically reads keystrokes for
    // interactive control (pause/quit/etc) whenever stdin is a real TTY,
    // and manipulates termios to do it -- when it exits it can leave the
    // terminal back in canonical/line-buffered mode instead of raw,
    // which turns our normally non-blocking key read into a blocking
    // one and stalls the whole render loop until a keypress+Enter
    // happens to satisfy it. Redirecting every child's stdin to
    // /dev/null here means no subprocess we spawn can ever see or touch
    // our terminal, regardless of what that program's stdin behavior is.
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addclose(&actions, out_pipe[0]);           // child doesn't read
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    if (merge_stderr) {
        posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDERR_FILENO);
    } else {
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    }
    posix_spawn_file_actions_addclose(&actions, out_pipe[1]);           // close the now-duped fd

    // posix_spawnp (not posix_spawn) + a bare "sh" resolves through PATH
    // instead of assuming /bin/sh exists — Termux's filesystem lives
    // under its own prefix, not the standard FHS layout, so a hardcoded
    // /bin/sh here silently failed every subprocess call (ffprobe,
    // yt-dlp, everything routed through this function) with no
    // diagnostic visible to the user.
    const char* argv[] = {"sh", "-c", cmd.c_str(), nullptr};
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "sh", &actions, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(out_pipe[1]); // parent never writes

    if (rc != 0) {
        close(out_pipe[0]);
        result.exit_code = -1;
        // Every subprocess mousiki runs goes through here, so this is
        // the single point that can log "==> cmd" + whatever the OS
        // actually told us about why it didn't run at all (posix_spawnp
        // returns the errno value directly, it doesn't set errno).
        ConsoleLog::instance().log_command(cmd, std::string("spawn failed: ") + std::strerror(rc), result.exit_code);
        return result;
    }

    std::array<char, 4096> buf{};
    std::ostringstream oss;
    ssize_t n;
    while ((n = read(out_pipe[0], buf.data(), buf.size())) > 0) {
        oss.write(buf.data(), static_cast<std::streamsize>(n));
    }
    close(out_pipe[0]);
    result.out = oss.str();

    int status = 0;
    if (waitpid(pid, &status, 0) == pid && WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    } else {
        result.exit_code = -1;
    }
    ConsoleLog::instance().log_command(cmd, result.out, result.exit_code);
    return result;
}

#endif  // _WIN32

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

} // namespace muisc
