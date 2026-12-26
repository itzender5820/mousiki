# Mousiki [ BETA ]

Fast, lean C++17 terminal music player built around a native POSIX TUI with minimal runtime dependencies.

> **Design philosophy:** "Personal preference is not a compromise—it's the design goal."

<div align="center">

![Language](https://img.shields.io/badge/Language-C%2B%2B17-blue?style=flat&logo=cplusplus)
![license](https://img.shields.io/badge/license-Apache%202.0-yellowgreen?style=flat&logo=Apache)

![Linux](https://img.shields.io/badge/Linux-Tested-success?style=flat&logo=linux)
![MacOS](https://img.shields.io/badge/MacOS-Tested-success?style=flat&logo=apple)
![android](https://img.shields.io/badge/android-Tested-success?style=flat&logo=android)
![OpenBSD](https://img.shields.io/badge/OpenBSD-Untested-critical?style=flat&logo=openbsd)
</div>

---

## Why `[ BETA ]`?

I usually develop and manage Mousiki's Git history locally, and it has been about 3 months since the last update. I finally have holiday time with a lot of features and improvements planned in mind — the first step is pushing this **new directory structure** cleanly before landing the rest of the roadmap.

# PREVIEW

![Mousiki Preview](./preview.gif)

### Historical Achivements

<div align="center">
<a href="https://trendshift.io/repositories/220724?utm_source=trendshift-badge&amp;utm_medium=badge&amp;utm_campaign=badge-trendshift-220724" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/220724/daily?language=C%2B%2B" alt="itzender5820%2Fmousiki | Trendshift" width="250" height="55"/></a>
</div>

### Community Forks

> [!NOTE]
> mousiki focuses strictly on a lightweight, POSIX-compliant experience. If you need native Win32 support or a more feature-rich fork, check out [mousiki-plus](https://github.com/StSchwerdtfeger/mousiki-plus) by [StSchwerdtfeger](https://github.com/StSchwerdtfeger).

### Not Yet Implemented (Staged Files & Markdown Plans)

- **Empty placeholder source & test files** (0-byte scaffolds kept for the new layout):
  - `src/backend/online_music/source.h`
  - `src/common/console/tty_control.{h,cpp}`
  - `src/common/core_maths/math_util.h`
  - `src/frontend/settings_ui/settings_overlay.{h,cpp}`
  - `src/frontend/visualizer/oscilloscope_visualizer.{h,cpp}`, `src/frontend/visualizer/visualizer.h`
  - `tests/broken_audio.cpp`, `tests/stub_pcm.cpp` (no automated test suite wired into `CMakeLists.txt` yet — `KI-21`)
- **Config & docs plans not yet wired into runtime:**
  - [docs/FILESYSTEM.md](docs/FILESYSTEM.md) (Section 2) — final planned XDG directory layout (`.cache/mousiki/{lrc,music}`, `.local/lib/mousiki/`, `.local/share/mousiki/{playlist,profile,usr}`, `.local/state/mousiki/{last_session.toml,logs,user_history.toml}`); runtime still uses Section 1 paths (`KI-19`) except `config.toml`, which is now active.
  - [SUPPORT.md](SUPPORT.md) — `MSK-*` error-code registry; only `MSK-PLY005` is currently emitted in source, while other messages remain free-form (`KI-12`).
  - [docs/FEATURES.md](docs/FEATURES.md) — planned features not yet implemented (playlists, favorites & liked songs, gapless playback & crossfade, 16-band EQ / audio effects / spatial audio, ReplayGain / volume normalization, metadata editing, manual lyrics editing & offset, MusicBrainz scrobbling, Discord RPC, AI lyrics transcription, detachable UI & widgets, listen together & radio mode, sleep mode, `mousiki-sdk` / `mousiki-ndk` plugin API, profile / friends list / plugin store, config export / import, and memory usage screen).
- **Planned integration not present in this tree:** `submodules/lyrics_pot/` is referenced in roadmap/policy docs for future integration, but is not included in this checkout or linked from `CMakeLists.txt`.

See [KNOWN-ISSUES.md](KNOWN-ISSUES.md) for the full list of current limitations and technical debt.

## Snapshot

| Property | Value |
| --- | --- |
| Version | `0.1.0` (`CMakeLists.txt`) |
| Standard | C++17 (plus C for vendored `kissfft`) |
| Audio Output | `miniaudio` (mono `f32`, OpenSL ES on Android, PulseAudio/ALSA → PipeWire on Linux, Core Audio on macOS) |
| Decoding | In-process `miniaudio` (`wav`, `mp3`, `flac`, `ogg`) with `ffmpeg` subprocess fallback (`opus`, `aac`, `m4a`, `webm`, etc.) |
| Duration Probing | Native `pread()` header parser (MP3, FLAC, MP4/M4A/AAC, OGG/Opus) + background `ffprobe` sweep |
| UI & Visuals | Raw POSIX `termios` alt-screen TUI (`40..200` cols), rotating Braille disk art, 2048-pt `kiss_fftr` spectrum strip, Braille audio-reactive 3D sphere, dual-pass Braille waveform |
| Online Media | `yt-dlp` subprocess (`posix_spawnp`) for YouTube search, streaming download to cache, and playlist bulk-add |
| Lyrics Pipeline | Local sidecar `.lrc` → Better Lyrics (HTTPS, word-synced TTML) → KuGou (HTTP, KRC + `zlib`) → LRCLIB (HTTPS, line-synced) |
| Submodule Status | `submodules/lyrics_pot/` is planned and **not present or linked** in this checkout |
| Target OS Policy | POSIX-only (`CONTRIBUTING.md`: Linux, Android/Termux, macOS; OpenBSD untested) |

## Windows (unofficial)

This fork runs natively on Windows. See [windows/INSTALL.md](windows/INSTALL.md) for the easy installer and build steps.

---

## Quick Build

**Build deps:** `cmake >= 3.16`, C++17/C compiler (`clang`/`clang++` or `gcc`/`g++`), `Threads`, `libcurl` dev headers, `zlib` dev headers.  
**Runtime deps:** `ffmpeg` + `ffprobe`, `yt-dlp` (online search/stream/playlist).  
**Vendored in `third_party/`:** `miniaudio.h`, `kissfft/`.

```bash
# Configure and build (explicit Release enables -Oz/-flto=thin on Clang or -O3/-flto on GCC)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/mousiki
```

> On Termux/Android, omitting `-DCMAKE_BUILD_TYPE=Release` may default to `RelWithDebInfo` via the toolchain.  
> See [docs/INSTALLATION.md](docs/INSTALLATION.md) for per-distro packages, `setup.sh` caveats, and `MOUSIKI_YTDLP_PATH`.

## Core Controls (Browse Mode)

| Key | Action | Key | Action |
| --- | --- | --- | --- |
| `Up` / `Down` | Move cursor in focused panel | `Tab` | Switch focus: list ↔ queue |
| `Enter` | Play selected track | `p` | Play / pause |
| `n` / `b` | Next (queue first) / previous track | `Left` / `Right` | Seek ±5s (list focus) |
| `1` / `2` | Volume +5% / -5% | `x` | Mute / unmute (no pause) |
| `m` | Cycle mode (`list`/`loop`/`shuffle`/`stop`/`repeat queue`) | `a` / `d` | Add to queue (or Bulk Add in queue focus) / remove |
| `u` / `Left`(`D`) | Reorder queue item up / down (queue focus) | `/` | Live fuzzy local search; `/s:<q>` YouTube search |
| `f` / `c` | Filter by folder / clear filter | `T` | Cycle sort (folder / title A–Z / artist A–Z) |
| `w` | Toggle waveform style (`raw` / `smooth`) | `y` | Move cached stream to 1st `LocalMusicPath` |
| `l` | Open Retry Lyrics override modal | `s` | Settings overlay (`s` saves & exits; `Esc`/`q` cancels) |
| `t` / `?` | Console log overlay / cheatsheet | `k` / `Esc` / `q` | Force redraw / reset view / quit |

Browse-mode keys are currently hardcoded in `src/app.cpp`; see [docs/KEYBINDINGS.md](docs/KEYBINDINGS.md).

## Runtime Paths (Current Implementation)

| Purpose | Path | Lifecycle |
| --- | --- | --- |
| Configuration | `$HOME/.config/mousiki/config.toml` | Canonical TOML rewritten atomically on exit (`settings.cpp`) |
| Legacy config fallback | `$HOME/.config/mousiki/config.txt`, `settings.txt` | Read only if `config.toml` is absent |
| Audio cache | `$HOME/.cache/mousiki/` | Disposable; auto-appended to scan paths |
| Session snapshot | `$HOME/.cache/mousiki/snapshot/snapshot.json` | Atomic `.tmp` + rename; consumed once on launch |
| Quickstart track cache | `$HOME/.cache/mousiki/quickstart/data.cache` | Instant frame-1 track/duration cache (`MSK-QS-1`); verified on startup |
| Quickstart resume clip | `$HOME/.cache/mousiki/quickstart/resume_clip.bin` | Up to 7 s mono `f32` PCM (`MSKQSPC1`) saved on exit; consumed once on launch |
| Session log | `$HOME/.cache/mousiki/logs/console.log` | Truncated on every launch (800-line in-memory cap) |
| Sidecar lyrics | `<track_dir>/<track_stem>.lrc` | Cached next to local or cached audio file |
| Managed `yt-dlp` | `$HOME/.local/share/mousiki/bin/yt-dlp` | Non-Termux standalone binary installed by `setup.sh` |

> The extended XDG layout in [docs/FILESYSTEM.md](docs/FILESYSTEM.md) describes the planned target layout (only `config.toml` is active in code so far).

## Repository Layout

| Path | Responsibility |
| --- | --- |
| `src/main.cpp`, `src/app.{h,cpp}` | Entry point (`setlocale`, `curl_global_init`), `App` event loop, rendering, overlays, async coordination |
| `src/backend/audio_pipeline/` | `audio_backend`, `miniaudio_impl`, `player`, `streaming_pcm`, `native_duration` |
| `src/backend/online_music/` | `local_source`, `online_source`, `youtube_source` |
| `src/backend/lyrics/` | Native `lyrics_fetcher` (Better Lyrics, KuGou, LRCLIB, sidecar `.lrc`) |
| `src/backend/networking/` | `libcurl` HTTP client (`http_client`) |
| `src/backend/metadata_probe/` | `ffprobe` track/row metadata extraction |
| `src/backend/cache_management/` | Filename sanitization, cache lookup (`cache_manager`), quickstart track/duration cache (`quickstart_cache`) |
| `src/backend/snapshot/` | JSON session persistence (`snapshot`) |
| `src/common/` | `settings`, `process_util`, `tiny_json`, `tiny_toml`, `logging/`, `ligature_handling/`, `text_sanitizer/` |
| `src/frontend/` | `terminal_ui/`, `artworks/`, `progress_bar/`, `visualizer/` |
| `third_party/` | Vendored `miniaudio.h` (Unlicense/MIT-0) and `kissfft/` (BSD-3-Clause) |
| `submodules/lyrics_pot/` | Planned C++20 `lyrics-plus` integration (not present in this checkout or linked) |
| `docs/` | Technical documentation |

## Documentation Index

- [ARCHITECTURE.md](docs/ARCHITECTURE.md) — Threading, pipelines, module map, platform backends
- [INSTALLATION.md](docs/INSTALLATION.md) — Dependencies, platform setup, build flags, `setup.sh`
- [USAGE.md](docs/USAGE.md) — Workflows, search, queue, Bulk Add, lyrics retry, overlays
- [KEYBINDINGS.md](docs/KEYBINDINGS.md) — Active bindings per mode and `HKey*` config keys
- [CONFIGURATION.md](docs/CONFIGURATION.md) — `config.toml` schema, full key reference, legacy migration, env vars
- [THEMING.md](docs/THEMING.md) — ANSI 256 color model, gradients, built-in presets, `font_en`
- [FILESYSTEM.md](docs/FILESYSTEM.md) — Current runtime paths vs target POSIX layout spec
- [FEATURES.md](docs/FEATURES.md) — Implemented, in-progress, planned, and excluded features
- [TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) — Build, audio, `yt-dlp`, lyrics, and terminal fixes
- [FAQ.md](docs/FAQ.md) — Design rationale and common questions

## Project Policies & Attribution

- [SUPPORT.md](SUPPORT.md) — `MSK-*` error-code registry, CLI exit codes, UI box specs, contacts
- [CONTRIBUTING.md](CONTRIBUTING.md) — POSIX-only policy, formatting, submodule and PR rules
- [SECURITY.md](SECURITY.md) — Vulnerability disclosure, scope, current attack surfaces
- [KNOWN-ISSUES.md](KNOWN-ISSUES.md) — Verified limitations and active technical debt
- [CHANGELOG.md](CHANGELOG.md) — Unreleased migration notes
- [NOTICE](NOTICE) & [LICENSE](LICENSE) — Apache 2.0 and third-party notices

### Key Dependencies

- **[miniaudio](https://github.com/mackron/miniaudio)** — single-header audio I/O & decoding (Public Domain / MIT-0)
- **[kissfft](https://github.com/mborgerding/kissfft)** — real-input FFT for spectrum analysis (BSD-3-Clause)
- **[libcurl](https://curl.se/libcurl/)** & **[zlib](https://zlib.net/)** — native HTTPS/HTTP lyrics fetching & KuGou KRC inflation
- **[FFmpeg](https://ffmpeg.org/)** (`ffmpeg`/`ffprobe`) — fallback decoding and metadata probing
- **[yt-dlp](https://github.com/yt-dlp/yt-dlp)** — YouTube search, playlist enumeration, and audio retrieval

## Star History

[![Star History Chart](https://app.repohistory.com/api/svg?repo=Itzender5820/mousiki&type=Timeline&background=0D1117&color=62C3F8)](https://app.repohistory.com/star-history)
