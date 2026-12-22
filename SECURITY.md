# Security Policy

## Supported Versions

Security fixes land on the latest release and the `main` branch. Verify against `main` before reporting issues observed on older builds.

## Reporting a Vulnerability

**Do not open a public issue for security vulnerabilities.**

Submit reports privately via the repository **Security** tab (**Report a vulnerability**). Include:

- Impact and realistic attacker capability
- Minimal reproduction steps (sample media, config, query, or environment)
- Mousiki version/commit, compiler, and platform (Linux, Android/Termux, macOS, OpenBSD)
- Redacted logs/configs (strip credentials, tokens, private paths, and server addresses)

Response timeline is best-effort (volunteer-maintained): target initial reply within **7 days**, status updates during triage/fix, and optional credit in release notes.

## Scope

### In Scope
- Memory corruption, crashes, or code execution via malformed audio files, container headers (`native_duration.cpp`), metadata (`ffprobe` output), `.lrc`/TTML/KRC lyrics blobs (`lyrics_fetcher.cpp`, `zlib` inflate), `config.txt`, or `snapshot.json` (`tiny_json.h`).
- Command injection or argument confusion across `posix_spawnp("sh", "-c", ...)` invocations in `process_util.cpp`, `online_source.cpp`, `youtube_source.cpp`, `metadata_probe.cpp`, and `waveform.cpp`.
- Unsafe filesystem operations, symlink traversal, or cache filename collisions (`cache_manager.cpp`, sidecar `.lrc` writes, stream download move on `y`).
- Unsafe download/verification or privilege escalation behavior in `setup.sh` (including standalone `yt-dlp` download on Linux/macOS).
- Credential or sensitive data exposure in logs (`$HOME/.cache/mousiki/logs/console.log`) or Console overlay (`t`).

### Out of Scope
- Vulnerabilities solely within upstream `yt-dlp`, `FFmpeg`/`ffprobe`, `libcurl`, `zlib`, `miniaudio`, or `kissfft` (report upstream; still report if Mousiki's usage amplifies impact).
- Attacks requiring local write access to the user's own `$HOME/.config/mousiki/` or `$HOME/.local/share/mousiki/bin/`.

## Known Security Caveats (Tracked)

See [KNOWN-ISSUES.md](KNOWN-ISSUES.md) for active items already identified in source:

- **KI-10 — Unquoted search query interpolation:** `OnlineSource::search()` and `probe_title()` interpolate `query` inside double quotes passed to `sh -c` rather than `shell_quote()`.
- **KI-11 — Plaintext HTTP lyrics provider:** KuGou requests use `http://lyrics.kugou.com/...` (no TLS). Better Lyrics and LRCLIB use HTTPS via `libcurl` (`CURLOPT_FOLLOWLOCATION` enabled, 10s connect timeout).
- **Subprocess note:** Python/`syncedlyrics` has been removed; lyrics fetching runs natively in C++ via `libcurl` + `zlib`. `yt-dlp`, `ffmpeg`, and `ffprobe` are executed via `posix_spawnp` with `STDIN_FILENO` redirected to `/dev/null`.
