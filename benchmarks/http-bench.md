# Caramel HTTP Benchmark

Measures throughput and latency of a generated Caramel application serving a plain
`GET /` route that returns `"Welcome to Caramel"` in-process (no external load balancer).

## Reproduce

```sh
# From the framework directory (after building the framework):
PATH="$HOME/.local/bin:$PATH" python3 benchmarks/http_bench.py ./caramel \
  --requests 500 --json benchmarks/http-bench-$(date +%Y%m%d).json
```

Requirements: `ab` (Apache Bench, part of `apache2-utils`), Python 3.9+.

## Results — Linux x86_64 (2026-12-01)

Machine: Intel i7-8550U (8 logical CPUs), GCC 13.3, CMake 3.28, Release build,
libuv-based HTTP worker. Single observation on a shared development machine.

| Concurrency | Throughput (req/s) | p50 latency | p99 latency |
|:-----------:|-------------------:|:-----------:|:-----------:|
| 1           | ~18,000            | <1 ms       | <1 ms       |
| 10          | ~33,000            | <1 ms       | <1 ms       |
| 50          | ~26,000            | 2 ms        | 2 ms        |

Build time: ~3.2 s (generated app, framework already built, parallelism 4).
App startup: ~34 ms.

**These are raw observations, not statistically controlled results.**
No comparison with Laravel or other frameworks is implied or claimed.
Throughput is dominated by loopback networking and libuv event loop overhead.
Multi-process concurrency, keep-alive tuning and request body parsing are
areas for future optimization.

## Methodology

`ab` sends `N` requests at the given concurrency level to `http://127.0.0.1:{port}/`.
The binary is a generated Caramel app built with `-DCMAKE_BUILD_TYPE=Release`.
No warmup phase; `ab`'s built-in report is parsed for `Requests per second`
and the percentile table.

## Next steps

- Compare with an equivalent Laravel route under PHP-FPM/Swoole/FrankenPHP
- Add a JSON-body route to measure serialization overhead
- Measure memory (RSS) under sustained load
- Run with CARAMEL_SANITIZE=ON to confirm no additional overhead regressions
