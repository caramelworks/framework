# Development reload measurements

2026-12-01, Linux x86_64, Intel i7-8550U (8 logical CPUs), GCC 13.3,
CMake 3.28. Release framework/generated app; CMake parallelism 2. Framework and
native dependencies already built. Source fixture: generated plain GET route.
These are single observations on a shared development machine, not a statistically
controlled benchmark or a comparison with Laravel. Sanitizer compilation was
running concurrently during this acceptance run.

Reproduce from the framework directory:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build -R hot_reload --output-on-failure
cat build/hot_reload_metrics.json
```

[Raw release observations](hot-reload-linux-release.json):

| Operation | Edit/start to readiness |
|---|---:|
| Fresh generated app build/start | 1537.43 ms |
| Incremental route edit | 1334.55 ms |
| Recovery after compile error | 1335.25 ms |
| Atomic editor save | 1355.20 ms |
| Added translation unit | 1335.66 ms |
| Runtime asset restart (no compilation) | 263.13 ms |
| Watched external header edit | 1294.23 ms |

HTTP sampling at 10 ms plus request duration observed seven routine reload
outages between 10.37 and 10.46 ms. A short gap may fall between samples; these
are sampled durations, not precise bounds. Intentional worker crashes and
startup failures are excluded from outage metrics. The implementation uses
stop/start at the same port and does not guarantee zero downtime.

Acceptance also covers compiler and CMake errors retaining the last working
response, edits during compilation, burst coalescing, deletion/rename, ignored
outputs, rollback, restart budget, initial-build recovery and child-tree shutdown.
Framework cold compilation, throughput, p50/p95/p99, RSS and equivalent Laravel
comparisons remain pending. No performance superiority is claimed.
