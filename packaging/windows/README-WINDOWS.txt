=====================================================================
 MOUSIKI on Windows -- quick guide (no terminal knowledge needed)
=====================================================================

Mousiki is a terminal music player. On Windows it runs inside WSL
(Windows Subsystem for Linux) -- a free Windows feature that runs a
small Linux system right beside Windows. Everything is set up for you
automatically; you only click things.

---------------------------------------------------------------------
1. INSTALL
---------------------------------------------------------------------
Option A (recommended): run  mousiki-installer.exe
    - No admin password needed, nothing to configure.
    - If you left "Set up now" checked, it finishes the one-time
      setup right away (see step 2).

Option B (portable): just double-click  Mousiki.bat
    - It does the same thing: sets itself up on first run.

---------------------------------------------------------------------
2. FIRST RUN -- THE ONE-TIME SETUP
---------------------------------------------------------------------
On the very first launch Mousiki:
    - checks whether WSL is installed,
    - downloads mousiki (~40 MB) and installs it inside WSL.

If WSL is NOT installed yet, a guide page opens in your browser:
follow it (it needs admin rights and usually one restart), then
double-click Mousiki.bat again. That is the only manual part, once.

When setup asks for a password: that is your LINUX/WSL password --
the one you set when WSL first asked. Nothing shows on screen while
you type. That is normal. Press Enter after typing.

After that, every future launch opens the player directly.

---------------------------------------------------------------------
3. USING THE PLAYER
---------------------------------------------------------------------
Best looking: Windows Terminal (preinstalled on Windows 11, or free
from the Microsoft Store). On Windows 10 the plain black window works
too, just looks simpler.

Key bindings (all of them are also in the on-screen help):
    /            search your local music
    /s: <name>   search + stream a song online
    arrows       move around          p or Enter   play/pause
    n / b        next / previous      q            quit
    1 / 2        volume down/up       m / r        shuffle / repeat
    a / d        add/remove from queue

---------------------------------------------------------------------
4. USING YOUR WINDOWS MUSIC FILES
---------------------------------------------------------------------
By default mousiki looks in the Linux home folder inside WSL. To play
music that lives on Windows (e.g. C:\Users\YOU\Music), add one line
to its config file:

    1. In File Explorer's address bar type:   \\wsl$\Ubuntu\home\YOUR-WSL-USER
       (enable "show hidden files" to see .config)
    2. Open  .config\mousiki\config.txt  in Notepad
    3. Add a line like:
           LocalMusicPath=/mnt/c/Users/YOU/Music
       (Windows C:\ becomes /mnt/c/ inside WSL)
    4. Save, restart Mousiki.

---------------------------------------------------------------------
5. TROUBLESHOOTING
---------------------------------------------------------------------
* "WSL is not set up" message  -> follow the guide it opened, restart,
  double-click Mousiki.bat again.
* Setup failed / no distro     -> open PowerShell (Start menu, type
  "powershell") and run:   wsl --install -d Ubuntu
  restart, then double-click Mousiki.bat again.
* Weird characters in the window -> use Windows Terminal instead of
  the plain black window (Microsoft Store, free).
* Streaming not working after a
  while (YouTube changes things) -> in the Mousiki start-menu folder's
  WSL, updates come automatically with each mousiki release; you can
  also re-run Mousiki.bat /setup after deleting the old package, or
  simply install the newest Mousiki release again.

=====================================================================
