# Known Issues & Technical Debt

Verified against the current codebase (`src/`, `CMakeLists.txt`, `tests/`). Previously tracked items (`KI-04`, `KI-07`, `KI-08`, `KI-10`–`KI-23`) have been resolved and covered by automated tests under `tests/`.

## Deferred

| ID | Area | Issue | Source Reference |
| --- | --- | --- | --- |
| KI-09 | `lyrics_pot` | `submodules/lyrics_pot/` is staged in-tree but not added to `CMakeLists.txt` or called by `src/backend/lyrics/lyrics_fetcher.cpp`. Intentionally deferred. | `CMakeLists.txt`, `submodules/lyrics_pot/` |
