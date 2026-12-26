# Mousiki on Windows (native)

## Run
1. Install the helpers in PowerShell, then open a new window:
   `winget install Gyan.FFmpeg yt-dlp.yt-dlp`
2. In Windows Terminal, run `.\mousiki.exe`.

Music is read from `%USERPROFILE%\Music`. Settings are in `%USERPROFILE%\.config\mousiki`.

## Build it yourself
In the MSYS2 UCRT64 terminal, from the project folder: `bash windows/build.sh`.
Run the result from that terminal, because it uses the MSYS2 DLLs.

## Status
Cross-compiled with MinGW and tried under Wine only. Not yet tested on real Windows.
`test_housekeeping_and_regressions` now fails: it checks the POSIX-only policy and forbids a WIN32 branch.
