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

## Slice 2 complete — automatic rebuild/reload
Preserved and finished the inherited libuv supervisor. Repaired metrics collection,
added initial compile/CMake failure recovery and live-descendant cleanup tests,
pruned failed executable generations and used a lock-free atomic for the HTTP
signal-to-shutdown-thread flag. Source and runtime asset reloads use the same URL.

Verification: release CTest 4/4 (30.53 s); Debug ASan/UBSan CTest 4/4 (38.67 s);
clang-format and diff checks passed. libuv retains the previously recorded GCC
format-truncation warning; no Caramel warnings. Sanitizer reproduction:
`cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DCARAMEL_SANITIZE=ON` then
`cmake --build build-asan --parallel 2` and
`ctest --test-dir build-asan --output-on-failure`. This session reused pinned
source directories with FETCHCONTENT_SOURCE_DIR_{HTTPLIB,CLI11,LIBUV} to avoid
redundant downloads. TSan and non-Linux platforms remain unverified.

Recorded release observations: cold generated-app start 1537.43 ms, incremental
source edit 1334.55 ms, runtime asset restart 263.13 ms; sampled interruptions
10.37–10.46 ms. See benchmarks/hot-reload.md for shared-machine limitations and
raw results. No Laravel runtime comparison or zero-downtime claim.
Progress: 6/94 features, weight 12/314 = 3.82% estimated.

## Slice 3 acceptance and plan
Inspect pinned Container.php and ContainerTest.php, then implement typed
transient and singleton bindings, interface factories, explicit make and cycle
diagnostics. Verify pointer identity, factory failure recovery, rebinding, null
factory rejection and actionable missing-binding errors. Keep application
bootstrap registration single-threaded until concurrent scope semantics exist.
Next: isolated request scopes and lifetime checks, then application providers.

## Slice 3 complete — typed bindings
Implemented bind/singleton/make, interface-to-concrete resolution, supplied
instances, default construction, rebinding and readable cycle diagnostics.
Factories use explicit shared ownership; registration during resolution is
rejected. Concurrent singleton creation is serialized; service calls are not.
Multiple-inheritance interface pointers are converted before type erasure.

Verification: release CTest 6/6 (29.14 s), targeted ASan/UBSan 2/2, compiled
container example, formatting/diff checks. TSan built successfully but could not
start in this environment (`unexpected memory mapping`, exit 66); concurrency
tests passed but no TSan claim. Installed CLI/package smoke for slice 2 also
passed after that slice's full suite.
Progress: 7/94 features, weight 15/314 = 4.78% estimated.

## Slice 4 acceptance and plan
Introduce explicit child scopes with independent scoped caches and shared
singletons. Freeze bootstrap bindings once scopes exist, reject scoped resolution
at root and any scoped dependency during singleton construction (including cached
and indirect cases). Verify concurrency, destruction, exception cleanup and
request-local state across real HTTP calls. No thread-local request globals.
Next: service providers and boot lifecycle once request scopes are verified.

## Slice 4 complete — isolated scopes and HTTP requests
Added explicit scope-owned caches with shared singleton registry, bootstrap
freeze, scoped instance seeding and root/captive lifetime checks. Scopes retain
the registry safely if the root is destroyed. HTTP now supplies one scope and
one owned Request per handler; the two-argument handler receives the scope.
One-argument handlers remain compatible.

Verification: release CTest 8/8 (33.86 s), targeted ASan/UBSan 4/4 (3.68 s),
format/diff checks. Real HTTP test sends 48 concurrent requests, verifies scoped
and singleton identities, request object identity, destruction and recovery after
handler/captive-dependency exceptions. Core tests include concurrent independent
scopes, cached and indirect captive dependencies and root lifetime independence.
Progress: 8/94 features, weight 18/314 = 5.73% estimated.

## Slice 5 acceptance and plan
Inspect Foundation/Application.php and Support/ServiceProvider.php. Add explicit
provider registration with all registration before boot, deterministic once-only
boot/hooks and sticky bootstrap failure. Expose familiar app/Providers scaffolding
and `caramel make:provider` with overwrite/path protection; generated providers
require an explicit bootstrap/providers.cpp entry. Test ordering, duplication,
failures and a generated provider route in route:list/HTTP.

## Slice 5 complete — providers and CLI generation
Provider registration runs immediately, deduplicated by concrete type; all
providers register before boot. Added application booting/booted callbacks,
idempotent successful boot and sticky bootstrap failures. Generated apps include
AppServiceProvider and explicit bootstrap/providers.cpp. `make:provider` uses
exclusive C++23 file creation, rejects unsafe names and output paths, and prints
the bootstrap registration step.

Verification: release CTest 10/10 (37.98 s); ASan/UBSan full CTest 10/10 (47.45 s);
installed-package generated-provider test passed; formatting/diff clean. Tests
cover lifecycle order/deduplication, failed/reentrant boot, route listing, actual
provider HTTP routes, overwrite and symlink escape protection.
Inventory refined from upstream Application.php: added pending deferred/late/
forced provider loading and provider-specific callbacks (weight 3); these gaps
are not included in the completed explicit-provider feature.
Progress: 9/95 features, weight 21/317 = 6.62% estimated.

## Slice 6 acceptance and plan
Inspect Container/ContextualBindingTest.php. Add explicit constructor factory
helper and when<Consumer>().needs<Contract>().give<Concrete>() / factory forms,
with contextual overrides isolated from global singleton/scoped caches. Preserve
cycle detection and lifetime checks, including contextual fallback delegation.
Add typed controller GET actions resolved from the request scope; test real
HTTP injection and exceptions. Next: route verbs/parameters, then middleware.
