# Frequently Asked Questions

### What is Mousiki?
Mousiki is a lightweight C++17 terminal music player for POSIX systems (Linux, Android/Termux, macOS). It renders a keyboard-driven TUI using ANSI escape codes and Unicode/Braille glyphs, with local playback, YouTube search/streaming via `yt-dlp`, synced lyrics, live FFT visualization, and session recovery.

### Why did Mousiki move from `ffplay`/SDL to `miniaudio`?
On Android/Termux CLI builds, SDL's audio backend expects an Android `Activity` with Java glue, causing `SDL_OpenAudioDevice` to fail silently outside an app wrapper. Using `miniaudio` directly targets `OpenSL ES` on Android, `PulseAudio`/`ALSA` (PipeWire-compatible) on Linux, and `Core Audio` on macOS, while letting playback start against a still-filling `StreamingPcm` buffer.

### Do I still need Python or `syncedlyrics`?
No. Lyrics fetching was rewritten in native C++ (`src/backend/lyrics/lyrics_fetcher.cpp`) using `libcurl` and `zlib`. The only optional tool that may use Python transitively is `yt-dlp` on Termux (where Termux packages its own Bionic-libc build); on Linux/macOS, `setup.sh` downloads a standalone `yt-dlp` binary.

### Why is `submodules/lyrics_pot/` in the repo if it isn't built?
`lyrics_pot` (a standalone C++20 port of `lyrics-plus`) is staged in `submodules/lyrics_pot/` for future integration. It is intentionally **not** added to `CMakeLists.txt` or linked into Mousiki yet while the directory migration stabilizes.

### Why is `ffmpeg` still required if `miniaudio` handles playback?
`miniaudio`'s built-in decoders cover WAV, MP3, FLAC, and OGG in-process. `ffmpeg` serves as the fallback decoder for formats `miniaudio` does not decode natively—most importantly `.opus` files cached by `yt-dlp`—and `ffprobe` provides full metadata tags (`title`, `artist`, `date`, `codec_name`, `sample_rate`).

### Why does `config.example.toml` exist if the app reads `config.txt`?
`config.example.toml` documents the planned TOML configuration schema (aligned with the target layout in [FILESYSTEM.md](FILESYSTEM.md)). The current loader in `src/common/settings.cpp` still reads and writes `$HOME/.config/mousiki/config.txt`.

### Does Mousiki work offline?
Yes. Local audio playback, fuzzy search, folder filtering, sorting, queue management, FFT/sphere/waveform rendering, and previously cached `.lrc` sidecar lyrics work entirely offline. `yt-dlp` and network lyrics providers are only invoked when you trigger online search, stream an uncached track, or fetch missing lyrics.

### Why does my `~/.cache/mousiki/` folder appear inside my local track list?
`App::App()` automatically appends `$HOME/.cache/mousiki` to `settings_.local_music_paths` so previously streamed YouTube tracks are immediately browsable offline. You can permanently move a playing cached track to your first configured `LocalMusicPath` with `y`.

### Is Windows supported?
No, by project policy. Although legacy `WIN32` CMake/backend branches exist in `CMakeLists.txt` and `audio_backend.cpp`, [CONTRIBUTING.md](../CONTRIBUTING.md) restricts architectural direction to POSIX systems, and core modules use POSIX APIs (`termios.h`, `sys/ioctl.h`, `posix_spawnp`, `pread`, `unistd.h`).

### Does Mousiki support Kitty/Sixel/iTerm2 terminal image protocols?
No. Mousiki is intentionally Unicode/Braille-only for maximum terminal compatibility across Linux, macOS, and Termux.

### Will Mousiki ship an AppImage?
No. Mousiki links against distro-specific system libraries (`libcurl`, `zlib`, audio backends) and relies on external `ffmpeg`/`yt-dlp`, so a single universal AppImage is excluded (see [FEATURES.md](FEATURES.md)).

### How is Mousiki licensed?
- **Mousiki & `submodules/lyrics_pot`:** Apache License 2.0 ([LICENSE](../LICENSE), [NOTICE](../NOTICE))
- **Vendored `kissfft`:** BSD 3-Clause (`third_party/kissfft/`)
- **Vendored `miniaudio.h`:** Public Domain (Unlicense) or MIT-0 (`third_party/miniaudio.h`)
