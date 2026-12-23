# Configuration Reference

## 1. Config File Location & Format

- **Active file:** `$HOME/.config/mousiki/config.toml` (TOML, parsed by `src/common/tiny_toml.h`)
- **Legacy migration fallbacks:** `$HOME/.config/mousiki/config.txt`, then `$HOME/.config/mousiki/settings.txt` (read only when `config.toml` does not exist)
- **Write behavior (`KI-07`):** `App::run()` unconditionally calls `save_settings(settings_)` on exit, atomically rewriting `config.toml` in canonical TOML format via `.tmp` + `rename`.
- **Template:** `config.example.toml` is copied to `$HOME/.config/mousiki/config.toml` by `setup.sh` on fresh installs.

### TOML Schema (`config.example.toml`)
- Tables: `[colors.frame]`, `[colors.list]`, `[colors.queue]`, `[colors.lyrics]`, `[element.ui]`, `[ui.borders]`, `[animation]`, `[logging]`, `[autosave]`, `[paths]`, `[hotkeys]`, `[font.en]` (and additional `[font.*]` tables in file order), and optional `[about]`.
- Comments start with `#` (outside quotes).
- Colors accept integers `1`–`255`; `-1`, `0`, or `""` means terminal default / inherit.
- `paths.local_music` is an array of strings; leading `~` expands to `$HOME`.
- `[hotkeys]` uses snake_case names (`setting`, `volume_up`, `volume_down`, etc.) mapped internally to `HKey*` actions.

