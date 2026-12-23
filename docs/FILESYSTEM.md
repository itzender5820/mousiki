# Filesystem Layout Specification

This document covers both:
1. The **current runtime layout** implemented in source today.
2. The **target POSIX layout specification** planned for future releases.

> Do not assume the target layout is active until the corresponding loader/migration changes land in `src/`.

---

## 1. Current Runtime Layout (Implemented)

All paths below are derived from `$HOME` (falling back to `.` if `$HOME` is unset). `XDG_CONFIG_HOME` and `XDG_CACHE_HOME` are not yet read by code (`KI-19`).

```text
$HOME/
├── .config/
│   └── mousiki/
│       ├── config.toml            # Active TOML config (read on launch, rewritten on exit)
│       ├── config.txt             # Legacy fallback (read only if config.toml is absent)
│       └── settings.txt           # Legacy fallback (read only if config.toml and config.txt are absent)
│
├── .cache/
│   └── mousiki/
│       ├── <title>.opus           # Downloaded YouTube audio cache (max 200-byte stem)
│       ├── <title>.lrc            # Sidecar lyrics for cached streams
│       ├── logs/
│       │   └── console.log        # Truncated at every launch (800-line memory buffer)
│       ├── quickstart/
│       │   ├── data.cache         # Track index + cached durations (MSK-QS-1 TSV)
│       │   └── resume_clip.bin    # Up to 7 s mono f32 PCM (MSKQSPC1); consumed once
│       └── snapshot/
│           └── snapshot.json      # Atomic .tmp + rename; deleted after startup restore
│
└── .local/
    └── share/
        └── mousiki/
            └── bin/
                └── yt-dlp         # Standalone binary downloaded by setup.sh (non-Termux)
```

| Path | Source Module | Disposable | Notes |
| --- | --- | --- | --- |
| `$HOME/.config/mousiki/config.toml` | `src/common/settings.cpp` | No | Canonical TOML format rewritten atomically on exit (`save_settings()`). |
| `$HOME/.config/mousiki/config.txt` | `src/common/settings.cpp` | No | Read-only migration fallback if `config.toml` is absent. |
| `$HOME/.config/mousiki/settings.txt` | `src/common/settings.cpp` | No | Read-only migration fallback. |
| `$HOME/.cache/mousiki/` | `src/backend/cache_management/cache_manager.cpp` | Yes | Auto-appended to `local_music_paths` by `App::App()`. |
| `$HOME/.cache/mousiki/logs/console.log` | `src/common/logging/console_log.cpp` | Yes | Truncated (`std::ios::trunc`) on each startup. |
| `$HOME/.cache/mousiki/quickstart/data.cache` | `src/backend/cache_management/quickstart_cache.cpp` | Yes | Cached tracks, durations, `file_size`, and `mtime`; verified asynchronously while the UI runs. |
| `$HOME/.cache/mousiki/quickstart/resume_clip.bin` | `src/backend/cache_management/quickstart_cache.cpp` | Yes | Up to 7 s mono `f32` PCM + metadata saved on exit; played immediately on next launch and deleted once consumed. |
| `$HOME/.cache/mousiki/snapshot/snapshot.json` | `src/backend/snapshot/snapshot.cpp` | Superseded | Written via `snapshot.json.tmp` + `fs::rename`, fallback direct write. Consumed once on restore (`delete_snapshot()`). |
| `<track_dir>/<track_stem>.lrc` | `src/backend/lyrics/lyrics_fetcher.cpp` | Cache | Checked before network; written on network hit. |
| `$HOME/.local/share/mousiki/bin/yt-dlp` | `setup.sh`, `src/common/process_util.cpp` | No | Overridable with `MOUSIKI_YTDLP_PATH`; falls back to `PATH`. |

---

## 2. Final Planned Directory Layout (Target)

Future releases separate disposable cache, configuration, runtime libraries/helpers, persistent user data, and state/logs under XDG-aware directories:

- **Cache:** `$XDG_CACHE_HOME/mousiki/` (fallback `$HOME/.cache/mousiki/`) — strictly disposable.
- **Configuration:** `$XDG_CONFIG_HOME/mousiki/` (fallback `$HOME/.config/mousiki/`).
- **Runtime libraries & helpers:** `$HOME/.local/lib/mousiki/` (loaded via explicit path / `RPATH`; not on the default dynamic loader path).
- **Persistent user data:** `$XDG_DATA_HOME/mousiki/` (fallback `$HOME/.local/share/mousiki/`).
- **State & logs:** `$XDG_STATE_HOME/mousiki/` (fallback `$HOME/.local/state/mousiki/`).

```text
.
├── .cache
│   └── mousiki
│       ├── lrc
│       └── music
├── .config
│   └── mousiki
│       └── config.toml
└── .local
    ├── lib
    │   └── mousiki
    │       ├── libanima_cli.so
    │       ├── libaudio_effect.so
    │       ├── librcp_bridge.so
    │       └── lyrics_pot
    ├── share
    │   └── mousiki
    │       ├── playlist
    │       │   ├── alan_walker.m3u
    │       │   ├── playlist_1.m3u
    │       │   ├── playlist_2.m3u
    │       │   └── playlist_3.m3u
    │       ├── profile
    │       │   ├── fav_music.toml
    │       │   ├── liked_music.toml
    │       │   └── user_profile.toml
    │       └── usr
    │           └── user_credentials.age
    └── state
        └── mousiki
            ├── last_session.toml
            ├── logs
            │   ├── 2026-12-20_11-48-00.log
            │   ├── 2026-12-21_04-53-00.log
            │   └── 2026-12-21_07-26-00.log
            └── user_history.toml
```

> Structured on-disk configuration, profile, history, and session files use TOML (`.toml`), playlists use `.m3u`, and `tiny_json.h` remains reserved for external API and `yt-dlp` JSON payloads.

### Target Storage Classification

| Path | Classification | Disposable | Responsibility |
| --- | --- | --- | --- |
| `.cache/mousiki/lrc/` | Cache | Yes | Regenerable cached lyric files (`.lrc` / `.ttml`). |
| `.cache/mousiki/music/` | Cache | Yes | Regenerable downloaded media cache. |
| `.config/mousiki/config.toml` | Configuration | No | User configuration file (TOML). |
| `.local/lib/mousiki/` | Runtime resources & helpers | No | Shared libraries (`libanima_cli.so`, `libaudio_effect.so`, `librcp_bridge.so`) and managed helper executable (`lyrics_pot`). |
| `.local/share/mousiki/playlist/` | Persistent user data | No | User playlists in portable `.m3u` format. |
| `.local/share/mousiki/profile/` | Persistent user data | No | Favorites (`fav_music.toml`), liked tracks (`liked_music.toml`), and user profile (`user_profile.toml`). |
| `.local/share/mousiki/usr/` | Credentials | No | Encrypted credentials (`user_credentials.age`; restrict dir to `0700` and file to `0600`). |
| `.local/state/mousiki/last_session.toml` | Recovery state | Until superseded | Atomic session recovery snapshot (TOML). |
| `.local/state/mousiki/user_history.toml` | Persistent state | No | Playback history (TOML). |
| `.local/state/mousiki/logs/` | Diagnostics | Policy-based | ISO-sorted diagnostic logs (`YYYY-MM-DD_HH-MM-SS.log`); retain last 3 files. |

> During implementation, current runtime `quickstart/` files (`data.cache`, `resume_clip.bin`) remain disposable cache under `.cache/mousiki/`, and `yt-dlp` (non-Termux managed copy) remains accounted for in `setup.sh` / `src/common/process_util.cpp` until migration lands.

---

## 3. Data Integrity & Security Requirements

- Prefer atomic writes (write temp file on the same filesystem, then `rename`) for critical config, data, and snapshot files.
- Validate stored data before loading; handle missing directories and permission failures explicitly without crashing.
- Never treat disposable cache as authoritative user data; upgrades and cache cleanup must preserve `.config/mousiki/`, `.local/share/mousiki/`, and `.local/state/mousiki/`.
- Restrict permissions on credential files; never store plaintext credentials or log secrets.
- Validate filesystem paths and handle symlinks carefully (avoid escaping intended storage locations).
- Strip path separators and reserved bytes from derived cache filenames while preserving valid UTF-8 boundaries (`CacheManager::sanitize()`).

## 4. Specification Maintenance

Update this document whenever runtime paths change or migrations from Section 1 to Section 2 are implemented.
