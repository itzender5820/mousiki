# Architecture

Mousiki is a single-binary, POSIX-native C++17 terminal music player. It avoids GUI toolkits, Python runtimes, and heavy JSON/audio frameworks, relying instead on `miniaudio`, `kissfft`, `libcurl`, `zlib`, `ffmpeg`/`ffprobe`, and `yt-dlp`.

---

## 1. High-Level Data Flow

```mermaid
flowchart LR
    UI["App Event Loop & TUI (src/app.cpp)"]
    Term["TerminalIO (termios / ioctl)"]
    Local["LocalSource (std::filesystem)"]
    YT["OnlineSource / YoutubeSource (yt-dlp)"]
    Cache["CacheManager (~/.cache/mousiki)"]
    Meta["native_duration (pread) + metadata_probe (ffprobe)"]
    Dec["stream_decode_ffmpeg (miniaudio -> ffmpeg)"]
    PCM["StreamingPcm (SPSC lock-free buffer)"]
    Play["Player (miniaudio f32 mono)"]
    FFT["FftVisualizer (2048-pt kiss_fftr)"]
    Sphere["SphereVisualizer (Braille 3D)"]
    Wave["WaveformQuantizer (4096-bin envelope)"]
    Lyr["lyrics_fetcher (sidecar -> HTTP/HTTPS)"]
    Snap["snapshot.json & console.log"]

    Term <--> UI
    Local --> UI
    YT --> Cache --> Dec
    Local --> Meta
    Cache --> Meta
    Local --> Dec
    Dec --> PCM
    PCM --> Play
    Play --> FFT
    FFT --> Sphere
    FFT --> UI
    Sphere --> UI
    PCM --> Wave --> UI
    UI --> Lyr --> UI
    UI <--> Snap
```

---

## 2. Module Map

