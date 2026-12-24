# Support & Error Code Specification

## Error Code Format

- **Format:** `MSK-<DOMAIN><NNN>` (e.g., `MSK-DEC002`). Assigned numbers are permanent and never reused.
- **Severity ranges:**
  - `001–099` — Recoverable
  - `100–199` — User action required
  - `200–299` — Fatal for that item/operation
  - `900+` — Internal bugs
- **Message rule:** State what happened + why (if known) + what to do. Use placeholders like `{file}`; never expose raw paths or secrets in user-facing messages.

> **Implementation note:** Error codes are centralized in `src/common/error_codes.h` and emitted across playback, decode, storage, network/lyrics, audio output, and configuration paths.

---

## Error Code Registry

### PLY — Playback
| Code | Message |
| --- | --- |
| `PLY001` | Playback stalled. Buffering `{track}`… |
| `PLY002` | Couldn't start `{track}`. Skipping to the next song. |
| `PLY003` | Seek position is outside the track length. |
| `PLY004` | Gapless transition failed; falling back to normal playback. |
| `PLY005` | Couldn't find `{track}` to continue after cached intro; switching to the next track. |
| `PLY200` | Playback engine crashed. Restarting it now. |

### DEC — Decode / Format
| Code | Message |
| --- | --- |
| `DEC001` | `{file}` has a damaged section; skipped `{n}` seconds. |
| `DEC100` | Format `{ext}` isn't supported yet. |
| `DEC101` | `{file}` is DRM-protected and can't be played. Use an unencrypted copy. |
| `DEC200` | `{file}` is corrupted or empty (0 bytes). |
| `DEC201` | Unsupported sample rate or bit depth: `{rate}`. |
| `DEC202` | Codec `{codec}` is missing on this device. |
| `DEC203` | PCM buffer exceeded maximum safety limit. |

### FIL — Files / Storage
| Code | Message |
| --- | --- |
| `FIL001` | `{file}` moved or was deleted. Removed from queue. |
| `FIL100` | No permission to read `{folder}`. Grant storage access in app settings. |
| `FIL101` | Storage is full; can't save cache/downloads. |
| `FIL102` | SD card or external drive was removed. |
| `FIL103` | Filename has unsupported characters. |
| `FIL200` | File is locked by another app. |
| `FIL201` | Path is too long. |

### NET / STR — Network & Streaming
| Code | Message |
| --- | --- |
| `NET001` | No connection. Playing offline tracks only. |
| `NET002` | Slow connection; quality lowered to `{q}`. |
| `NET003` | Request timed out after `{s}`s. |
| `NET100` | Metered/mobile data blocked by your settings. |
| `STR101` | Track unavailable in your region. |
| `STR102` | Rate limit reached; retry in `{s}`s. |
| `STR200` | Stream was removed by the provider. |
| `STR201` | Server error `{http}`; try again later. |

### AUD — Audio Output
| Code | Message |
| --- | --- |
| `AUD001` | Output device changed. Playback paused. |
| `AUD002` | Bluetooth disconnected. |
| `AUD100` | Audio focus taken by another app. |
| `AUD101` | Exclusive/bit-perfect mode unavailable on this device. |
| `AUD200` | No audio output device found. Connect speakers or headphones and retry. |
| `AUD201` | Equalizer preset `{name}` is invalid or corrupt. |

### LIB — Library / Database
| Code | Message |
| --- | --- |
| `LIB001` | Scan interrupted; resume later. |
| `LIB002` | Duplicate track detected: `{track}`. |
| `LIB100` | Playlist `{name}` already exists. |
| `LIB101` | Playlist import has `{n}` unreadable entries. |
| `LIB200` | Library database is corrupted. Rebuild from files? |
| `LIB201` | Database version `{v}` is newer than this app. Update Mousiki to open it. |
| `LIB202` | Migration failed at step `{n}`; backup restored. |

### QUE / LYR / CFG — Queue, Lyrics & Config
| Code | Message |
| --- | --- |
| `QUE001` | Queue is empty. |
| `QUE100` | Queue limit (`{n}`) reached. |
| `QUE101` | Can't reorder: item no longer exists. |
| `LYR001` | No lyrics found for `{track}`. |
| `LYR002` | Lyrics timing doesn't match the track. |
| `LYR003` | Tags (ID3/Vorbis) are unreadable; using filename. |
| `LYR004` | Album art is too large or invalid; skipped. |
| `CFG100` | Settings file is invalid; defaults restored. |
| `CFG101` | Unknown setting `{key}` ignored. |

### SYS — Internal
| Code | Message |
| --- | --- |
| `SYS900` | Unexpected error. Report ID: `{uuid}`. |
| `SYS901` | Out of memory. |
| `SYS902` | Feature not implemented. |
| `SYS903` | Invalid state: `{state}`. |

---

## Process Exit Codes

Stderr lines may carry the corresponding `MSK-` code prefix (e.g., `MSK-FIL100: ...`).

| Code | Meaning | Code | Meaning |
| --- | --- | --- | --- |
| `0` | Clean exit | `77` | Permission denied |
| `1` | General error | `78` | Config error |
| `2` | Bad arguments | `126` | Cannot execute |
| `64` | Bad usage | `127` | Not found |
| `66` | Input file missing | `130` | Stopped by `Ctrl+C` (`SIGINT`) |
| `69` | Service unavailable | `143` | Terminated (`SIGTERM`) |
| `74` | I/O error | | |

---

## UI Notification Box Specs

### Info
```
╭──────────────────────────────╮
│ ℹ  Changes saved to config.  │
╰──────────────────────────────╯
```

### Success
```
╭──────────────────────────────╮
│ ✓  Build completed in 1.4s   │
╰──────────────────────────────╯
```

### Warning
```
╭──────────────────────────────╮
│ ⚠  Low disk space remaining  │
╰──────────────────────────────╯
```

### Error
```
╭──────────────────────────────╮
│ ✕  Connection timed out      │
╰──────────────────────────────╯
```

### Dismissible
```
╭─ Update Available ──────── × ─╮
│ Version 2.4.0 is ready.       │
╰───────────────────────────────╯
```

---

## Maintainer Contact

| Channel | Handle |
| --- | --- |
| Discord | `itx.ender` |
| Instagram | `itx._.ender` |
| Email | `itz.ender5820@gmail.com` |
| Reddit | `u/Different-injury-884` |
