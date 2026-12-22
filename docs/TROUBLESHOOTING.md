# Troubleshooting

Start diagnosis by enabling verbose logging in `$HOME/.config/mousiki/config.txt`:

```text
ConsoleVerbosity=verbose
```

Then inspect the live **Console overlay** (`t`) or read `$HOME/.cache/mousiki/logs/console.log` (truncated on each launch).

---

## 1. Build Issues

### Missing `CURL` or `ZLIB` during CMake configure
- **Cause:** Development headers are missing (`curl-config` / `zlib.h` / `zlib.pc`).
- **Fix:** Install dev packages listed in [INSTALLATION.md](INSTALLATION.md#2-install-system-packages) (e.g., `libcurl4-openssl-dev zlib1g-dev` on Debian/Ubuntu, `curl zlib` on Termux/Arch, `libcurl-devel zlib-devel` on Fedora).

### Built binary is ~12 MB instead of compact Release size
- **Cause (`KI-18`):** On Android/Termux, the CMake toolchain can set `CMAKE_BUILD_TYPE=RelWithDebInfo` before `CMakeLists.txt`'s fallback check runs.
- **Fix:** Configure explicitly:
  ```bash
  cmake -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j"$(nproc)"
  ```

### `setup.sh` fails copying `config.txt`
- **Cause (`KI-03`):** `config.txt` is not present in the repository root.
- **Fix:** Run `mkdir -p ~/.config/mousiki && touch ~/.config/mousiki/config.txt` and re-run `setup.sh`, or build directly with CMake.

---

## 2. Audio & Decoding Issues

### Track loads visually but produces no sound
- **Cause:** Audio device initialization failed (`ma_device_init` / `ma_device_start`).
- **Diagnosis:** Set `ConsoleVerbosity=verbose` and check `console.log` for `audio: ma_device_init failed:` or `audio: ma_device_start failed:`.
- **Fix:**
  - **Linux:** Ensure `pipewire-pulse` / `pulseaudio` or ALSA devices are active.
  - **Android/Termux:** Ensure OpenSL ES output is available and media volume is unmuted.
  - **Inside Mousiki:** Press `x` to verify mute is off; press `1` to raise volume.

### `.opus` / YouTube cached tracks play silence or fail to decode
- **Cause:** `miniaudio`'s built-in decoder does not decode Opus, so Mousiki falls back to `ffmpeg` (`ffmpeg -nostdin -v error -i <file> -f f32le -ac 1 -ar 44100 -`).
- **Fix:** Verify `ffmpeg` and `ffprobe` are installed and on `PATH` (`command -v ffmpeg ffprobe`).

### End of a long track cuts off early
- **Cause (`KI-13`):** `StreamingPcm` reserves capacity from duration metadata × `1.25` and never reallocates; wildly underestimated headers clamp trailing samples (`capacity_exceeded`).
- **Fix:** Remux the container so duration headers match actual length (e.g., `ffmpeg -i in.mp3 -c copy out.mp3`).

---

## 3. Online Search & Streaming (`yt-dlp`)

### `/s:<query>` returns no results or Bulk Add fails
- **Diagnosis:** Open Console (`t`) to see the exact `yt-dlp` command, stdout/stderr, and exit code.
- **Common causes & fixes:**
  1. `yt-dlp` missing or outdated — verify `yt-dlp --version`, or override via `MOUSIKI_YTDLP_PATH=/path/to/yt-dlp`.
  2. YouTube extraction blocked — ensure `$HOME/.config/yt-dlp/config` contains `--extractor-args "youtube:player_client=android"`.
  3. Search filter too strict — `OnlineSource::search()` applies `categories *= 'Music' & duration >= 90`; shorter clips or uncategorized uploads are filtered out. Use Bulk Add with a direct video/playlist URL to bypass that filter.
  4. Special characters in query (`"`, `$`, `` ` ``) — see `KI-10` in [KNOWN-ISSUES.md](../KNOWN-ISSUES.md); avoid unescaped shell metacharacters in `/s:` queries.

---

## 4. Lyrics Issues

### Lyrics not found or mismatched
- **Check sidecar cache first:** Delete `<track_dir>/<track_stem>.lrc` if a bad result was cached locally, or press `l` (**Retry Lyrics**) to edit `Title`/`Artist`/`Ft`, toggle qualifiers (`Slowed`, `Reverb`, `Remix`, etc.), and force a fresh network lookup.
- **Inspect provider calls:** Open Console (`t`) to check responses from Better Lyrics (`https://lyrics-api.boidu.dev/getLyrics`), KuGou (`http://lyrics.kugou.com/...`), and LRCLIB (`https://lrclib.net/api/get`).
- **Note (`KI-11`):** KuGou uses plaintext HTTP; networks/proxies that block HTTP port 80 will fall through to LRCLIB.

---

## 5. Local Library, Keybindings & Config

### Local audio files do not appear in the list
- **Cause (`KI-04`):** `LocalSource::is_audio_file()` matches lowercase extensions only (`.wav`, `.mp3`, `.opus`, `.flac`, `.ogg`, `.m4a`, `.aac`, `.webm`). Rename `.MP3`/`.FLAC` to lowercase.
- Confirm your directories are listed via `LocalMusicPath=` lines in `$HOME/.config/mousiki/config.txt` (default when empty: `$HOME/Music`, `$HOME/disk/Music`).
- On Termux, ensure storage permissions are granted (`termux-setup-storage`).

### Custom `HKey*` bindings or `config.example.toml` edits have no effect
- **`config.example.toml` (`KI-02`):** Runtime reads `$HOME/.config/mousiki/config.txt` only.
- **Unmapped `HKey*` action:** Only the 25 active Browse-mode `HKey*` actions are dispatched by `App::resolve_hotkey_action()` (`HKeyResetPreference` has no handler, and `HKeySearchOnline` is a Search-mode prefix). See [KEYBINDINGS.md](KEYBINDINGS.md).

### Settings reset or comments disappear from `config.txt`
- **Cause (`KI-07`):** `App::run()` rewrites `config.txt` canonically on every clean exit. Keep backups outside `config.txt` if you maintain custom comments.

### Left arrow does not seek backward
- Fixed (`KI-06` resolved): `Left` arrow is now isolated from `Shift+D` via `KeyCode`, so `Left`/`Right` seek ±5s in both track-list and queue focus, and `u`/`U` + `Shift+D` reorder the queue.

### Startup restores an unwanted track/queue
- Delete the snapshot file and relaunch:
  ```bash
  rm -f ~/.cache/mousiki/snapshot/snapshot.json
  ```

---

## 6. Terminal Rendering

- **Torn or stale frame after resize/switch:** Press `k` to force a full redraw.
- **Layout cramped or clipped:** Rendered width clamps to `40..200` columns; list height shrinks dynamically down to `0` rows on very short terminals to prevent scroll duplication.
- **Broken UTF-8 / wide characters:** Ensure a UTF-8 locale is available (`locale`). `main.cpp` falls back to `C.UTF-8` when locale is unset or `"C"`.

---

## 7. Reporting a Bug

Include compiler version, OS/terminal, steps to reproduce, the relevant excerpt from `$HOME/.cache/mousiki/logs/console.log` (with secrets/private paths redacted), and any applicable `MSK-*` code from [SUPPORT.md](../SUPPORT.md).
