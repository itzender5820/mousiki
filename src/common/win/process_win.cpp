// Added by Salman Basheer M S, 2026: native Windows support.
#ifdef _WIN32
#include "process_win.h"
#include <windows.h>
#include <array>
#include <vector>

namespace muisc {

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// Splits the POSIX-style quoting used by the callers into an argv.
std::vector<std::string> split_command(const std::string& cmd) {
    std::vector<std::string> args;
    std::string cur;
    bool in_word = false;
    char quote = 0;
    for (size_t i = 0; i < cmd.size(); ++i) {
        char c = cmd[i];
        if (quote) {
            if (c == quote) quote = 0;
            else cur += c;
        } else if (c == '\'' || c == '"') {
            quote = c;
            in_word = true;
        } else if (c == '\\' && i + 1 < cmd.size() && cmd[i + 1] == '\'') {
            cur += cmd[++i];
            in_word = true;
        } else if (c == ' ') {
            if (in_word) args.push_back(cur);
            cur.clear();
            in_word = false;
        } else {
            cur += c;
            in_word = true;
        }
    }
    if (in_word) args.push_back(cur);
    return args;
}

// Quotes one argument following the MSVC runtime's parsing rules.
std::wstring quote_arg(const std::wstring& a) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') out.append(slashes * 2 + 1, L'\\');
        else out.append(slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    out += L'"';
    return out;
}

bool is_file(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// Looks next to mousiki.exe, then on PATH. The current directory is skipped on
// purpose so a stray ffmpeg.exe in a music folder is never executed.
std::wstring find_program(const std::wstring& name) {
    if (name.find_first_of(L"\\/") != std::wstring::npos) return name;
    std::wstring file = name;
    if (file.find(L'.') == std::wstring::npos) file += L".exe";

    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, &self[0], (DWORD)self.size()));
    std::wstring dirs = self.substr(0, self.find_last_of(L'\\')) + L";";

    std::wstring path(32768, L'\0');
    path.resize(GetEnvironmentVariableW(L"PATH", &path[0], (DWORD)path.size()));
    dirs += path;

    size_t start = 0;
    while (start < dirs.size()) {
        size_t end = dirs.find(L';', start);
        if (end == std::wstring::npos) end = dirs.size();
        std::wstring dir = dirs.substr(start, end - start);
        start = end + 1;
        if (dir.empty()) continue;
        std::wstring candidate = dir + L"\\" + file;
        if (is_file(candidate)) return candidate;
    }
    return L"";
}

} // namespace

void ProcessControl::request_cancel() {
    cancel.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lk(pid_mutex);
    if (job) TerminateJobObject(static_cast<HANDLE>(job), 1);
}

int run_process_win(const std::string& cmd, bool merge_stderr, ProcessControl* ctrl,
                    const std::function<void(const char*, size_t)>& on_data) {
    std::vector<std::string> args = split_command(cmd);
    if (args.empty() || (ctrl && ctrl->is_cancelled())) return -1;

    std::wstring program = find_program(widen(args[0]));
    if (program.empty()) return -1;
    if (args[0].find("yt-dlp") != std::string::npos) {
        args.insert(args.begin() + 1, {"--encoding", "utf-8"});
    }

    std::wstring line = quote_arg(program);
    for (size_t i = 1; i < args.size(); ++i) line += L" " + quote_arg(widen(args[i]));

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 16)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    // Only these two handles are inherited, so parallel spawns cannot keep
    // each other's pipes open.
    HANDLE inherit[2] = {nul, wr};
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<char> attr_buf(attr_size);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size);
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                              sizeof(inherit), nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul;
    si.StartupInfo.hStdOutput = wr;
    si.StartupInfo.hStdError = merge_stderr ? wr : nul;
    si.lpAttributeList = attrs;

    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(program.c_str(), &line[0], nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                             nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    CloseHandle(wr);
    CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }

    // The job takes the child's own children down with it (yt-dlp -> ffmpeg).
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, pi.hProcess);
    if (ctrl) {
        std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
        ctrl->job = job;
        if (ctrl->is_cancelled()) TerminateJobObject(job, 1);
    }
    ResumeThread(pi.hThread);

    std::array<char, 65536> buf{};
    bool cancelled = false;
    for (;;) {
        if (ctrl && ctrl->is_cancelled()) {
            cancelled = true;
            break;
        }
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;
        if (avail == 0) {
            Sleep(5);
            continue;
        }
        DWORD n = 0;
        if (!ReadFile(rd, buf.data(), (DWORD)buf.size(), &n, nullptr) || n == 0) break;
        on_data(buf.data(), n);
    }
    CloseHandle(rd);

    if (cancelled) TerminateJobObject(job, 1);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (ctrl) {
        std::lock_guard<std::mutex> lk(ctrl->pid_mutex);
        ctrl->job = nullptr;
    }
    CloseHandle(job);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return cancelled ? -1 : static_cast<int>(code);
}

} // namespace muisc
#endif
