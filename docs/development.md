# Editing a Caramel application

After building Caramel, generate an app and start it once:

```sh
build/caramel new ../sandbox/blog
build/caramel --app ../sandbox/blog serve
```

Edit `routes/web.cpp` and refresh `http://127.0.0.1:8000`. The CLI rebuilds and
reloads automatically. Compiler diagnostics stay in the terminal. On a compile
error, the last good server keeps answering; fix the source to recover. A startup
failure attempts to restore the previous executable. A cold build failure leaves
the supervisor watching until the next edit.

Options: `--host 127.0.0.1`, `--port 8000`, `--no-watch`, `--debounce 150`,
repeatable `--watch extra` and `--exclude resources/generated` (relative subtrees,
not glob patterns). Defaults watch app, bootstrap, routes, config, database,
resources, public, tests, cmake, CMakeLists.txt, CMakePresets.json and .env.
Symlinks and directories named .git, .caramel, build, storage, node_modules,
vendor and _deps are ignored. Additional roots must stay inside the app.

C/C++ source/header extensions, .inc, .cmake and CMake manifests trigger builds;
other files restart the worker without compiling. This does not yet implement
configuration or template parsing. Generated apps discover new .cpp files under
app, bootstrap and routes without CMake edits. Keep generated outputs out of those
source trees: the CMake source glob does not share the watch exclusion list.

`caramel --app ../sandbox/blog route:list` builds and lists routes when the app is
not being served. The exclusive build lock currently rejects concurrent commands.
Normal production execution is the built `build/caramel-app`; it has no watcher.
The HTTP layer and supervisor are early Linux implementations, not production
readiness or complete Laravel parity claims.

Run `ctest --test-dir build -R hot_reload --output-on-failure` to reproduce the
edit/failure/recovery acceptance and write `build/hot_reload_metrics.json`.
Timing includes scanning, debounce, compilation, restart and HTTP confirmation;
a cold app measurement reuses the already built framework and dependencies.
Requests are sampled every 10 ms plus request duration. Reported interruptions
are sampled durations, not precise packet-level downtime or zero-downtime proof.
See [recorded measurements](../benchmarks/hot-reload.md).