| Path | Files | Status | Responsibility |
| --- | --- | --- | --- |
| `src/` | `main.cpp`, `app.{h,cpp}` | Active | Locale setup (`C.UTF-8` fallback), `curl_global_init`/`cleanup`, `App` state machine (`Browse`, `Search`, `Settings`, `ColorEdit`, `Console`, `Cheatsheet`, `BulkAdd`, `RetryLyrics`), frame builder, input handler, async orchestration. |
| `src/backend/audio_pipeline/` | `audio_backend.{h,cpp}`, `miniaudio_impl.cpp`, `player.{h,cpp}`, `streaming_pcm.h`, `native_duration.{h,cpp}` | Active | Compile-time backend selection, single TU `MINIAUDIO_IMPLEMENTATION`, real-time mono `f32` audio callback, lock-free `StreamingPcm` buffer, zero-subprocess header duration parser. |
| `src/backend/cache_management/` | `cache_manager.{h,cpp}`, `quickstart_cache.{h,cpp}` | Active | Manages `$HOME/.cache/mousiki/` (sanitized filenames, UTF-8-safe `kMaxLen = 200`), `quickstart/data.cache` (`MSK-QS-1` TSV index with `size`/`mtime` signatures), and `quickstart/resume_clip.bin` (`MSKQSPC1`, up to 7 s mono `f32` PCM for instant launch playback). |
| `src/backend/lyrics/` | `lyrics_fetcher.{h,cpp}` | Active | Priority chain: sidecar `.lrc` → Better Lyrics (TTML) → KuGou (KRC + `zlib`) → LRCLIB. |
| `src/backend/lyrics/` | `ttml_sync.{h,cpp}` | Placeholder | Empty scaffold (not yet implemented). |
| `src/backend/metadata_probe/` | `metadata_probe.{h,cpp}` | Active | `ffprobe` wrappers for full track metadata and fallback row duration/artist extraction. |
| `src/backend/networking/` | `http_client.{h,cpp}` | Active | `libcurl` HTTP/HTTPS GET client (`CURLOPT_NOSIGNAL=1`, `CURLOPT_FOLLOWLOCATION=1`, 10s connect timeout, automatic compression decoding). |
| `src/backend/online_music/` | `local_source.{h,cpp}`, `online_source.{h,cpp}`, `youtube_source.{h,cpp}` | Active | Recursive local scan with symlink canonical deduplication; `yt-dlp` flat-playlist search, playlist listing, and Opus cache resolution. |
| `src/backend/online_music/` | `source.h` | Placeholder | Empty scaffold (common source interface not yet extracted). |
| `src/backend/snapshot/` | `snapshot.{h,cpp}` | Active | Atomic save/load/delete of `snapshot.json` via `tiny_json.h` (`.tmp` + `fs::rename`). |
| `src/common/` | `settings.{h,cpp}`, `process_util.{h,cpp}`, `tiny_json.h` | Active | Config I/O (`config.txt` + legacy `settings.txt`), ANSI 256/gradient helpers, 5 themes, `posix_spawnp` capture wrapper, `yt-dlp` locator, minimal JSON AST/codec. |
| `src/common/console/` | `tty_control.{h,cpp}` | Placeholder | Empty scaffold. |
| `src/common/core_maths/` | `math_util.h` | Placeholder | Empty scaffold. |
| `src/common/ligature_handling/` | `indic_handler.{h,cpp}` | Active | Indic script codepoint width calculations used by `terminal_ui.cpp`. |
| `src/common/logging/` | `console_log.{h,cpp}` | Active | Thread-safe singleton backing Console overlay (`kMaxLines = 800`) and `$HOME/.cache/mousiki/logs/console.log`. |
| `src/common/text_sanitizer/` | `text_sanitizer.{h,cpp}`, `utf8_util.h` | Active | UTF-8 decoding helpers and lyric character filtering (strips `U+3164` Hangul Filler). |
| `src/frontend/artworks/` | `disk_art.{h,cpp}` | Active | Pre-decodes Braille disk dot cloud once and rotates per frame at `angle_`. |
| `src/frontend/progress_bar/` | `waveform.{h,cpp}` | Active | Dual-path streaming decoder (`miniaudio` → `ffmpeg` fallback) and two-pass Braille waveform quantizer. |
| `src/frontend/settings_ui/` | `settings_overlay.{h,cpp}` | Placeholder | Empty scaffold (Settings UI currently lives in `src/app.cpp`). |
| `src/frontend/terminal_ui/` | `terminal_ui.{h,cpp}` | Active | Raw non-canonical `termios` input, escape-sequence collapsing, `TIOCGWINSZ` size polling, UTF-8/Indic display-width padding and truncation. |
| `src/frontend/terminal_ui/` | `lyrics_renderer.{h,cpp}` | Placeholder | Empty scaffold (lyrics rendering currently lives in `src/app.cpp`). |
| `src/frontend/visualizer/` | `fft_visualizer.{h,cpp}`, `sphere_visualizer.{h,cpp}` | Active | 2048-point `kiss_fftr` live spectrum analyzer (pre-gain PCM, `dt`-normalized asymmetric exponential smoothing, cosine interpolation); Braille 3D sphere reusing FFT bar levels. |
| `src/frontend/visualizer/` | `oscilloscope_visualizer.{h,cpp}`, `visualizer.h` | Placeholder | Empty scaffolds. |
| `third_party/` | `miniaudio.h`, `kissfft/*` | Vendored | Single-header audio library and real-input FFT sources. |
| `submodules/lyrics_pot/` | Standalone C++20 project | Staged | Not added to `CMakeLists.txt` or linked into `mousiki`. |

### Include Path Convention

- Cross-directory includes use paths relative to `src/` (e.g., `#include "backend/audio_pipeline/player.h"`, `#include "common/logging/console_log.h"`).
- Same-directory includes use bare filenames (e.g., `#include "player.h"`).
- `third_party/` headers (`miniaudio.h`, `kiss_fftr.h`) resolve via `target_include_directories`.

---

