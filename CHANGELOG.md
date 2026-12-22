# Changelog

All notable changes to Mousiki are recorded here. Entries strictly reflect implemented repository state.

## [Unreleased] — `0.1.0`

### Architecture & Migration
- Migrated flat source tree from `~/downloads/mousiki/` into domain-structured directories under `src/backend/`, `src/common/`, and `src/frontend/` (49 files migrated; `TextSanitizer.{h,cpp}` renamed to `text_sanitizer.{h,cpp}`).
- Rewrote 36 `#include` directives to explicit `src/`-relative paths (`backend/...`, `common/...`, `frontend/...`).
- Moved `miniaudio_impl.cpp` into `src/backend/audio_pipeline/` and vendored `miniaudio.h` alongside `kissfft/` in `third_party/`.
- Staged `submodules/lyrics_pot/` in-tree (not yet compiled or linked from `CMakeLists.txt`).
- Left unimplemented module skeletons empty (`ttml_sync`, `source.h`, `tty_control`, `math_util.h`, `settings_overlay`, `lyrics_renderer`, `oscilloscope_visualizer`, `visualizer.h`, `tests/`).

### Build & Tooling
- Configured `CMakeLists.txt` (C++17, C for `kissfft`, recursive `src/*.cpp` glob, `Threads`, `CURL`, `ZLIB`, per-platform `miniaudio` backend defines, Clang `-Oz`/`-flto=thin` and GCC `-O3`/`-flto` Release flags).
- Added `.clang-format` (LLVM base, 4-space indent, 100-col limit, `SortIncludes: Never`, `SeparateDefinitionBlocks: Always`).
- Populated `setup.sh` (platform check, dependency verification, standalone `yt-dlp` download outside Termux, CMake build, optional install) and `.gitignore`.
- Verified compilation on Android/Termux ARM64 (`Clang 21.1.8`, `libcurl 8.23.0`, `zlib 1.3.2`) and PTY startup/shutdown smoke test (exit `0`).

### Current Core Implementation (Migrated)
- Native `miniaudio` playback (`StreamingPcm` lock-free SPSC ring) replacing `ffplay`/SDL; `ffmpeg` remains fallback decoder for Opus and other unsupported formats.
- Native C++ lyrics fetcher (`libcurl` + `zlib`) replacing Python/`syncedlyrics`: sidecar `.lrc` → Better Lyrics (TTML) → KuGou (KRC) → LRCLIB.
- `posix_spawnp` subprocess wrapper (`sh -c`, stdin redirected to `/dev/null`) with session log capture to `$HOME/.cache/mousiki/logs/console.log`.
- Native `pread()` duration parsing for MP3, FLAC, MP4/M4A/AAC, and OGG/Opus with detached `ffprobe` background sweep.
- Atomic session snapshot save/restore (`$HOME/.cache/mousiki/snapshot/snapshot.json`).
- TUI features: live fuzzy/Levenshtein local search, YouTube search (`/s:`), queue management + reordering + playlist Bulk Add, Retry Lyrics override form, 5-tab Settings overlay, Console log overlay, Cheatsheet, rotating Braille disk art, `kiss_fftr` visualizer strip, Braille reactive 3D sphere, dual-pass Braille waveform, Indic width handling, and `font_en` glyph mapping.

