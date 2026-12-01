# Native foundation (2026-12-01)
- cpp-httplib 0.69.0 (MIT), commit 22a57ffeba9f319d529ae8a1380773eaee591678:
  the MVP fit, small integration, maintained HTTP parser/server. Boost.Beast
  requires more HTTP orchestration; Drogon brings a competing framework surface.
  HTTP only initially; TLS is not claimed. Four blocking worker threads and a
  queue of 128, 1 MiB request body, five-second read/write timeouts. Review
  production concurrency/streaming later. Library compiled once behind native API.
- CLI11 2.7.2 (BSD-3-Clause), commit 919ce47dad39520a6e9a695d3e2d222c6920a445:
  command parsing, help, validation and exit codes. Avoid a custom parser for CLI.
  Small internal worker protocol remains explicit, not a second public CLI.
- libuv 1.51.0 (MIT plus bundled notices in LICENSE), commit
  5152db2cbfeb5582e9c27c5ea1dba2cd9e10759b: process spawning/reaping and path
  discovery for the supervisor. Mature native infrastructure, avoids fork/exec
  lifecycle reinvention. POSIX process groups supplement child-tree shutdown.
- Dependency archive SHA256 hashes pinned in CMake. No optional HTTP crypto or
  compression dependencies enabled, no system-wide installation required. CLI11
  header-only, libuv links platform threads/dl/rt as configured upstream.
  License notices are installed with the framework. Fetches use official GitHub.
- C++23, CMake >=3.24, Linux first. No fallback needed with GCC 13. macOS/Windows
  not verified. Native APIs will be explicit where C++ lacks PHP reflection.
