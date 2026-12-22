# Known Issues & Technical Debt

Verified against the current codebase (`src/`, `CMakeLists.txt`, `setup.sh`). Items are categorized by impact.

## Functional & UX

| ID | Area | Issue | Source Reference |
| --- | --- | --- | --- |
| KI-02 | Config format | Runtime loads and saves `$HOME/.config/mousiki/config.txt` (`key=value` / `:` / `==`). `config.example.toml` is a planned TOML template and is not yet parsed. | `src/common/settings.cpp`, `config.example.toml` |
| KI-03 | Installer | `setup.sh` attempts `cp config.txt "$CONFIG_DIR/config.txt"` when no user config exists, but `config.txt` is not present in the repository root. | `setup.sh` |
| KI-04 | Library scan | `LocalSource::is_audio_file()` compares raw extension strings against lowercase literals only (`.MP3`, `.FLAC`, etc. are skipped). | `src/backend/online_music/local_source.cpp` |
| KI-07 | Config persistence | `App::run()` unconditionally calls `save_settings(settings_)` on exit, rewriting `config.txt` in canonical format and stripping custom comments or formatting. Exiting Settings with `Esc`/`q` also leaves in-memory edits active for the rest of the session and persists them on quit. | `src/app.cpp`, `src/common/settings.cpp` |
| KI-08 | Search / Settings | `HKey*` default values in `settings.cpp` diverge from `config.example.toml` (e.g., volume is `1`/`2` in code vs `+`/`-` in TOML example). | `src/common/settings.cpp`, `config.example.toml` |
| KI-09 | `lyrics_pot` | `submodules/lyrics_pot/` is staged in-tree but not added to `CMakeLists.txt` or called by `src/backend/lyrics/lyrics_fetcher.cpp`. | `CMakeLists.txt`, `submodules/lyrics_pot/` |

## Security & Robustness

| ID | Area | Issue | Source Reference |
| --- | --- | --- | --- |
| KI-10 | Shell quoting | `OnlineSource::search()` and `probe_title()` interpolate `query` inside double quotes passed to `sh -c` instead of calling `shell_quote()`, allowing shell metacharacters (e.g., `"`, `$`, `` ` ``) in search terms to be interpreted by `sh`. (`list_playlist()`, `resolve_by_id()`, `ffmpeg`, and `ffprobe` already use `shell_quote()`.) | `src/backend/online_music/online_source.cpp`, `src/backend/online_music/youtube_source.cpp` |
| KI-11 | Transport security | KuGou lyrics search and download requests use plaintext `http://lyrics.kugou.com/...` rather than HTTPS. Better Lyrics and LRCLIB use HTTPS. | `src/backend/lyrics/lyrics_fetcher.cpp` |
| KI-12 | Error reporting | `SUPPORT.md` defines `MSK-*` error codes; only `MSK-PLY005` is currently emitted in source, while other messages remain free-form strings. | `SUPPORT.md`, `src/app.cpp` |

## Audio, Memory & Threading

| ID | Area | Issue | Source Reference |
| --- | --- | --- | --- |
| KI-13 | PCM buffer | `StreamingPcm` pre-reserves `duration * sample_rate * 1.25` frames (minimum 5 s) and never reallocates to keep lock-free reads safe. Severely underestimated container durations silently clamp trailing audio (`capacity_exceeded`). | `src/backend/audio_pipeline/streaming_pcm.h` |
| KI-14 | Metadata cache | `row_meta_cache_` caps at `4096` entries; libraries exceeding 4,096 tracks fall back to repeated native header probes for uncached visible rows. | `src/app.cpp` |
| KI-15 | Detached threads | Background decode, row metadata sweep, and waveform recompute threads are detached; quitting mid-operation can briefly orphan an in-flight `ffmpeg` or `ffprobe` subprocess. | `src/app.cpp` |
| KI-16 | Stale comment | `audio_backend.h` header comment still states `ffplay/SDL` performs speaker output; `Player` actually outputs directly through `miniaudio`. | `src/backend/audio_pipeline/audio_backend.h` |
| KI-17 | Cache vs library | `App::App()` appends `$HOME/.cache/mousiki` to `settings_.local_music_paths`, so cached streams are persisted into `config.txt` and shown alongside local library tracks. | `src/app.cpp` |

## Build, Testing & Platform

| ID | Area | Issue | Source Reference |
| --- | --- | --- | --- |
| KI-18 | Build type | On Android/Termux, CMake's toolchain can default `CMAKE_BUILD_TYPE` to `RelWithDebInfo` before `CMakeLists.txt`'s fallback runs, producing an unstripped ~12 MB binary unless `-DCMAKE_BUILD_TYPE=Release` is passed explicitly. | `CMakeLists.txt` |
| KI-19 | Filesystem layout | Runtime uses `$HOME/.cache/mousiki/` for logs and snapshots and `$HOME/.config/mousiki/config.txt` instead of honoring `XDG_CONFIG_HOME` / `XDG_CACHE_HOME` or the target layout in `docs/FILESYSTEM.md`. | `src/common/settings.cpp`, `src/common/logging/console_log.cpp`, `src/backend/snapshot/snapshot.cpp` |
| KI-20 | Placeholders | Empty scaffold files remain in `src/` and `tests/`: `source.h`, `tty_control.{h,cpp}`, `math_util.h`, `settings_overlay.{h,cpp}`, `oscilloscope_visualizer.{h,cpp}`, `visualizer.h`, `tests/{broken_audio,stub_pcm}.cpp`. | `src/`, `tests/` |
| KI-21 | Tests | No automated unit/integration tests are wired into CMake yet (`tests/*.cpp` are empty). Only build and PTY startup/exit verification have been run. | `tests/`, `CMakeLists.txt` |
| KI-22 | Platform coverage | OpenBSD is untested. A `WIN32` branch exists in `CMakeLists.txt` and `audio_backend.cpp`, though `CONTRIBUTING.md` restricts project direction to POSIX only and `src/` relies on POSIX headers (`termios.h`, `unistd.h`, `spawn.h`, `sys/ioctl.h`). | `CMakeLists.txt`, `CONTRIBUTING.md` |
| KI-23 | Attribution | `third_party/miniaudio.h` (Public Domain / MIT-0) is vendored in-tree but not yet listed in `NOTICE`. | `NOTICE`, `third_party/miniaudio.h` |
