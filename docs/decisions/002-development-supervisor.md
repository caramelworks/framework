# Development supervisor

The MVP's useful pattern is debounced snapshots, serialized incremental builds
and retention of the old worker on failure. Caramel uses the already pinned
libuv for spawn/reap and cpp-httplib for HTTP readiness. POSIX process groups own
build descendants; `flock` prevents two Caramel commands writing the same build.
No shell interpolates application paths. The implementation is Linux-first.

libuv `fs_event` does not provide portable recursive watching, while individual
`fs_poll` handles require their own discovery traversal. A small filesystem
snapshot adapter provides deterministic new/delete/rename and atomic-save
handling without adding another watcher dependency. Poll every 50 ms, debounce
150 ms, ignore generated subtrees and symlinks. Compare modification time/size;
metadata-preserving edits and huge trees remain limitations. Re-evaluate native
recursive watcher backends after measuring large applications.

Each successful build is copied into `.caramel/run/worker-*` before restart.
Build failures never touch the running generation. A token-bearing readiness
response verifies the new child, with rollback on startup failure. Completed and
failed generations are pruned; owned files are removed at normal shutdown.
Runtime assets trigger restart without CMake. Source edits during a build queue
another build before publication; transient edits reverted during a build are
not independently queued. Source/build files use a documented extension list.

Restart uses the same host/port, with a brief interruption. It is not zero
downtime. Crash retries are bounded at three until another edit; TERM escalates
to KILL after two seconds, covering compiler/linker descendants. SIGKILL of the
supervisor cannot run RAII cleanup; stale artifacts may remain in that case.
Readiness lives only in a worker started with the internal development flag;
normal application execution has no watcher or readiness route.

Upstream reference: pinned Laravel Foundation/Console/ServeCommand.php uses
Symfony Process, defaults to 127.0.0.1 and restarts on environment edits.
Caramel intentionally preserves a fixed port (no automatic fallback), uses
`--no-watch` rather than `--no-reload`, and compiles C++ before reloading.