### Documentation
- Updated Section 2 of `docs/FILESYSTEM.md` with the final planned XDG directory layout (`.cache/mousiki/{lrc,music}`, `.config/mousiki/config.toml`, `.local/lib/mousiki/`, `.local/share/mousiki/{playlist,profile,usr}`, `.local/state/mousiki/{last_session.toml,logs,user_history.toml}`) standardized on `.toml` for structured on-disk files.
- Fixed disk-rotation holes ("spores") in `src/frontend/artworks/disk_art.{h,cpp}` by replacing forward dot rotation with inverse (backward) rotation + bilinear sampling, and fixed the 5 non-Braille `⛛` (`U+26DB`) glyphs on the bottom row to `⠛` (`U+281B`).
- Isolated navigation/special keys from ASCII letters via `KeyCode` (`>= 1000`) and full CSI/SS3 escape-sequence parsing with `poll()` timeout in `src/frontend/terminal_ui/terminal_ui.{h,cpp}` (resolving `KI-06`): `Up`/`Down`/`Right`/`Left` no longer collide with `'A'`..`'D'`, unknown/modified escape sequences are consumed cleanly, `Shift+D` moves queue items down in queue focus while `Left` always seeks backward, and typing `'A'`/`'B'` or pressing arrows inside text inputs no longer interferes.
- Replaced the fixed 700ms post-decode horizontal waveform reveal with streaming incremental updates (`StreamingWaveformBuilder`) fed during decode and a staggered left-to-right progressive column ramp (`WaveformQuantizer::step_progressive_levels()`), advancing each unlocked column by at most ±1 braille level per frame.
- Switched `YoutubeSource` audio download commands (`resolve()` and `resolve_by_id()`) to `yt-dlp --ignore-config -f ba -o <stem>.%(ext)s <URL>` (dropping `-4`, `--no-warnings`, `-x`, `--audio-format opus`, and `--audio-quality 0`) and broadened cache detection to `.opus`, `.webm`, `.m4a`, `.ogg`, `.mp3`, `.aac`, `.flac`, `.wav`, and `.mp4`.
- Added native TTML parsing, multi-agent layout, and overlapping multi-progression playback in `src/backend/lyrics/ttml_sync.{h,cpp}` and `src/frontend/terminal_ui/lyrics_renderer.{h,cpp}`: preserves raw `.ttml` sidecars (checked before `.lrc`) and Better Lyrics TTML responses, parses `<ttm:agent>`, `begin`/`end`/`dur`, `div`-inherited agents, `x-bg` vocals, syllable-joined spans, and line-synced `<p>` (skipping `x-translation`/`x-roman`). In multi-agent tracks, agent 1 aligns left, agent 2 aligns right, agent 3+/untagged aligns center, and simultaneously active lines progress independently across all animation modes (with top-pinning when overlapping lines exceed panel height).
- Wired `App::resolve_hotkey_action()` into `App::handle_key()` for Browse mode and Console/Cheatsheet close keys (resolving `KI-01`), so custom `HKey*` bindings such as `HKeyIncreaseVolume="+"` and `HKeyDecreaseVolume="-"` take effect immediately while ignoring legacy/unused `HKey*` collisions and keeping `T` (`SortAs`) distinct from `t` (Console).
- Added `ListingStyle` (`1`=legacy/`dir v1`, `2`=new/`dir v2`) and `SortAs` (`az`, `za`, `abc`/discovery) to `Settings`, `config.txt`, and Settings → `ANIMATION` tab; `T` now cycles `SortAs` across both listing styles.
- Ported Climusic's spectrum visualizer math into `src/frontend/visualizer/fft_visualizer.{h,cpp}`: pre-computed Hann window and pre-allocated `kiss_fftr` buffers, `dt`-normalized asymmetric exponential smoothing (`attack` `0.55 → 0.08`, `release` `0.03 → 0.30` calibrated at `2048/44100 s`), cosine interpolation across mirrored 32 bands, linear `[-70, 0] dB` scaling (removed spring overshoot, `pow(0.35)` compression, and edge clamping), and pre-gain PCM tap in `Player::data_callback()`.
- Added `src/backend/cache_management/quickstart_cache.{h,cpp}` storing track index, cached durations, file size, and mtime at `$HOME/.cache/mousiki/quickstart/data.cache`, plus up to 7 s of upcoming mono `f32` PCM at `$HOME/.cache/mousiki/quickstart/resume_clip.bin` (both written atomically via `.tmp` + `rename`).
- Replaced the startup flicker animation with instant cached-clip playback on launch while the full track and library scan run in the background, handing off seamlessly once decoded (preserving pause/mute state). When the backing track is missing, emits `MSK-PLY005` (added to `SUPPORT.md`) and switches to the next track.
- Moved local directory scanning off the startup critical path using cancellable `LocalSource::scan_incremental()` (extension check before `stat()`), dynamically removing deleted entries and skipping `ffprobe` for tracks with valid cached durations.
- Reused `format=duration` returned by `probe_metadata()` in `App::launch_load_async()` (with `probe_duration_native()` fallback) to eliminate the redundant second `ffprobe` spawn on track load.
- Updated documentation across `docs/` (`ARCHITECTURE`, `INSTALLATION`, `USAGE`, `KEYBINDINGS`, `CONFIGURATION`, `THEMING`, `FILESYSTEM`, `FEATURES`, `TROUBLESHOOTING`, `FAQ`) aligned with actual source behavior.
- Consolidated root Markdown files (`README.md`, `KNOWN-ISSUES.md`, `SECURITY.md`, `SUPPORT.md`, `CONTRIBUTING.md`, `CHANGELOG.md`) to remove stale references and reflect current caveats.
