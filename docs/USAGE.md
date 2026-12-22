# Usage Guide

Launch Mousiki with no arguments:

```bash
./build/mousiki
```

On startup, Mousiki switches to the terminal alternate screen buffer, enables raw non-blocking input, initializes `$HOME/.cache/mousiki/logs/console.log`, loads `$HOME/.config/mousiki/config.txt`, restores any saved session snapshot (once), and scans local music directories.

---

## 1. Interface Layout

From top to bottom (rendered width clamped to `40..200` columns; list height scales dynamically up to 8 rows based on terminal height):

1. **Metadata Panel:** Rotating Braille disk art, track metadata (`Name`, `Artist`, `Format`, `Sampling`, `Size`, `Location`), and synced lyrics panel (replaced by an audio-reactive 3D Braille sphere when lyrics are unavailable and `LyricsPlaceholderBall=true`).
2. **Visualizer Strip:** Live mirrored `kiss_fftr` spectrum bars below the metadata panel (if `Visualizer=true`).
3. **Progress & Waveform Panel:** Dual-pass Braille waveform (`raw` or `smooth`), timestamps, volume bar, optional autosave pulse indicator, and control buttons.
4. **Search Bar & Play Mode Indicator:** Shows active search query (`/s:` prefix for online results) and a single-letter play-mode badge: `L` (list), `R` (loop/repeat), `S` (shuffle), `Q` (repeat queue), `O` (stop).
5. **Track List & Queue Panels:** Local or online track list on the left; playback queue on the right (`Tab` switches focus).
6. **Status Line:** Transient one-line notifications (auto-clears after 5 seconds; toggle via `ShowStatusMessages`).

---

## 2. Local Library & Search

- **Default scan paths** (when `LocalMusicPath` is unset): `$HOME/Music` and `$HOME/disk/Music`. `$HOME/.cache/mousiki` is appended automatically at startup so cached streams appear in the library.
- **Supported extensions (lowercase only, `KI-04`):** `.wav`, `.mp3`, `.opus`, `.flac`, `.ogg`, `.m4a`, `.aac`, `.webm`.
- **Duplicate suppression:** Symlinked roots resolving to the same canonical path are listed once.
- **Live local search (`/`):** Typing updates the filtered list immediately. Exact substring matches outrank word-level Levenshtein fuzzy hits (tolerates minor typos). Press `Enter` to confirm or `Esc` to restore the previous view.
- **Folder filter:** Press `f` to restrict the local view to the highlighted track's parent directory; press `c` to clear.
- **Listing & sorting:** Configure `ListingStyle` (`1` = `legacy` / `dir v1`, `2` = `new` / `dir v2`) and `SortAs` (`az`, `za`, `abc` / `discovery`) in Settings → `ANIMATION` or `config.txt`. Press `T` in Browse mode to cycle `SortAs`:
  - **`legacy` (`dir v1`, default):** Refined flat list with dashed top/bottom rules, exact separator spacing, and `..` truncation (`<idx> | <title> | <artist> | <mm:ss>`).
  - **`new` (`dir v2`):** Tree explorer starting at `root/` showing configured folders (with recursive song count, summed minutes, `├──`/`└──` connectors, and 2-digit index). Press `Enter` to open subfolders (or play a file), `r` to return to the previous directory (restoring cursor position), and `a` on a folder to queue all tracks inside it. Searching (`/`) temporarily displays fuzzy matches in flat layout; clearing search returns to the active folder.

---

## 3. Online Search, Streaming & Downloading

1. Press `/` to enter Search mode.
2. Type `/s:<query>` and press `Enter` (example: `/s:midnight city`).
3. `yt-dlp` enumerates YouTube matches (`categories *= 'Music' & duration >= 90`) using `--flat-playlist -j`.
4. Press `Enter` on a result to resolve and download best audio as `.opus` into `$HOME/.cache/mousiki/`. Playback starts as soon as decoding begins.
5. **Save permanently (`y`):** Moves a playing cached track into the first configured `LocalMusicPath` (fallback `$HOME/Music`) as `<title> - <artist>.<ext>` (or `<title>.<ext>`), updating the active path so sidecar `.lrc` files follow it.
6. Press `Esc` in Browse mode to return to the full local library.

---

## 4. Queue Management & Playlist Bulk Add

- **Focus switch:** `Tab` toggles `Up`/`Down` navigation between the track list and the queue panel.
- **Add / remove:** In list focus, `a` appends the highlighted track to the queue. `d` removes the hovered queue item.
- **Reorder (queue focus):** `u`/`U` moves the hovered queue item up; `Shift+D` moves it down (`Left`/`Right` arrows continue seeking ±5s).
- **Queue priority:** On track finish or manual `n` skip, the queue takes precedence over the list. In `shuffle` mode, a random queued item is picked; in `repeat queue` mode, played queue items rotate back to the tail.
- **Bulk Add (YouTube playlist):** While **queue-focused**, press `a` to open the 62-column floating Bulk Add modal:
  1. Paste an `http://` or `https://` playlist (or single video) URL and press `Enter`.
  2. Navigate results with `Up`/`Down` and toggle selection (`*`) with `Space`.
  3. Press `Enter` to queue starred tracks only, `a` to queue all tracks, or `Esc` to cancel.

---

## 5. Playback Modes

Cycle with `m`:
- **`list` (`L`):** Advances sequentially through the list until the end.
- **`loop` (`R`):** Repeats the current track on completion (manual `n` still advances).
- **`shuffle` (`S`):** Randomizes next track selection from queue or list.
- **`repeat queue` (`Q`):** Loops queued items indefinitely (rotates instead of popping).
- **`stop` (`O`):** Stops after the current track finishes.

---

## 6. Lyrics & Manual Retry

When a track plays, Mousiki checks `<track_dir>/<track_stem>.lrc`, then queries Better Lyrics (HTTPS, word-synced), KuGou (HTTP, word-synced KRC), and LRCLIB (HTTPS, line-synced). Network hits are cached next to the audio file.

If auto-fetched lyrics are missing or mismatched, press `l` to open the **Retry Lyrics** floating modal (pre-filled from track metadata, splitting `ft.`/`feat.` when possible):
- Edit `Title`, `Artist`, `Ft` and toggle qualifiers (`Reverb`, radio group `Slowed`/`Ultra Slowed`/`Sped Up`, `Remix` + custom text, `Other` + custom text).
- Submit to re-fetch from the network (`force_network = true`).

---

## 7. Overlays & Session Recovery

- **Settings (`s`):** Full-screen 5-tab overlay (`COLORS`, `ON/OFF`, `ANIMATION`, `REFERENCE`, `ABOUT APP`). Press `s` to save to `config.txt` and exit; `Esc`/`q` exits back to Browse (note `KI-07`: `App::run()` still saves in-memory settings on exit).
- **Console (`t`):** Read-only scrollable view of the in-memory log buffer (up to 800 lines) mirroring `$HOME/.cache/mousiki/logs/console.log`. Press `t` or `Esc` to close.
- **Cheatsheet (`?`):** Quick reference showing configured `HKey*` labels. Press `?` or `Esc` to close.
- **Refresh UI (`k`):** Forces a full redraw if a terminal resize or session switch tore the frame.
- **Autosave / Resume:** When `AutoSave=true`, saves playback state (`now_playing`, `position_sec`, `play_mode`, `muted`, `volume`, `cursor_*`, `queue`) every `AutoSaveDelayInSec` seconds to `$HOME/.cache/mousiki/snapshot/snapshot.json` and restores it once on the next launch.
