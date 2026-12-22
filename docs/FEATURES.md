# Features & Roadmap

Status reflects actual code present in `src/`, `CMakeLists.txt`, and `submodules/`.

**Legend:** ✅ Implemented · 🚧 Partial / In Progress · 📝 Planned · ⛔ Will Not Add

| # | Feature | Status | Implementation Notes |
| --- | --- | --- | --- |
| 1 | Local music playback | ✅ Done | Recursive scan (`wav`, `mp3`, `opus`, `flac`, `ogg`, `m4a`, `aac`, `webm`, lowercase only `KI-04`); `miniaudio` playback + `ffmpeg` fallback. |
| 2 | Online search, streaming & caching | ✅ Done | `yt-dlp` flat-playlist search (`/s:`), `.opus` caching under `$HOME/.cache/mousiki/`, permanent save (`y`). |
| 3 | Synced lyrics fetching & caching | ✅ Done | Native C++ (`libcurl` + `zlib`): sidecar `.ttml` → `.lrc` → Better Lyrics (raw TTML) → KuGou (KRC) → LRCLIB. Manual Retry Lyrics modal (`l`). |
| 4 | Queue management & playlist bulk add | ✅ Done | Add/remove/reorder, queue priority across play modes, YouTube playlist Bulk Add checklist modal (`a` in queue focus). |
| 5 | Local fuzzy search, folder filter & sort | ✅ Done | Live word-level Levenshtein fuzzy search (`/`), folder filter (`f`/`c`), sort cycling (`T`: folder / title / artist). |
| 6 | Visualizers & artwork | 🚧 Partial | Rotating Braille disk art, 2048-pt `kiss_fftr` spectrum strip, Braille 3D reactive sphere, and dual-pass waveform are **done**. `oscilloscope_visualizer.{h,cpp}` and `visualizer.h` are empty placeholders. |
| 7 | State / session persistence | ✅ Done | Atomic `snapshot.json` save/restore (`AutoSave`, `AutoSaveDelayInSec`, pulse indicator). |
| 8 | Duplicate path suppression | ✅ Done | Symlink-canonical path deduplication during `LocalSource::scan()` (not content/fingerprint dedup). |
| 9 | Console log overlay & file logging | ✅ Done | `t` overlay (800-line ring) + `$HOME/.cache/mousiki/logs/console.log` (`basic` / `verbose`). |
| 10 | Themes, colors, borders & font map | ✅ Done | 5 built-in presets, ANSI 256 indices, gradients, custom borders, `font_en` glyph map, 5-tab Settings UI (`s`). |
| 11 | Custom keybindings | ✅ Done | 25 active Browse-mode `HKey*` actions (plus Console/Cheatsheet close keys) are persisted, editable in Settings → Reference, and dispatched via `App::resolve_hotkey_action()`. (`HKeyResetPreference` has no handler.) |
| 12 | `lyrics_pot` submodule integration | 🚧 Staged | `submodules/lyrics_pot/` is present in-tree (C++20 `lyrics-plus` port), not yet wired into `CMakeLists.txt`. |
| 13 | TTML & multi-agent support | ✅ Done | `ttml_sync.{h,cpp}` parses raw TTML (`.ttml` sidecar & Better Lyrics), `<ttm:agent>` IDs/names, line/word `end`/`dur` timings, `x-bg` vocals, and line-synced `<p>`. `lyrics_renderer.{h,cpp}` aligns agent 1 left, agent 2 right, agent 3+/untagged center, and renders overlapping multi-progression across all animation modes. (`x-translation`/`x-roman` spans are skipped.) |
| 14 | TOML config & XDG filesystem layout | 🚧 Planned | `config.example.toml` and target layout in [FILESYSTEM.md](FILESYSTEM.md) exist as specs; runtime still uses `config.txt` and `$HOME/.cache/mousiki/`. |
| 15 | Structured `MSK-*` error emission | 🚧 Planned | Registry documented in [SUPPORT.md](../SUPPORT.md); source emits free-form messages (`KI-12`). |
| 16 | Automated test suite | 📝 Planned | `tests/broken_audio.cpp` and `tests/stub_pcm.cpp` are empty stubs. |
| 17 | Playlists | 📝 Planned | Not implemented. |
| 18 | Favorites & liked songs | 📝 Planned | Not implemented. |
| 19 | Gapless playback & crossfade | 📝 Planned | Not implemented. |
| 20 | 16-band EQ, audio effects & spatial audio | 📝 Planned | Not implemented. |
| 21 | ReplayGain / volume normalization | 📝 Planned | Not implemented. |
| 22 | Metadata editing | 📝 Planned | Read-only probing via `ffprobe` only. |
| 23 | Manual lyrics editing & offset | 📝 Planned | Only query override (`l` Retry Lyrics) is implemented. |
| 24 | MusicBrainz scrobbling | 📝 Planned | Not implemented. |
| 25 | Discord RPC | 📝 Planned | Not implemented. |
| 26 | AI lyrics transcription | 📝 Planned | Not implemented. |
| 27 | Detachable UI & widgets | 📝 Planned | Not implemented. |
| 28 | Listen together & radio mode | 📝 Planned | Not implemented. |
| 29 | Sleep mode | 📝 Planned | Not implemented. |
| 30 | `mousiki-sdk` / `mousiki-ndk` plugin API | 📝 Planned | Not implemented. |
| 31 | Profile, friends list & plugin store | 📝 Planned | Not implemented. |
| 32 | Config export / import | 📝 Planned | Not implemented. |
| 33 | Memory usage screen | 📝 Planned | Not implemented. |
| 34 | Terminal graphics protocols | ⛔ Excluded | Mousiki is strictly Unicode/Braille-based; terminal image protocols (Kitty/Sixel/iTerm2) will not be added. |
| 35 | AppImage packaging | ⛔ Excluded | Relies on distro-specific system libraries (`libcurl`, `zlib`, audio shims, `ffmpeg`); a single portable AppImage is out of scope. |
