# Progress
## Initial inspection — 2026-12-01
- Framework repository already initialized with no commits; preserved it.
- Requested `.agents/skills/caramel-engineering/SKILL.md` missing. Found and read
  workspace `SKILL.md` with the matching skill in full. Root PROMPT/AGENTS read.
- MVP inspected read-only: sandbox/hello-world/dev.cpp, Makefile, main.cpp,
  server.cpp and framework/main.*. Its polling watcher coalesces edits, serializes
  Make, retains old worker on failure; lacks readiness/rollback and bounded restart.
  MVP uses cpp-httplib 0.56.0, nlohmann/json; no code copied. Original not executed.
- Baseline pinned in upstream.md. Linux/GCC 13/CMake 3.28 available.

## Slice 1 acceptance and plan
Generate a familiar app with `caramel new`, compile against the installed package,
serve a real GET response and list routes; actionable CLI errors and overwrite
protection. Reuse cpp-httplib and CLI11. Keep vendor headers out of public headers
so ordinary edits don't compile HTTP infrastructure. Validate with CTest and a
real generated app before a local commit. Next: mandatory supervised watch mode.

Slice 1 verified: release build; CTest 2/2; installed CLI and static CMake package
independently generated, compiled and served an application (including spaces in
paths), HEAD, 404, route listing, safe overwrite and graceful TERM. Formatting
and diff whitespace checks passed. Initial libuv upstream GCC format-truncation
warning recorded, no Caramel warnings. Sanitizers pending next slice.

## Slice 2 acceptance and plan
Implement default `serve` watch with libuv child ownership, debounced snapshots,
incremental CMake, isolated worker generations, HTTP readiness, rollback, bounded
crash restart, and exclusive app build lock. Test cold/edit/error/recovery, atomic
saves, new/deleted/renamed sources, burst and in-build edits, assets, exclusions,
shutdown and latency. No broad feature expansion before this acceptance passes.

## Resumption and progress tracker — 2026-12-01
Read the actual `.agents/skills/caramel-engineering/SKILL.md` in full, root
AGENTS/PROMPT, pinned reference commits, and MVP watcher/Makefile read-only.
Preserved foundation commit 4cf3637 and inherited unfinished supervisor sources.
No baseline change or MVP writes.

Added a weighted inventory of 94 features across all 38 pinned Illuminate
components plus delivery infrastructure. 5 completed features, weight 8/314 =
2.55%, **estimated** until the behavior inventory is comprehensive. The offline
viewer is `./scripts/progress.sh`; JSON updates use sibling-file atomic rename.

Verification: `python3 tests/progress.py` passed 3 tests. Release build and the
working-tree CTest suite passed 3/3 after fixing an inherited test metrics error
(`pop` inside a list comprehension). Supervisor work remains uncommitted and
in_progress for further review, child cleanup checks and sanitizer verification.
Next: finish mandatory hot-reload slice, then typed container bindings.
