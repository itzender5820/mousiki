# Changelog

All notable changes in Mousiki compared to the previous GitHub release (`9a2b5b9` in `itzender5820/mousiki`). Entries strictly reflect the implemented state of this checkout.

## [0.1.0-beta] — Unreleased

This beta release reorganizes the repository into a modular directory structure and ships a batch of playback, lyrics, UI, input, and performance upgrades.

### Added
- **Two library listing styles & sorting (`ListingStyle`, `SortAs`):**
  - `ListingStyle=1` (`legacy` / `dir v1`, default): refined flat track list with dashed rules and `..` truncation.
  - `ListingStyle=2` (`new` / `dir v2`): directory tree explorer starting at `root/` with `├──`/`└──` connectors, recursive song counts and total minutes, `Enter` to open folders/play, `r` to return with cursor restore, and `a` to queue a song or folder.
  - `SortAs` supports `az` (`a-z`), `za` (`z-a`), and `abc` (`discovery`, default); configurable in Settings → `ANIMATION` and `config.txt`, and cycled via `T` in both styles.
- **Native TTML lyrics, multi-agent layout, and overlapping multi-progression (`src/backend/lyrics/ttml_sync.{h,cpp}`, `src/frontend/terminal_ui/lyrics_renderer.{h,cpp}`):**
  - Loads and caches raw `.ttml` sidecars (checked before `.lrc`) and preserves raw TTML responses from Better Lyrics.
  - Parses `<ttm:agent>` IDs/names, `begin`/`end`/`dur` (clock and `ms`/`s`/`m`/`h` offsets), `div`-inherited agents, `x-bg` background vocals, syllable-joined spans, and line-synced `<p>` elements (skips `x-translation` and `x-roman` spans).
  - In multi-agent tracks, aligns agent 1 left, agent 2 right, and agent 3+/untagged center (wrap width capped to ~75% on wider panels), and progresses all simultaneously active lines independently across every animation mode with top-pinning when overlapping lines exceed panel height.
- **Instant startup quickstart cache & 7-second resume clip (`src/backend/cache_management/quickstart_cache.{h,cpp}`):**
  - Caches track paths, durations, file size, and mtime in `$HOME/.cache/mousiki/quickstart/data.cache` (`MSK-QS-1` TSV) and saves up to 7 s of upcoming mono `f32` PCM on exit to `resume_clip.bin` (`MSKQSPC1`).
  - Plays immediately from the cached clip on next launch while scanning the library incrementally in the background (`LocalSource::scan_incremental()`, extension check before `stat()`) and handing off seamlessly once decoded. Emits `MSK-PLY005` and switches to the next track when the backing file is missing.
- **Streaming progressive waveform expansion (`src/frontend/progress_bar/waveform.{h,cpp}`):**
  - `StreamingWaveformBuilder` publishes partial RMS envelopes while audio is still decoding instead of waiting for full decode completion.
  - `WaveformQuantizer::step_progressive_levels()` replaces the fixed 700 ms horizontal cutoff with a staggered left-to-right column ramp advancing each unlocked column by at most `±1` braille level per frame.
- **Upgraded 3-layer spectrum visualizer (`src/frontend/visualizer/fft_visualizer.{h,cpp}`):**
  - Ported Climusic's FFT smoothing math (`dt`-normalized asymmetric exponential smoothing, cosine interpolation across 32 mirrored bands, linear `[-68, -18] dB` window, pre-gain PCM tap in `Player::data_callback()`).
  - Expanded bar height to 3 Braille layers (`0..12` levels).
