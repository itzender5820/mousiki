@echo off
setlocal EnableDelayedExpansion
chcp 65001 >nul
rem =====================================================================
rem  Mousiki launcher for Windows -- native build, no WSL needed.
rem ---------------------------------------------------------------------
rem  Double-click to open the player. mousiki.exe (and preferably
rem  yt-dlp.exe) must sit next to this file -- the installer puts them
rem  there; the portable .zip ships them together.
rem
rem  Works from: double-click, cmd.exe, PowerShell, Windows Terminal.
rem =====================================================================

title Mousiki
cd /d "%~dp0"

if not exist "%~dp0mousiki.exe" (
    echo [Mousiki] mousiki.exe not found next to this launcher.
    echo [Mousiki] Re-run the installer, or put mousiki.exe in this folder.
    pause
    exit /b 1
)

rem Use the yt-dlp.exe shipped next to us when there is one.
if exist "%~dp0yt-dlp.exe" set "MOUSIKI_YTDLP_PATH=%~dp0yt-dlp.exe"

rem ffmpeg is needed for online streaming + some local files. Warn
rem (don't block) when it's missing, with the one-line install command.
where ffmpeg >nul 2>&1
if errorlevel 1 (
    echo [Mousiki] note: ffmpeg not found -- online streaming needs it.
    echo [Mousiki] install it once with:   winget install Gyan.FFmpeg
    echo.
)

mousiki.exe %*
if errorlevel 1 (
    echo.
    echo [Mousiki] exited with an error code.
    pause
)
