#pragma once
#include <string>

namespace muisc {

struct ProcResult {
    std::string out;   // combined stdout (stderr redirected away unless merge_stderr=true)
    int exit_code = -1;
    bool ok() const { return exit_code == 0; }
};

// Runs `cmd` through the shell and captures stdout. Caller is responsible
// for shell-quoting any interpolated arguments (see shell_quote()).
ProcResult run_capture(const std::string& cmd, bool merge_stderr = false);

// Wraps a string in single quotes, safely escaping any embedded quotes,
// so it can be dropped into a shell command line.
std::string shell_quote(const std::string& s);

// Resolves the yt-dlp binary to actually invoke -- already shell-quoted,
// ready to drop straight into a command string (e.g. `ytdlp_binary() +
// " -4 --no-warnings ..."`).
//
// Prefers mousiki's own bundled standalone binary at
// $HOME/.local/share/mousiki/bin/yt-dlp (see setup.sh, which downloads
// it directly from yt-dlp's GitHub releases) over anything found via
// PATH. That standalone build has no Python dependency of its own at
// all -- it's a self-contained PyInstaller executable -- which is the
// actual point: users no longer need a working pip/pip3/pipx to get a
// functioning yt-dlp, which had been the single biggest source of setup
// friction.
//
// Falls back to the bare "yt-dlp" command (relying on PATH) when the
// bundled download doesn't apply -- chiefly Termux, which installs its
// own yt-dlp via `pkg install yt-dlp` instead (a standalone
// glibc-linked Linux PyInstaller binary won't run under Termux's bionic
// libc/proot environment anyway), or a manual yt-dlp install someone
// already has on PATH during development/testing.
std::string ytdlp_binary();

#ifdef _WIN32
// UTF-8 -> UTF-16 for the Win32 APIs (CreateProcessW &co). Declared here
// and defined in process_util.cpp so windows.h doesn't leak into every
// file that includes this header.
std::wstring utf8_to_wide(const std::string& s);
#endif

// Returns the `--extractor-args "..."` fragment to use when *downloading*
// audio from YouTube (not for metadata-only search).
//
// The old android-only client no longer exposes audio-only formats
// (YouTube SABR rollout), so yt-dlp silently falls back to format 18 -- a
// 360p muxed MP4 -- and then re-encodes its AAC track to Opus. With a JS
// runtime available, the web client can solve YouTube's JS challenges and
// returns the real audio-only streams (Opus 251 / AAC 140) instead.
// yt-dlp only auto-detects Deno, so that's what we check for; without it
// we keep the previous android args as a fallback so downloads still work.
std::string ytdlp_youtube_download_args();

} // namespace muisc