- **Project structure, tooling & docs:**
  - Reorganized flat `src/` (49 files) into `src/backend/`, `src/common/`, and `src/frontend/` (`TextSanitizer.{h,cpp}` → `text_sanitizer.{h,cpp}`), rewrote `#include` paths, moved `miniaudio_impl.cpp` into `src/backend/audio_pipeline/`, and vendored `miniaudio.h` alongside `kissfft/` in `third_party/`.
  - Replaced root `config.txt` and `preview.gif` with `config.example.toml` (planned schema) and `images/`.
  - Added `.clang-format`, `AGENTS.md`, `CONTRIBUTING.md`, `KNOWN-ISSUES.md`, `NOTICE`, `SECURITY.md`, `SUPPORT.md`, `CHANGELOG.md`, 10 guides under `docs/` (including the final planned XDG directory layout in `docs/FILESYSTEM.md`), and empty scaffold placeholders under `src/` and `tests/`.

### Fixed
- **Custom hotkey dispatch (`KI-01`):** Wired `App::resolve_hotkey_action()` into `App::handle_key()` for Browse mode and Console/Cheatsheet close keys so custom `HKey*` bindings (such as `HKeyIncreaseVolume="+"` and `HKeyDecreaseVolume="-"`) take effect immediately, legacy/unused `HKey*` entries cannot shadow active bindings, and `T` (`SortAs`) remains distinct from `t` (Console).
- **Isolated arrow & special keys (`KI-06`):** Added `KeyCode` (`>= 1000`) and a `poll()`-timed (`15 ms`) CSI/SS3 escape parser in `src/frontend/terminal_ui/terminal_ui.{h,cpp}`. Navigation keys no longer collide with `'A'`–`'D'`, modified/unknown/`Alt+<key>` escape sequences are consumed cleanly without leaking bytes into text inputs, typing `'A'`/`'B'` inside forms works properly, and `Left` arrow always seeks `-5s` while `Shift+D` reorders the queue down in queue focus.
- **Disk rotation holes ("spores"):** Replaced forward dot rotation in `src/frontend/artworks/disk_art.{h,cpp}` with inverse (backward) rotation and bilinear sampling, and fixed the 5 non-Braille `⛛` (`U+26DB`) bottom-row glyphs to `⠛` (`U+281B`).
- **Sampling rate formatting:** Fixed `src/backend/metadata_probe/metadata_probe.cpp` to convert Hz to kHz properly (`48 kHz`, `44.1 kHz`) instead of appending `"KHz"` to raw Hz (`"48000KHz"`).
- **`yt-dlp` command handling:** Added `--ignore-config` and removed hardcoded `player_client=android;player_skip=webpage,configs,js` extractor args; switched downloads in `src/backend/online_music/youtube_source.cpp` to `yt-dlp --ignore-config -f ba -o <stem>.%(ext)s <URL>` and broadened cache lookup to `.opus`, `.webm`, `.m4a`, `.ogg`, `.mp3`, `.aac`, `.flac`, `.wav`, and `.mp4`.
- **Duplicate `ffprobe` on track load:** Reused `format=duration` from `probe_metadata()` with `probe_duration_native()` fallback.

### Changed
- **Build & installer:** `setup.sh` now passes `-DCMAKE_BUILD_TYPE=Release` explicitly and updates dependency comment paths to the new `src/backend/` layout. `CMakeLists.txt` adds a commented-out Clang/GCC Release optimization block (not yet enabled) and updates include/comment paths.

### Known Beta / Not Yet Active
- `config.example.toml` and Section 2 of `docs/FILESYSTEM.md` describe the planned TOML/XDG layout; runtime still uses `$HOME/.config/mousiki/config.txt` and `$HOME/.cache/mousiki/` (`KI-02`, `KI-19`).
- `submodules/lyrics_pot/` is not included or linked in this checkout.
- 11 scaffold files remain empty (0-byte placeholders, including `tests/broken_audio.cpp` and `tests/stub_pcm.cpp` — see `README.md` and `KNOWN-ISSUES.md` `KI-20`/`KI-21`).
- Custom Clang/GCC Release optimization flags in `CMakeLists.txt` are currently commented out; pass `-DCMAKE_BUILD_TYPE=Release` explicitly on Termux/Android (`KI-18`).
- Full list of limitations and planned items: see [KNOWN-ISSUES.md](KNOWN-ISSUES.md) and [docs/FEATURES.md](docs/FEATURES.md).
