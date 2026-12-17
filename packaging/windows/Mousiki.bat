@echo off
setlocal EnableDelayedExpansion
chcp 65001 >nul
rem =====================================================================
rem  Mousiki launcher for Windows
rem ---------------------------------------------------------------------
rem  mousiki is a Linux terminal music player. On Windows it runs inside
rem  WSL (Windows Subsystem for Linux) -- the officially supported way
rem  to run mousiki on Windows.
rem
rem  WHAT THIS FILE DOES:
rem    1st double-click : checks WSL, downloads + installs mousiki inside
rem                       it (one time, ~40 MB), then opens the player.
rem    after that       : just opens mousiki. Nothing else to do.
rem
rem  Usage:  Mousiki.bat          -> set up (if needed) + open the player
rem          Mousiki.bat /setup   -> only do the one-time setup, don't open
rem =====================================================================

title Mousiki

set "SETUP_ONLY=0"
if /i "%~1"=="/setup" set "SETUP_ONLY=1"

set "RELEASE_DEB=https://github.com/Basheer-io/mousiki/releases/latest/download/mousiki-linux-amd64.deb"

rem ---------------------------------------------------------------
rem 1. Is WSL usable at all?
rem ---------------------------------------------------------------
where wsl.exe >nul 2>&1
if errorlevel 1 goto NOWSL

wsl.exe --status >nul 2>&1
if errorlevel 1 goto NOWSL

rem ---------------------------------------------------------------
rem 2. Is mousiki already installed inside WSL?
rem ---------------------------------------------------------------
wsl.exe -e sh -lc "command -v mousiki" >nul 2>&1
if not errorlevel 1 goto LAUNCH

echo.
echo  [Mousiki] First run -- setting mousiki up inside WSL.
echo  [Mousiki] One time only, downloads about 40 MB.
echo.
echo  [Mousiki] If it asks for a password, that is your LINUX/WSL password
echo  [Mousiki] (the one you set when WSL first asked). Letters will NOT
echo  [Mousiki] show on screen while you type -- that is normal. Press
echo  [Mousiki] Enter after typing it.
echo.

rem Everything happens inside WSL: download the .deb there and hand it to
rem apt, so no Windows-path-to-WSL-path translation is ever needed.
wsl.exe -e sh -lc "curl -fsSL -o /tmp/mousiki-setup.deb '%RELEASE_DEB%' && sudo apt-get install -y /tmp/mousiki-setup.deb && rm -f /tmp/mousiki-setup.deb"
if errorlevel 1 goto SETUPFAIL

echo  [Mousiki] Setup complete!
echo.
if "%SETUP_ONLY%"=="1" exit /b 0

rem ---------------------------------------------------------------
rem 3. Launch: prefer Windows Terminal (best rendering), else this window
rem ---------------------------------------------------------------
:LAUNCH
where wt.exe >nul 2>&1
if not errorlevel 1 (
    start "" wt.exe -w new wsl.exe -e mousiki
    exit /b 0
)
wsl.exe -e mousiki
exit /b %errorlevel%

rem ---------------------------------------------------------------
rem Error exits
rem ---------------------------------------------------------------
:NOWSL
echo.
echo  [Mousiki] Windows Subsystem for Linux ^(WSL^) is not set up on this PC yet.
echo  [Mousiki] It is a free, one-time Windows feature ^(needs admin rights and
echo  [Mousiki] usually a restart^). Opening the official install guide...
echo.
start "" "https://learn.microsoft.com/en-us/windows/wsl/install"
echo  [Mousiki] After WSL is installed ^(and you restart if it asked you to^),
echo  [Mousiki] double-click Mousiki.bat again -- it will finish the rest
echo  [Mousiki] automatically.
echo.
pause
exit /b 1

:SETUPFAIL
echo.
echo  [Mousiki] Setup did not finish. Common fixes:
echo.
echo    - No Linux distro inside WSL yet?  Open PowerShell and run:
echo          wsl --install -d Ubuntu
echo      then restart, and double-click Mousiki.bat again.
echo    - Download failed?  Check your internet connection / proxy and
echo      double-click Mousiki.bat again.
echo    - Wrong password?  Double-click Mousiki.bat again and type it
echo      carefully ^(nothing shows while typing^).
echo.
pause
exit /b 1