## 3. Audio & Decoding Pipeline

### Lock-Free `StreamingPcm`
`StreamingPcm` (`src/backend/audio_pipeline/streaming_pcm.h`) is a single-producer, single-consumer float buffer shared between the decode thread and the audio callback:
- Upfront reservation: `max(1.0, duration_sec) * sample_rate * 1.25` frames (floored at 5 seconds).
- `append()` never reallocates; excess frames are silently clamped and flagged via `capacity_exceeded` so readers never encounter invalidated pointers.
- Decode thread writes samples and publishes `available` with `std::memory_order_release`; `Player::data_callback()` loads `available` with `std::memory_order_acquire`.

### Dual-Path Decoder
`stream_decode_ffmpeg()` (`src/frontend/progress_bar/waveform.cpp`) tries two paths in order:
1. **`miniaudio` built-in decoder (in-process):** Handles WAV, MP3, FLAC, and OGG with zero subprocess overhead.
2. **`ffmpeg` subprocess fallback:** Used for formats `miniaudio` does not decode natively (notably Opus from `yt-dlp`). Runs:
   `ffmpeg -nostdin -v error -i <quoted_path> -f f32le -ac 1 -ar 44100 -`

### Playback & Platform Backends
`Player` opens a single mono `ma_format_f32` playback device. `data_callback()` multiplies frames by `gain_`, emits silence past `available` while decode catches up, feeds played samples directly into `FftVisualizer::push_samples()`, and raises `finished_` only after `decode_done` is true and the playback cursor passes `available`.

| Platform Macro | `miniaudio` Backend(s) | Notes |
| --- | --- | --- |
| `MUISC_PLATFORM_ANDROID` | `ma_backend_opensl` | Avoids SDL/Activity requirements on Termux CLI. |
| `MUISC_PLATFORM_LINUX` | `ma_backend_pulseaudio`, `ma_backend_alsa` | PipeWire intercepts via `pipewire-pulse` / `pipewire-alsa`. |
| `MUISC_PLATFORM_MACOS` | `ma_backend_coreaudio` | Links CoreAudio, AudioToolbox, CoreFoundation, AudioUnit. |
| `MUISC_PLATFORM_WINDOWS` | `ma_backend_wasapi` | CMake branch exists; repository policy (`CONTRIBUTING.md`) is POSIX-only. |

> **Note:** `audio_backend.h` contains a stale comment mentioning `ffplay`/`SDL`; actual output runs exclusively through `miniaudio` in `player.cpp`.

---

## 4. Visualization & Rendering Architecture

- **Frame bounds:** `App::render_frame()` reads live terminal dimensions via `ioctl(TIOCGWINSZ)`. Width clamps to `40..200` columns; list height dynamically clamps to `0..8` rows based on `term_rows_`, backed by `clamp_output_rows()` so frames never scroll-duplicate on short terminals.
- **Overlays:** `Settings`, `Console`, and `Cheatsheet` replace the full view sized to `player_view_height()`. `BulkAdd` and `RetryLyrics` render as fixed-dimension floating panels (62 cols wide) stamped with `\x1b[{row};{col}H` over the live Browse view.
- **Dual-pass waveform:** `WaveformQuantizer::generate_high_res_envelope()` computes a 4096-bin RMS envelope (optional center-weighted smoothing) once per track or style toggle. `resample_for_ui()` peak-decimates and quantizes to Braille levels `0..5` for the current width.
- **FFT spectrum:** `FftVisualizer` maintains a 2048-sample pre-gain mono ring buffer protected by `mtx_`, computes 16 log-spaced half-bands mirrored to 32 via pre-allocated `kiss_fftr` + cached Hann window, applies Climusic-matched `dt`-normalized asymmetric exponential smoothing (`attack` `0.55 → 0.08`, `release` `0.03 → 0.30`, calibrated to `2048 / 44100 s`), maps linear `[-68, -18] dB` across 3 rows (`0..12` sub-cells) via cosine interpolation, and supports optional positional neighbor blending (`viscosity_`). No spring overshoot, `pow()` compression, or edge clamping.
- **3D Sphere:** `SphereVisualizer` projects and Braille-rasterizes an audio-reactive rotating sphere using the exact bar levels already produced by `FftVisualizer`—no duplicate FFT pipeline.
- **Disk Art:** `DiskArt` decodes artwork dots once at startup and rotates around center each frame at `kAngularVelocity * disk_rotation_speed`.