### Legacy `config.txt` Syntaxes (Migration Only)
- Comments start with `#`.
- `key=value`, `key="value";`, `key : value`, or `key == value`.
- Booleans accept `true`, `yes`, or `1` (case-insensitive); anything else is `false`.
- Colors accept decimal ANSI 256-color indices (`"1"`–`"255"`) or legacy names (`black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, `gray`, `grey`).

---

## 2. Colors (Panel 1)

| Key | Legacy Key | Struct Default | Notes |
| --- | --- | --- | --- |
| `ColorBorderTop` | `border_color` | `"90"` | Top border gradient start |
| `ColorBorderBottom` | `border_color_bottom` | `"90"` | Bottom border gradient end |
| `ColorDiskTop` | `disk_color` | `"36"` | Disk gradient start |
| `ColorDiskBottom` | `disk_color_end` | `"34"` | Disk gradient end (empty = solid) |
| `ColorMetadataKey` | `meta_key_color` | `""` | Label text (`Name`, `Artist`, …) |
| `ColorMetadataVal` | `meta_val_color` | `""` | Value text |
| `ColorVizLeft` | `visualizer_color` | `"32"` | Visualizer gradient start |
| `ColorVizRight` | `visualizer_color_end` | `"33"` | Visualizer gradient end |
| `ColorProgressBarPlayed` | `progress_played_color` | `""` | Played waveform segment |
| `ColorProgressBarPending` | `progress_remaining_color` | `""` | Remaining waveform segment |
| `ColorListInactiveFg` / `Bg` | `list_color` / `list_inactive_bg_color` | `""` / `""` | List default row |
| `ColorListPlayingFg` / `Bg` | `list_playing_color` / `list_playing_bg_color` | `""` / `""` | Playing track row |
| `ColorListCursorFg` / `Bg` | `list_cursor_color` / `list_cursor_bg_color` | `""` / `"238"` | Hovered list row |
| `ColorQueueInactiveFg` / `Bg` | `queue_color` / `queue_inactive_bg_color` | `""` / `""` | Queue default row |
| `ColorQueuePlayingFg` / `Bg` | `queue_playing_color` / `queue_playing_bg_color` | `""` / `""` | Playing queue item |
| `ColorQueueCursorFg` / `Bg` | `queue_cursor_color` / `queue_cursor_bg_color` | `""` / `""` | Hovered queue item |
| `ColorLyricsInactiveFg` / `Bg` | `inactive_line_color` / `inactive_line_bg_color` | `""` / `""` | Inactive lyric lines |
| `ColorLyricsActiveLineFg` / `Bg` | `active_line_color` / `active_line_bg_color` | `""` / `""` | Active lyric line |
| `ColorLyricsActiveWordFg` / `Bg` | `active_word_color` / `active_word_bg_color` | `""` / `""` | Active synced word |

Additional direct keys accepted on load: `disk_color_gradient`, `progress_timestamp_color`, `button_color`, `status_color`, `pl_active_bg_color`, `viz_left`/`viz_center`/`viz_right`, `lyr_inactive`/`lyr_active_line`/`lyr_active_word`, `viz_style`, `viz_bands` (`8..64`), `viz_density` (`1..5`), `theme_name`.

---

## 3. Element Toggles (Panel 2)

| Key | Legacy Alias | Default | Effect |
| --- | --- | --- | --- |
| `ElimentDisk` | `Eliment_disk` / `Element_disk` | `true` | Show rotating Braille disk art |
| `ElimentDummyButtons` | `Element_dummy_buttons` | `true` | Show transport button boxes |
| `ElimentQueue` | `Eliment_queue` / `Element_queue` | `true` | Show queue panel |
| `ElimentWaveForm` | `Eliment_waveform_progress_bar` / `Element_waveform` | `true` | Show Braille waveform progress bar |
| `ElimentLyrics` | `Eliment_lyrics` / `Element_lyrics` | `true` | Show lyrics panel |
| `LyricsPlaceholderBall` | `Eliment_lyrics_placeholder_ball` | `true` | Show 3D reactive sphere when lyrics unavailable |
| `Visualizer` | `Eliment_visualizer` / `Element_visualizer` | `true` | Show FFT spectrum strip |

---

## 4. Animation, Playback & Lyrics (Panel 3)

| Key | Values / Range | Default | Notes |
| --- | --- | --- | --- |
| `VisualizerFluidity` | `1`–`10` | `1` | Attack alpha (`0.55` responsive → `0.08` ultra-smooth, Climusic `viz_density` curve) |
| `VisualizerDegradationSpeed` | `1`–`10` | `8` | Release alpha (`0.03` slow fade → `0.30` crisp release, inverted Climusic curve) |
| `VisualizerViscosity` | `0`–`10` | `3` | Optional positional neighbor blend (`0.0` → `0.25`; `0` = pure Climusic independent bands) |
| `WaveformStyle` | `raw`, `smooth` | `smooth` | Optional center-weighted blur on 4096-bin envelope |
| `DiskRotationSpeed` | `0.01`–`1.00` | `1.0` | Multiplier on reference angular velocity |
| `PlaybackMode` | `list`, `loop`, `shuffle`, `stop`, `repeat queue` | `list` | Saved as string; internally `0..4` |
| `LyricsAlignment` | `center`, `left`, `right` | `center` | Horizontal alignment inside lyrics panel |
| `LyricsAnimation` | `full`, `word by word`, `line by line`, `letter by letter`, `active line only`, `active word only` | `full` | Underscore variants also accepted on load |
| `ListingStyle` | `1` (`legacy`), `2` (`new`) | `1` | `1` = `dir v1` flat list, `2` = `dir v2` tree explorer (alias `Listing style` / `listing_style`) |
| `SortAs` | `az` (`a-z`), `za` (`z-a`), `abc` (`discovery`) | `abc` | Sort order applied to both `legacy` and `new` listing styles (alias `sort_as`) |

---

## 5. Logging & Autosave

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `ConsoleVerbosity` | `basic`, `verbose` | `basic` | `basic`: app events + commands/output; `verbose`: adds resizes, audio init, spawn errors |
| `ShowStatusMessages` | `true`, `false` | `true` | Hides bottom status line only; Console overlay/log always records |
| `AutoSave` | `true`, `false` | `true` | Periodic `snapshot.json` writes |
| `AutoSaveIndicator` | `true`, `false` | `true` | Show pulse glyph on volume row |
| `AutoSaveDelayInSec` | `>= 1` | `30` | Interval between snapshot writes |
| `AutoSaveChr` | single UTF-8 codepoint | `•` | Only the first UTF-8 character is kept |
| `AutoSaveIndicatorType` | `blink`, `color` | `blink` | Visibility blink vs `C1 → C2 → C1` pulse |
| `AutoSaveC1` | ANSI index or empty | `""` | Falls back to `border_color` |
| `AutoSaveC2` | ANSI index or empty | `""` | Falls back to `visualizer_color` |

---

## 6. Library Paths, Borders, Fonts & About Block

- **`LocalMusicPath=<path>`:** Repeatable; each line appends a directory. Leading `~` expands to `$HOME`. Duplicates are stripped on load. Defaults to `$HOME/Music` and `$HOME/disk/Music` when empty. `$HOME/.cache/mousiki` is appended automatically by `App::App()` (`KI-17`).
- **Border & separator keys:** `UpperLeftCorner` (`╭`), `UpperRightCorner` (`╮`), `BottomLeftCorner` (`╰`), `LowerRightCorner` (`╯`), `Vertical` (`│`), `Horizontal` (`─`), `Seprator` (`:  :`), `ListSeparator` (`|`).
- **Font map block:**
  ```text
  font_en={
      A={A,a},
      B={B,b},
  };
  ```
- **About text block:** `ClassTextAboutApp= { ... };` — rendered verbatim in Settings → `ABOUT APP`.
- **Hotkeys (`HKey*`):** See [KEYBINDINGS.md](KEYBINDINGS.md#5-configurable-hkey-keys--defaults-srccommonsettingscpp). Key names starting with `HKey`, `HKEY`, or `KHEY` are parsed into `Settings::hotkeys`.

---

## 7. Environment Variables

| Variable | Consumer | Behavior |
| --- | --- | --- |
| `HOME` | `settings.cpp`, `cache_manager.cpp`, `console_log.cpp`, `snapshot.cpp`, `local_source.cpp`, `process_util.cpp` | Base directory for config, cache, logs, snapshot, default library, and managed `yt-dlp`. Falls back to `.` where applicable. |
| `MOUSIKI_YTDLP_PATH` | `process_util.cpp` | Overrides `yt-dlp` path if the file exists. Highest priority in resolution order. |
