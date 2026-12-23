# Keybindings Reference

> Browse-mode actions dispatch through `App::resolve_hotkey_action()` using hotkey values loaded from `[hotkeys]` in `config.toml` (mapped to `HKey*` internally, or edited in Settings → Reference). Non-`HKey` built-ins (`u`/`U`, `w`/`W`, `r`/`R`, `T`, `Esc`) remain active unless overridden by an explicit binding.

---

## 1. Browse Mode (Default Runtime Bindings)

| Key | Action | Notes |
| --- | --- | --- |
| `Up` | Move cursor up | Moves in focused panel (`list` or `queue`); isolated from `A` |
| `Down` | Move cursor down | Auto-scrolls viewport; isolated from `B` |
| `Tab` | Switch panel focus | Toggles between track list and queue |
| `Enter` | Play selected item / Open folder | In `dir v2`, opens highlighted folder or plays song |
| `p` / `P` | Play / pause | Toggles pause without dropping device |
| `n` / `N` | Next track | Queue takes priority; manual skip always advances |
| `b` | Previous track | Relative to currently playing track in current list |
| `Right` | Seek forward `+5s` | Clamped to reserved buffer capacity; isolated from `C` |
| `Left` | Seek backward `-5s` | Works in both list and queue focus; isolated from `D` |
| `u` / `U` | Move queue item up | Effective in queue focus |
| `D` (`Shift+D`) | Move queue item down | Effective in queue focus (isolated from `Left` arrow and `d`) |
| `1` | Volume `+5%` | Clamped to `0..100` |
| `2` | Volume `-5%` | Clamped to `0..100` |
| `x` / `X` | Mute / unmute | Sets volume to `0` without pausing |
| `m` / `M` | Cycle play mode | `list` → `loop` → `shuffle` → `stop` → `repeat queue` |
| `a` | Add to queue / Open Bulk Add | List focus: add track (or entire folder in `dir v2`); Queue focus: open YouTube playlist Bulk Add |
| `d` | Remove hovered queue item | Removes from queue panel |
| `/` | Enter Search mode | Live fuzzy local search; prefix `/s:` for YouTube |
| `f` / `F` | Filter by folder | Restricts local list to hovered track's directory |
| `c` | Clear folder filter | Restores unfiltered local list |
| `T` | Cycle `SortAs` | `a-z` → `z-a` → `discovery` (applies to both `legacy` and `new` listing styles) |
| `r` / `R` | Return to previous directory | Active in `dir v2` mode (list focus) |
| `w` / `W` | Toggle waveform style | Switches `raw` ↔ `smooth` and recomputes current track |
| `y` / `Y` | Save cached stream permanently | Moves playing cached file to 1st `LocalMusicPath` |
| `l` / `L` | Open Retry Lyrics modal | Pre-filled from current track metadata |
| `s` / `S` | Open Settings overlay | 5-tab full-screen configuration UI |
| `t` | Open Console overlay | Read-only log buffer (up to 800 lines) |
| `?` | Open Cheatsheet overlay | Displays configured `HKey*` bindings |
| `k` / `K` | Refresh UI | Forces full redraw on next frame |
| `Esc` | Reset view to full local library | Clears search query, folder filter, and online view |
| `q` / `Q` | Quit | Exits cleanly and writes `config.toml` |

> **Terminal input note:** `TerminalIO::poll_key()` decodes CSI/SS3 escape sequences into isolated `KeyCode` values (`>= 1000`: `KEY_UP`, `KEY_DOWN`, `KEY_RIGHT`, `KEY_LEFT`, `KEY_HOME`, `KEY_END`, `KEY_INSERT`, `KEY_DELETE`, `KEY_PAGE_UP`, `KEY_PAGE_DOWN`, `KEY_SHIFT_TAB`). Arrow keys never collide with `'A'`/`'B'`/`'C'`/`'D'`, and unknown/modified escape sequences are consumed cleanly instead of leaking trailing bytes.

---

## 2. Search Mode (`/`)

