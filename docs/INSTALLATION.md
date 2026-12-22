# Installation & Build Guide

Mousiki targets POSIX environments: Linux, Android (Termux), and macOS. OpenBSD is untested.

---

## 1. Dependencies

### Build-Time
| Dependency | Requirement | Notes |
| --- | --- | --- |
| CMake | `>= 3.16` | Configured in `CMakeLists.txt` |
| C++17 & C compiler | `clang`/`clang++` or `gcc`/`g++` | Tested with Clang `21.1.8` on Android ARM64 |
| `Threads` | POSIX threads (`pthread`) | Linked via `Threads::Threads` |
| `libcurl` (dev headers) | `CURL::libcurl` | Native HTTP/HTTPS lyrics fetching |
| `zlib` (dev headers) | `ZLIB::ZLIB` | KuGou KRC inflation |
| `miniaudio.h` | Vendored in `third_party/` | Downloaded by CMake only if missing |
| `kissfft` | Vendored in `third_party/kissfft/` | Downloaded by CMake only if missing |

### Runtime
| Tool | Required For | Notes |
| --- | --- | --- |
| `ffmpeg` + `ffprobe` | Opus/fallback decoding & metadata probing | Required for YouTube cache playback (`.opus`) and metadata panel |
| `yt-dlp` | Online search, streaming, playlist Bulk Add | Optional if using local files only |

> Python and `syncedlyrics` are **no longer required** for lyrics fetching (native C++ via `libcurl` + `zlib`). On Linux/macOS, `setup.sh` downloads a standalone `yt-dlp` binary; on Termux, install Termux's Bionic-libc `yt-dlp` package.

---

## 2. Install System Packages

### Android (Termux)
```bash
pkg install clang cmake make ffmpeg yt-dlp curl zlib
```

### Debian / Ubuntu
```bash
sudo apt-get update
sudo apt-get install -y cmake build-essential ffmpeg libcurl4-openssl-dev zlib1g-dev
```

### Arch Linux
```bash
sudo pacman -Sy --noconfirm cmake base-devel ffmpeg curl zlib
```

### Fedora
```bash
sudo dnf install -y cmake gcc-c++ make ffmpeg libcurl-devel zlib-devel
```

### macOS (Homebrew)
Xcode Command Line Tools already provide `libcurl` and `zlib`.
```bash
brew install cmake ffmpeg
```

---

## 3. Build from Source (Recommended)

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
```

### Compiler Flags (`CMakeLists.txt`)
- **Clang (`Release`):** `-Oz -DNDEBUG -ffunction-sections -fdata-sections -flto=thin` and linker flags `-Wl,--gc-sections -Wl,--icf=all -Wl,--build-id=none`
- **GCC (`Release`):** `-O3 -DNDEBUG -ffunction-sections -fdata-sections -flto` and linker flag `-Wl,--gc-sections`

> **Android/Termux note:** Always pass `-DCMAKE_BUILD_TYPE=Release` explicitly if you want a small optimized binary. Otherwise the Android toolchain may default to `RelWithDebInfo` (unstripped debug info, ~12 MB) before `CMakeLists.txt`'s fallback check runs (`KI-18`).

### Platform Audio Backends
CMake selects backends automatically:
- **Android:** `OpenSL ES` (`OpenSLES`, `log`, `android`)
- **Linux:** `PulseAudio` + `ALSA` (PipeWire intercepts via `pipewire-pulse` / `pipewire-alsa`)
- **macOS:** `Core Audio` (`CoreAudio`, `AudioToolbox`, `CoreFoundation`, `AudioUnit`)

`submodules/lyrics_pot/` is currently **not** part of the build.

---

## 4. Installing the Binary

```bash
# Termux
cp build/mousiki "$PREFIX/bin/mousiki"

# Linux / macOS
sudo cp build/mousiki /usr/local/bin/mousiki
```

Run from any terminal:
```bash
mousiki
```

---

## 5. Using `setup.sh` (Current Caveats)

`bash setup.sh` automates:
1. Platform detection (Termux, Linux, macOS) and dependency checks.
2. Downloading standalone `yt-dlp` to `$HOME/.local/share/mousiki/bin/yt-dlp` (skipped on Termux).
3. Configuring `$HOME/.config/yt-dlp/config` with `--extractor-args "youtube:player_client=android"` if no `player_client` rule exists.
4. Running `cmake -B build` and `cmake --build build`.
5. Optionally copying `./build/mousiki` to `$PREFIX/bin` or `/usr/local/bin`.

> **Known caveat (`KI-03`):** If `$HOME/.config/mousiki/config.txt` does not already exist, `setup.sh` attempts `cp config.txt "$CONFIG_DIR/config.txt"`, which fails because `config.txt` is not present in the repository root. Create an empty `$HOME/.config/mousiki/config.txt` first (Mousiki populates defaults on first exit), or build directly with CMake above.

---

## 6. Custom `yt-dlp` Binary Location

`ytdlp_binary()` (`src/common/process_util.cpp`) resolves in order:
1. `$MOUSIKI_YTDLP_PATH` (if set and the file exists)
2. `$HOME/.local/share/mousiki/bin/yt-dlp` (if the file exists)
3. `yt-dlp` on `PATH`
