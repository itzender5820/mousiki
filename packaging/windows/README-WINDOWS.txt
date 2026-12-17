=====================================================================
 MOUSIKI on Windows -- quick guide (native build, no WSL, no
 terminal knowledge needed)
=====================================================================

Mousiki is a terminal music player that runs natively on Windows:
it opens in cmd, PowerShell, or Windows Terminal -- whichever you
double-click from. No Linux layer, no WSL.

---------------------------------------------------------------------
1. INSTALL
---------------------------------------------------------------------
Option A (recommended): run  mousiki-installer.exe
    - No admin password needed, nothing to configure.
    - It asks once whether to install ffmpeg (needed for online
      streaming) via winget -- say yes, or install it later with:
          winget install Gyan.FFmpeg

Option B (portable): unzip  mousiki-windows.zip  anywhere and
double-click  Mousiki.bat
    - mousiki.exe + yt-dlp.exe + Mousiki.bat stay together in that
      folder; the launcher uses the bundled yt-dlp automatically.

---------------------------------------------------------------------
2. FIRST RUN
---------------------------------------------------------------------
Double-click "Mousiki" (Start menu, desktop, or Mousiki.bat).
A terminal window opens with the player. That's it -- there is no
setup step after installing.

If the window shows odd characters, use Windows Terminal instead of
the plain black window: it's preinstalled on Windows 11, or free
from the Microsoft Store. (cmd/PowerShell work too, they just look
simpler.)

---------------------------------------------------------------------
3. USING THE PLAYER
---------------------------------------------------------------------
Key bindings (also shown in the on-screen help):
    /            search your local music
    /s: <name>   search + stream a song online
    arrows       move around          p or Enter   play/pause
    n / b        next / previous      q            quit
    1 / 2        volume down/up       m / r        shuffle / repeat
    a / d        add/remove from queue

---------------------------------------------------------------------
4. USING YOUR MUSIC FILES
---------------------------------------------------------------------
First launch creates the config at:
    %USERPROFILE%\.config\mousiki\config.txt

Point it at your music (Windows paths work directly -- no /mnt/
anything):
    LocalMusicPath=C:\Users\YOU\Music
Add as many LocalMusicPath= lines as you like, save, restart.

---------------------------------------------------------------------
5. REQUIREMENTS
---------------------------------------------------------------------
- Windows 10 or 11 (x64)
- ffmpeg for online streaming (the installer offers to get it;
  local file playback of mp3/flac/ogg/m4a works without it)
- Nothing else. yt-dlp ships inside the installer/zip.

---------------------------------------------------------------------
6. TROUBLESHOOTING
---------------------------------------------------------------------
* "ffmpeg not found" note at startup -> run once:
      winget install Gyan.FFmpeg
  (then open a NEW terminal window so PATH refreshes)
* Weird characters in the window -> use Windows Terminal.
* Streaming stopped working after a while (YouTube changes things
  often) -> install the newest Mousiki release; it ships a fresh
  yt-dlp.
* Antivirus/SmartScreen warns about the installer -> it's unsigned
  (no paid code-signing cert); "More info" -> "Run anyway".
* Audio problems -> mousiki uses WASAPI (the standard Windows audio
  API); check the app volume (1/2 keys) and your Windows volume
  mixer for "mousiki".

=====================================================================
