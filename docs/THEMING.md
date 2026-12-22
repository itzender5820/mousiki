# Theming & Visual Customization

Mousiki renders purely with ANSI escape codes and Unicode/Braille glyphs—no truecolor assets or terminal graphics protocols are required.

---

## 1. Color Value Model (`src/common/settings.cpp`)

- **Palette indices:** Decimal strings `"1"` through `"255"` (standard 256-color terminal palette).
- **Empty / `"0"`:** Means *no color* (inherit terminal default foreground/background).
- **Legacy migration:** `normalize_color_value()` converts old named values:

| Name | Mapped Index | Name | Mapped Index |
| --- | --- | --- | --- |
| `black` | `0` (none) | `blue` | `12` |
| `gray` / `grey` | `8` | `magenta` | `13` |
| `red` | `9` | `cyan` | `14` |
| `green` | `10` | `white` | `15` |
| `yellow` | `11` | | |

- **`ANSI_index,brightness` syntax:** Supported on legacy color keys (e.g., `border="39,100"`) via `parse_ansi256_brightness()`.

---

## 2. Gradients

Three surfaces support vertical/horizontal gradients between two palette stops:
- **Frame borders:** `ColorBorderTop` → `ColorBorderBottom`
- **Rotating disk art:** `ColorDiskTop` → `ColorDiskBottom` (leave bottom empty for solid)
- **FFT visualizer strip:** `ColorVizLeft` → `ColorVizRight`

Internally, `settings.cpp` also provides `multi_stop_gradient_ansi(left, center, right, t)` for three-stop blending (`viz_left`, `viz_center`, `viz_right`).

---

## 3. Built-In Theme Presets (`apply_theme()`)

Five presets exist in `src/common/settings.cpp` (`theme_names()`). These define ANSI palette indices across core UI fields:

| Field | `default` | `neon` | `mono` | `sunset` | `forest` |
| --- | --- | --- | --- | --- | --- |
| `disk_color` / `_end` | `14` / `12` | `13` / `14` | `15` / `""` | `11` / `9` | `10` / `11` |
| `border_color` | `8` | `13` | `8` | `9` | `10` |
| `active_line_color` | `15` | `15` | `15` | `11` | `15` |
| `active_word_color` | `14` | `10` | `15` | `9` | `10` |
| `inactive_line_color` | `8` | `8` | `8` | `8` | `8` |
| `progress_remaining` / `_played` | `8` / `14` | `8` / `10` | `8` / `15` | `8` / `11` | `8` / `10` |
| `list_color` / `_playing` / `_cursor` | `15` / `14` / `14` | `15` / `10` / `13` | `15` / `15` / `8` | `15` / `11` / `9` | `15` / `10` / `10` |
| `queue_color` / `_playing` | `15` / `14` | `15` / `10` | `15` / `15` | `15` / `11` | `15` / `10` |
| `button_color` | `15` | `13` | `15` | `9` | `10` |
| `visualizer_color` / `_end` | `14` / `13` | `13` / `10` | `15` / `""` | `11` / `9` | `10` / `11` |

> Note: `Settings` struct defaults (`border_color="90"`, `disk_color="36"`, `disk_color_end="34"`, `visualizer_color="32"`, `visualizer_color_end="33"`, `list_cursor_bg_color="238"`) are used when `config.txt` omits fields.

---

## 4. Live Editing in Settings → `COLORS`

Press `s` to open Settings on the `COLORS` tab:
- 14 rows covering `BORDER_COLOR`, `DISK`, `METADATA`, `VIZ`, `PROGRESS_BAR`, `LIST` (inactive/playing/cursor), `QUEUE` (inactive/playing/cursor), and `LYRICS` (inactive/active line/active word).
- Live swatch previews render on the right side of every row (gradient bars, sample progress bar, and lyric text highlight preview).
- Use `Left`/`Right` to switch between FG/Top and BG/Bottom columns, `Enter` to type a palette code (`0`–`255`), and `s` to write `$HOME/.config/mousiki/config.txt`.

---

## 5. Custom Borders & Glyph Mapping

### ASCII / Minimal Borders Recipe
Add to `$HOME/.config/mousiki/config.txt`:
```text
UpperLeftCorner="+"
UpperRightCorner="+"
BottomLeftCorner="+"
LowerRightCorner="+"
Vertical="|"
Horizontal="-"
Seprator=" : "
ListSeparator="|"
```

### Custom `font_en` Glyph Map
Replace ASCII `A–Z`/`a–z` rendered in UI labels with alternate Unicode glyphs without affecting key input:
```text
font_en={
    A={A,a},
    B={B,b},
};
```
`Settings → REFERENCE` displays the active font mapping table read-only below the hotkey rows.

---

## 6. Minimal Monochrome `config.txt` Snippet

```text
ColorBorderTop=240
ColorBorderBottom=240
ColorDiskTop=245
ColorDiskBottom=255
ColorVizLeft=245
ColorVizRight=255
ColorProgressBarPlayed=255
ColorProgressBarPending=238
ColorListInactiveFg=250
ColorListPlayingFg=255
ColorListCursorBg=238
ColorLyricsInactiveFg=240
ColorLyricsActiveLineFg=252
ColorLyricsActiveWordFg=255
ColorLyricsActiveWordBg=236
```
