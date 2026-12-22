# Contributing to Mousiki

Contributions of all sizes are welcome—bug fixes, performance work, features, documentation, and refactors—provided they respect the project's POSIX architecture, error-code registry, and licensing terms.

## 1. Required Reading

| File | Purpose |
| --- | --- |
| [README.md](README.md) | Project overview, build commands, runtime layout |
| [AGENTS.md](AGENTS.md) | Coding standards, dependency/testing rules, workflow constraints |
| [SUPPORT.md](SUPPORT.md) | `MSK-*` error-code registry, exit codes, UI notification specs |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Module boundaries, threading model, data pipelines |
| [KNOWN-ISSUES.md](KNOWN-ISSUES.md) | Existing gaps and active technical debt |

## 2. Architectural Policy (POSIX-Only)

Mousiki targets POSIX systems (Linux, Android/Termux, macOS; OpenBSD untested). Contributions must **not**:
- Convert the architecture into a POSIX + Win32 hybrid.
- Introduce Win32-specific APIs as a system backend or replace existing POSIX interfaces (`termios.h`, `sys/ioctl.h`, `posix_spawnp`, `pread`, `unistd.h`).
- Introduce unnecessary runtime dependencies (prefer C++17 STL / POSIX / existing deps).

## 3. Code Layout & Style

- **Include convention:** Cross-directory headers use `src/`-relative paths (e.g., `"common/logging/console_log.h"`); same-directory headers use bare filenames (e.g., `"player.h"`). Third-party headers (`"miniaudio.h"`, `"kiss_fftr.h"`) resolve via `target_include_directories`.
- **Formatting:** Follow [.clang-format](.clang-format) (`BasedOnStyle: LLVM`, `IndentWidth: 4`, `ColumnLimit: 100`, `SortIncludes: Never`, `SeparateDefinitionBlocks: Always`). Run `clang-format -i` only on files you modify—do not reformat unrelated files or `third_party/`.
- **Error handling:** Use existing `MSK-*` codes from [SUPPORT.md](SUPPORT.md); never reuse an assigned code or invent one without updating the registry. Never leak credentials or raw sensitive paths in user-facing text.
- **Process safety:** Spawn subprocesses through `run_capture()` (`posix_spawnp`, stdin redirected to `/dev/null`)—never `popen()`/`fork()` inside multithreaded paths. Use `shell_quote()` for untrusted arguments (see `KI-10` in [KNOWN-ISSUES.md](KNOWN-ISSUES.md)).
- **Thread safety:** Preserve `StreamingPcm` SPSC acquire/release ordering and epoch counters on async jobs (`lyrics_epoch_`, `waveform_epoch_`, `device_gen_`).

## 4. Submodules (`submodules/lyrics_pot`)

`submodules/lyrics_pot/` is an independently usable Apache 2.0 project maintained by the repository author (currently staged, **not yet linked** into Mousiki's build).
- Contributors may modify, improve, fix, and redistribute submodule code under Apache 2.0 terms.
- Preserve existing copyright, license, and attribution notices.
- Keep standalone submodule builds/behavior intact when editing it.

## 5. Build & Verification Checklist

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

Before submitting a change:
1. Build passes with zero new errors/warnings.
2. Affected interactive paths verified manually (automated tests in `tests/` are currently empty stubs).
3. Relevant `docs/` files and [SUPPORT.md](SUPPORT.md) updated to match implemented behavior (do not document unimplemented features).
4. Changes kept focused; no unrelated reformatting, lockfile churn, or silent dependency additions.
5. `clang-format` check clean on modified files.

## 6. Licensing

By contributing, you confirm you have the right to submit your work under the repository's [LICENSE](LICENSE) (Apache License 2.0). Third-party and submodule licenses apply independently; do not alter or strip attribution notices in [NOTICE](NOTICE) or vendored headers.