---

## 5. Subprocess & Concurrency Model

All external commands (`yt-dlp`, `ffprobe`, `ffmpeg`) execute through `run_capture()` (`src/common/process_util.cpp`):
- Uses `posix_spawnp("sh", ...)` instead of `popen()`/`fork()` to avoid multithreaded libc lock deadlocks and avoid assuming `/bin/sh` exists (important on Termux).
- Redirects child `STDIN_FILENO` to `/dev/null` so interactive programs like `ffmpeg` cannot alter the parent terminal's `termios` state.
- Captures stdout (optionally merged with stderr) and records command, raw output, and exit code into `ConsoleLog`.

### Threading & Synchronization

| Thread | Purpose | Synchronization |
| --- | --- | --- |
| Main thread | Input polling, frame render, clip-to-track handoff polling, snapshot timer, `native_duration` (`pread`) | Consumes ready flags from worker threads |
| Clip handoff | Verifies backing track, probes metadata, spawns full decode (emits `MSK-PLY005` + skips on missing track) | `handoff_mutex_`, `handoff_gen_`, `handoff_load_ready_`, `handoff_missing_ready_` |
| Startup scan | Verify cached entries (`stat()`), stream-scan roots (`scan_incremental()`), save `data.cache` | `startup_mutex_`, `startup_stop_`, `startup_scan_done_` |
| Audio callback | `Player::data_callback()` | Acquire-load `StreamingPcm::available`, atomics (`cursor_frames_`, `gain_`, `paused_`, `finished_`), `FftVisualizer::mtx_` |
| Track load | Resolve local/YouTube track, `ffprobe` metadata, spawn decode | `load_mutex_`, `load_ready_`, `load_in_progress_` |
| Device init | `Player::play()` (off main thread to prevent stall) | `device_mutex_`, `device_gen_` generation counter |
| Decode worker | `stream_decode_ffmpeg()` appends PCM | SPSC release-store on `StreamingPcm::available` |
| Waveform pass | Recomputes 4096-bin envelope | `waveform_mutex_`, `waveform_pending_ready_`, `waveform_epoch_` |
| Lyrics fetch | Sidecar check + HTTP/HTTPS provider chain | `lyrics_mutex_`, `lyrics_ready_`, `lyrics_epoch_` |
| Online search / Bulk Add | `yt-dlp` flat-playlist JSON enumeration | `search_mutex_`/`search_ready_`, `bulk_add_mutex_`/`bulk_add_ready_` |
| Row meta sweep | One-time detached `ffprobe` fallback over tracks still missing cached duration | `row_meta_mutex_`, `row_meta_cache_` (capped at `4096`), `quickstart_dirty_` |

---

## 6. Lyrics Pipeline

`fetch_synced_lyrics()` (`src/backend/lyrics/lyrics_fetcher.cpp`) runs sequentially:
1. **Local sidecar `.lrc`:** Checked next to `track_path` (skipped when `force_network` is true).
2. **Better Lyrics:** `GET https://lyrics-api.boidu.dev/getLyrics` — word-synced TTML converted to enhanced LRC.
3. **KuGou:** `GET http://lyrics.kugou.com/search` + `/download` — KRC blob decrypted and inflated via `zlib`.
4. **LRCLIB:** `GET https://lrclib.net/api/get` — line-synced fallback.

Successful network results are sanitized (`text_sanitizer.cpp`) and persisted to `<track_dir>/<track_stem>.lrc` for offline reuse.