| Key | Action |
| --- | --- |
| Printable ASCII (`32..126`) | Append character and update live local preview |
| `Backspace` (`127` / `8`) | Delete last character and update preview |
| `Enter` | Commit search (runs `yt-dlp` when input starts with `/s:`) |
| `Esc` | Cancel and restore pre-search list source & query |

---

## 3. Settings Overlay (`s`)

| Key | Action |
| --- | --- |
| `Tab` | Switch tabs (`COLORS` → `ON/OFF` → `ANIMATION` → `REFERENCE` → `ABOUT APP`) |
| `Up` / `Down` | Move row cursor (scrolls text on `ABOUT APP`) |
| `Left` / `Right` | `COLORS`: switch FG/BG column; `ON/OFF` & `ANIMATION`: quick-cycle option |
| `Enter` | Edit highlighted cell (font-map rows on `REFERENCE` are read-only) |
| `s` / `S` | Save `config.toml` and return to Browse mode |
| `Esc` / `q` / `Q` | Return to Browse mode without explicit save (note `KI-07`) |

---

## 4. Modal & Overlay Keys

### Bulk Add (`a` while queue-focused)
- **Phase 1 (URL input):** Type/paste URL, `Enter` to fetch via `yt-dlp`, `Esc` to cancel.
- **Phase 2 (results checklist):** `Up`/`Down` navigate, `Space` toggle star (`*`), `Enter` queue starred items, `a` queue all items, `Esc` cancel.

### Retry Lyrics (`l`)
- Navigate fields (`Title`, `Artist`, `Ft`, `Reverb`, `Slowed`, `Ultra Slowed`, `Sped Up`, `Remix` + dynamic text, `Other` + dynamic text), edit text / toggle checkboxes, submit to force network re-fetch (`force_network = true`), or cancel with `Esc`.

### Console (`t`) & Cheatsheet (`?`)
- **Console:** `HKeyConsole` (default `t` / `T`) or `Esc` closes (read-only view).
- **Cheatsheet:** `HKeyCheatsheet` (default `?`) or `Esc` closes.

---

## 5. Configurable `HKey*` Keys & Defaults (`src/common/settings.cpp`)

| Config Key | Default | Config Key | Default |
| --- | --- | --- | --- |
| `HKeySetting` | `"s"` | `HKeySwitchBetweenCards` | `"TAB"` |
| `HKeyNavigateUp` | `"ARROW_KEY_UP"` | `HKeyTogglePlayPause` | `"p"` |
| `HKeyNavigateDown` | `"ARROW_KEY_DOWN"` | `HKeyCyclePlayMode` | `"m"` |
| `HKeyPlay` | `"ENTER"` | `HKeyFilterForFolder` | `"f"` |
| `HKeySearch` | `"/"` | `HKeyClearFilter` | `"c"` |
| `HKeySearchOnline` | `"/s:"` | `HKeyQuit` | `"q"` |
| `HKeyPlayNextSong` | `"n"` | `HKeyResetPreference` | `"e"` |
| `HKeyPlayPreviousSong` | `"b"` | `HKeyDownloadStream` | `"y"` |
| `HKeySeekForward` | `"ARROW_KEY_RIGHT"` | `HKeyRefreshUi` | `"k"` |
| `HKeySeekBackward` | `"ARROW_KEY_LEFT"` | `HKeyConsole` | `"t"` |
| `HKeyIncreaseVolume` | `"1"` | `HKeyToggleMute` | `"x"` |
| `HKeyDecreaseVolume` | `"2"` | `HKeyCheatsheet` | `"?"` |
| `HKeyAddHoveringSongToQueue` | `"a"` | `HKeyRetryLyrics` | `"l"` |
| `HKeyRemoveHoveringSongFromQueue` | `"d"` | | |

> Explicitly setting a key to `""` preserves it as unbound instead of re-filling the default.
> Note: `HKeyResetPreference` exists in defaults and Settings → Reference, but has no active handler in `App::handle_key()`.
