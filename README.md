<div align="center">Mousiki 🎵

> [!NOTE]
> **Developer note:** Mousiki is released under the Apache License 2.0.
> You are free to use, modify, fork, re-distribute, and sell the software,
> subject to the terms of the license.

![Stars](https://img.shields.io/github/stars/itzender5820/mousiki?style=social)
![License](https://img.shields.io/badge/License-Apache_2.0-pink.svg)
![Language](https://img.shields.io/badge/Language-C++17-orange.svg)
![Platform](https://img.shields.io/badge/Platform-Linux_%7C_Android_%7C_MacOS-brightgreen.svg)
[![깃밥](https://www.gitbap.com/badge/itzender5820/mousiki.svg)](https://www.gitbap.com/r/itzender5820/mousiki)
![Forks](https://img.shields.io/github/forks/itzender5820/mousiki?style=social)

Mousiki is a terminal music player built from the ground up for people who prefer control, simplicity, and a keyboard. It's a
fast, focused TUI (Terminal User Interface) without unnecessary interface layers — fully keyboard-driven and configurable, wit
h spectrum visualizers, synced lyrics, and online streaming, all without leaving your terminal.

``Personal preference is not a compromise—it's the design goal.``
</div>

> [!NOTE]
> **Development Status: Temporarily on Hold**
> Upstream development for Mousiki are paused due to academic commitments.
> * **Looking for more features?** Check out the actively maintained, full-featured fork **[Mousiki Plus](https://github.com/StSchwerdtfeger/mousiki-plus)** by [@StSchwerdtfeger](https://github.com/StSchwerdtfeger)
> * **Looking for tiny and minimal?** This version stays lightweight

<div along="center">
## Preview

![Mousiki Preview](./preview.gif)

</div>

## ✨ Features

- **Local Music Playback:** Instantly browse and play your local music files.
- **Online Search & Streaming:** Search and stream tracks directly from online sources.
- **Synced Lyrics:** Real-time, word-by-word active lyrics highlighting as the song plays.
- **Visualizers:** Real-time FFT spectrum, waveform rendering, and spinning disk art.
- **Queue Management:** Effortless queueing, shuffling, and repeating.
- **Highly Configurable:** Tweak colors, visualizer fluidity, animations, and hotkeys to match your exact workflow.

## 🚀 Supported Platforms

- **Native Support:** **Linux**, **macOS**, and **Android (Termux)**.
- **Windows:** **native** (new) -- runs directly in cmd / PowerShell / Windows Terminal via a double-clickable installer. Fresh port; real-world feedback from Windows machines very welcome.

## 📦 Installation Guide

Choose the method that matches your system and comfort level.

---

### 🎯 Quick Start (Pre-built Binaries — Recommended)

Grab the latest release from the [Releases page](https://github.com/Basheer-io/mousiki/releases), install, done. The app appears in your **Start menu / Launchpad / app menu** as "Mousiki" — clicking it opens a terminal window and starts the player.

| System | Download | How to Install |
| :--- | :--- | :--- |
| **Windows 10/11 (x64)** | `mousiki-installer.exe` | Run it (no admin needed). Native build — no WSL. Optionally installs **ffmpeg** via winget for online streaming. Portable alternative: `mousiki-windows.zip` (contains `mousiki.exe`, `yt-dlp.exe`, `Mousiki.bat`). Full guide: `packaging/windows/README-WINDOWS.txt` |
| **macOS (Apple Silicon / Intel)** | `Mousiki-macos-*.zip` | Unzip, drag `Mousiki.app` to **Applications**. First launch: right-click → **Open** (app isn't notarized yet). Needs **ffmpeg** once: `brew install ffmpeg` |
| **Ubuntu / Debian / Mint / Pop!_OS** | `mousiki_*_amd64.deb` | Double-click → **Software Install**, or `sudo apt install ./mousiki_*.deb`. Bundles yt-dlp; pulls ffmpeg automatically. |
| **Fedora / RHEL / Alma / Rocky** | `mousiki-*.rpm` | Double-click in **GNOME Software**, or `sudo dnf install ./mousiki-*.rpm`. Bundles yt-dlp; pulls ffmpeg automatically. |
| **Any Linux (per-user, no sudo)** | `packaging/linux/install.sh` | `bash packaging/linux/install.sh` — installs to `~/.local`, no package manager needed. |

All Linux packages (`.deb`, `.rpm`, `install.sh`) ship the same tree: the player on `PATH`, a bundled `yt-dlp` (where the app looks first), a terminal-launching `.desktop` entry, and icons. On Windows the installer/zip ships `mousiki.exe` + `yt-dlp.exe` + a launcher that the app finds its bundled yt-dlp through.

Every release is built automatically by `.github/workflows/release.yml`: push a `v*` tag and all five artifacts above are attached to the Release.

---

### 🛠️ Build from Source (Developers / Custom Builds)

If you want to hack on mousiki or need a custom build:

#### Prerequisites
| Platform | Command |
| :--- | :--- |
| **Debian/Ubuntu/Mint** | `sudo apt install cmake g++ libcurl4-openssl-dev zlib1g-dev ffmpeg` |
| **Fedora/RHEL** | `sudo dnf install cmake gcc-c++ libcurl-devel zlib-devel ffmpeg` |
| **Arch/Manjaro** | `sudo pacman -S cmake gcc curl zlib ffmpeg` |
| **macOS** | `brew install cmake curl zlib ffmpeg` (needs [Homebrew](https://brew.sh)) |
| **Windows** | Use the CI (`.github/workflows/release.yml`) — or install **Visual Studio 2022** + **vcpkg**, then `vcpkg install curl:x64-windows-static zlib:x64-windows-static` |

#### Build Steps
```bash
git clone https://github.com/Basheer-io/mousiki.git
cd mousiki

# Standard cmake build (Linux/macOS)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# Run directly
./build/mousiki
```

**Windows (MSVC + vcpkg):**
```cmd
cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build --config Release
# Output: build\Release\mousiki.exe
```

---

### 📦 Alternative / Portable Installs

| Method | Who It's For | Command |
| :--- | :--- | :--- |
| **Linux per-user (no sudo)** | Users without root, or distros without .deb/.rpm | `bash packaging/linux/install.sh` → `~/.local/bin/mousiki` |
| **Windows portable zip** | USB stick, no admin, no installer | Download `mousiki-windows.zip`, unzip, run `Mousiki.bat` |
| **WSL (legacy path)** | If you prefer WSL on Windows | Follow the Linux `.deb` instructions inside WSL |

---

### ✅ Verify It Works

After any install method:
1. Open **Mousiki** from your app menu / Start menu / Launchpad.
2. A terminal window opens with the player.
3. Press `/` and type a song/artist name → **Enter** to search locally.
4. Press `/s: ` followed by a query → **Enter** to search + stream online.
5. Press `q` to quit.

If online streaming says "ffmpeg not found":
- **Windows**: run `winget install Gyan.FFmpeg` (or let the installer do it), then **open a new terminal**.
- **macOS**: `brew install ffmpeg`
- **Linux**: already pulled by the package; if not, `sudo apt install ffmpeg` / `sudo dnf install ffmpeg`.

---

### ⚙️ Configuration (Optional)

First run creates a config file at:
- **Linux/macOS**: `~/.config/mousiki/config.txt`
- **Windows**: `%USERPROFILE%\.config\mousiki\config.txt`

Common tweaks:
```ini
# Add your music folders (as many as you like)
LocalMusicPath=/home/you/Music
LocalMusicPath=/mnt/external/Music

# On Windows, paths work directly:
LocalMusicPath=C:\Users\You\Music
```

Restart Mousiki after editing.

---

### 🔧 Troubleshooting

| Symptom | Fix |
| :--- | :--- |
| "ffmpeg not found" on startup | Install ffmpeg (see above), then open a **new** terminal/launcher. |
| Weird characters / broken UI | Use **Windows Terminal** (preinstalled on Win11, Store on Win10) or a modern terminal on Linux/macOS. |
| Streaming stops working (YouTube changes often) | Update to the latest Mousiki release — it ships a fresh `yt-dlp`. |
| Windows SmartScreen / "unverified app" | Right-click installer → **More info** → **Run anyway**. (No paid code-signing cert yet.) |
| Audio doesn't play | Check in-app volume (`1`/`2` keys) and your system volume mixer for "mousiki". |

---

## 🛠️ Getting Started
<div align="center">
  
## Default Keybindings

Configurable in `$HOME/.config/mousiki/config.txt`.

### Search & Playback
| Action | Default (Vim) | Arrows Scheme | Emacs Scheme | Description |
| :--- | :--- | :--- | :--- | :--- |
| **Local Search** | `/` | `/` | `Ctrl+S` | Filter and search local library |
| **Online Stream Search** | `/s: <query>` | `/s: <query>` | `Ctrl+S :` | Search and stream music online |
| **Download Stream** | `y` | `y` | `y` | Download currently streaming track |
| **Play / Pause** | `p` / `Enter` | `Space` / `Enter` | `Ctrl+Space` | Toggle playback |
| **Next / Previous Track** | `n` / `b` | `→` / `←` | `Ctrl+N` / `Ctrl+P` | Skip between songs |
| **Seek** | `←` / `→` | `←` / `→` | `←` / `→` | Seek backward / forward |
| **Volume** | `1` / `2` | `+` / `-` | `Ctrl++` / `Ctrl+-` | Decrease / Increase volume |
| **Cycle Play Mode** | `m` | `m` | `m` | List → Loop → Shuffle → Stop → Repeat Queue |

### Navigation & Queue
| Action | Default (Vim) | Arrows Scheme | Emacs Scheme | Description |
| :--- | :--- | :--- | :--- | :--- |
| **Navigate** | `↑` / `↓` | `↑` / `↓` | `↑` / `↓` | Move selection |
| **Switch Panels** | `Tab` | `Tab` | `Tab` | Cycle between UI panels |
| **Add to Queue** | `a` | `a` | `Ctrl+A` | Enqueue selected track |
| **Remove from Queue** | `d` | `d` | `Ctrl+D` | Dequeue selected track |
| **Filter by Folder** | `f` | `f` | `Ctrl+F` | Apply folder filter |
| **Clear Filter** | `c` | `c` | `Ctrl+C` | Reset active search/filters |
| **Quit** | `q` | `q` | `Ctrl+Q` | Exit application |

### Other Useful Keys
| Action | Default (Vim) | Arrows Scheme | Emacs Scheme | Description |
| :--- | :--- | :--- | :--- | :--- |
| **Mute** | `x` | `x` | `Ctrl+X` | Toggle mute (volume 0 without pausing) |
| **Mute (toggle)** | `x` | `x` | `Ctrl+X` | Toggle mute without pausing |
| **Save Stream** | `y` | `y` | `y` | Save cached stream to local music folder |
| **Retry Lyrics** | `l` | `l` | `l` | Manual title/artist override for lyrics |
| **Waveform Style** | `w` | `w` | `w` | Toggle raw/smooth waveform |
| **Cycle Sort** | `T` | `T` | `T` | Cycle local list sort (folder/title/artist) |
| **Refresh UI** | `k` | `k` | `Ctrl+L` | Force full redraw |
| **Console/Logs** | `t` | `t` | `Ctrl+T` | Open console overlay |
| **Cheatsheet** | `?` | `?` | `?` | **Show this help** |
| **Settings** | `s` | `s` | `s` | Open settings panel |
| **Escape** | `Esc` | `Esc` | `Esc` | Return to local library, clear filters |

</div>

### Key Scheme Preset
Change the default key bindings without editing individual hotkeys:

```ini
# In config.txt
KeyScheme=vim      # default: vim-like (/, n/b, p, 1/2)
KeyScheme=arrows   # arrow-heavy (Enter=play, +=vol, arrows=nav)
KeyScheme=emacs    # emacs-like (C-s search, C-n/C-p next/prev)
```

Set in Settings → Animation tab → KeyScheme, or add `KeyScheme=arrows` to your `config.txt`. Changing the scheme automatically re-binds all defaults.

### Persistent Key Hints
A context-sensitive hint bar at the bottom of the screen shows the most relevant keys for the current screen (e.g., "↑/↓ navigate · Enter play · / search · /s: stream · a queue · q quit · ? help"). It updates automatically as you switch panels or modes.

### Running the App

After a successful build, you can start the player with:
```bash
./build/mousiki
```

## ⚙️ Configuration

Your configuration file will be automatically generated at `$HOME/.config/mousiki/config.txt`. From there, you have complete freedom to customize Mousiki.

### Adding Custom Music Paths
You can easily tell Mousiki where to look for your music. Simply add multiple `LocalMusicPath` entries in your `config.txt`:

```ini
# Add as many custom paths as you need:
LocalMusicPath=/custom/path
LocalMusicPath=/home/user/Music
```

## 🙏 Attribution & Dependencies

Mousiki stands on the shoulders of giants. A huge thank you to the developers behind these awesome open-source projects that make Mousiki tick:

- **[miniaudio](https://github.com/mackron/miniaudio):** An incredible single-file audio playback and capture library.
- **[kissfft](https://github.com/mborgerding/kissfft):** A wonderfully simple and lightweight real-input FFT library (powering the spectrum visualizer).
- **[yt-dlp](https://github.com/yt-dlp/yt-dlp):** The backend magic for our online search and streaming capabilities.
- **libcurl:** used directly (no Python) to fetch synced lyrics from Better Lyrics (primary) and [LRCLIB](https://lrclib.net) (fallback). yt-dlp handles all YouTube search/streaming; setup.sh installs its standalone binary, so no Python is needed for that either.
- **[FFmpeg](https://ffmpeg.org/):** The Swiss army knife of multimedia handling.

<div align="center">

## 📜 License

This project is open-sourced under the [Apache License 2.0](LICENSE). 

## Star History

<a href="https://www.star-history.com/?repos=itzender5820%2Fmousiki&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=itzender5820/mousiki&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=itzender5820/mousiki&type=date&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=itzender5820/mousiki&type=date&legend=top-left" />
  </picture>
</a>

---
*Crafted with ❤️ for the terminal by [itzender5820](https://github.com/itzender5820)*


<p align="center">
  <img
    src="https://raw.githubusercontent.com/mayankchaudhary26/Cool-Readme-ideas/refs/heads/master/data/trust%20me.gif"
    alt="Trust me"
  />
</p>

</div>
