"""Real generated-app acceptance. No fake compiler/server; bounded cleanup and timings."""
import json
import os
import pathlib
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

CLI = pathlib.Path(sys.argv[1]).resolve()
ROOT = pathlib.Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "build/test-fixtures"
FIXTURES.mkdir(parents=True, exist_ok=True)
metrics = {"clock": "monotonic", "poll_interval_ms": 10, "latencies_ms": {}, "reload_outages_ms": []}


def until(predicate, timeout=30, description="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.02)
    raise AssertionError(f"Timed out: {description}")


def unused_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def process_info(pid):
    try:
        fields = pathlib.Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
        return fields[0], int(fields[1]), fields[19]  # state, parent, start ticks
    except (FileNotFoundError, ProcessLookupError):
        return None


def descendants(pid):
    processes = {}
    for path in pathlib.Path("/proc").glob("[0-9]*/stat"):
        child = int(path.parent.name)
        info = process_info(child)
        if info:
            processes[child] = info
    owned = {pid}
    while True:
        extra = {child for child, info in processes.items() if info[1] in owned}
        if extra <= owned:
            break
        owned |= extra
    return {child: processes[child][2] for child in owned - {pid}}


def source(message):
    return '#include <caramel/http.hpp>\nvoid web_routes(caramel::Application& app) {\n' + \
        'app.get("/", [](const auto&) { return caramel::Response{"' + message + '"}; });\n}\n'


class Server:
    def __init__(self, app, extra=()):
        self.app = app
        self.port = unused_port()
        self.log_path = app.parent / (app.name + "-serve.log")
        self.log_file = self.log_path.open("w")
        self.process = subprocess.Popen([CLI, "--app", app, "serve", "--port", str(self.port), *extra],
                                        stdout=self.log_file, stderr=subprocess.STDOUT)
        self.samples = []
        self.stop_sampling = threading.Event()
        self.thread = threading.Thread(target=self.sample, daemon=True)
        self.thread.start()

    def text(self):
        return self.log_path.read_text()

    def count(self, marker):
        return self.text().count(marker)

    def wait_log(self, marker, after=0):
        return until(lambda: self.count(marker) > after, description=marker)

    def body(self):
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{self.port}/", timeout=0.3) as response:
                return response.read().decode()
        except OSError:
            return None

    def sample(self):
        while not self.stop_sampling.is_set():
            at = time.monotonic()
            self.samples.append((at, self.body()))
            self.stop_sampling.wait(0.01)

    def response(self, message):
        until(lambda: self.body() == message, description=f"response {message!r}")
        assert self.process.poll() is None, self.text()

    def response_contains(self, substring):
        until(lambda: (b := self.body()) is not None and substring in b, description=f"response contains {substring!r}")
        assert self.process.poll() is None, self.text()

    def edit(self, path, text, response=None, name=None, atomic=False):
        ready_count = self.count("Reload complete")
        started = time.monotonic()
        if atomic:
            scratch = path.with_suffix(".save")
            scratch.write_text(text)
            scratch.replace(path)
        else:
            path.write_text(text)
        self.wait_log("Reload complete", ready_count)
        if response is not None:
            self.response(response)
        if name:
            metrics["latencies_ms"][name] = round((time.monotonic() - started) * 1000, 2)
        return started

    def pid(self):
        return int(re.findall(r"Ready .* pid=(\d+)", self.text())[-1])

    def close(self):
        children = descendants(self.process.pid)
        self.process.terminate()
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait(timeout=5)
            raise AssertionError("Supervisor failed bounded shutdown")
        finally:
            self.stop_sampling.set()
            self.thread.join(timeout=2)
            self.log_file.close()
        assert self.process.returncode == 0, self.text()
        assert self.body() is None, "Worker leaked after supervisor exit"
        # Orphaned zombies depend on PID 1 reaping; no live descendants may remain.
        for pid, start in children.items():
            info = process_info(pid)
            assert info is None or info[2] != start or info[0] == "Z", f"Leaked live child {pid}"
        assert not list((self.app / ".caramel/run").glob("worker-*")), "Worker artifacts leaked"


def create(app):
    subprocess.run([CLI, "new", app], check=True, stdout=subprocess.DEVNULL, timeout=10)


with tempfile.TemporaryDirectory(prefix="reload ", dir=FIXTURES) as fixture:
    base = pathlib.Path(fixture)
    app = base / "blog space"
    create(app)
    routes = app / "routes/web.cpp"
    started = time.monotonic()
    server = Server(app, ["--watch", "extra", "--exclude", "resources/ignored"])
    try:
        server.response_contains("Caramel")
        server.wait_log("Reload complete")
        metrics["latencies_ms"]["cold_app_build_and_ready"] = round((time.monotonic() - started) * 1000, 2)
        # Exclusive lock prevents races from a second builder/supervisor.
        duplicate = subprocess.run([CLI, "--app", app, "serve", "--no-watch"], capture_output=True, timeout=10)
        assert duplicate.returncode != 0 and b"Another caramel command" in duplicate.stderr
        started = server.edit(routes, source("B"), "B", "incremental_source")
        metrics["sampling_start"] = started
        errors = server.count("Build failed")
        routes.write_text("this is not valid C++\n")
        server.wait_log("Build failed", errors)
        for _ in range(10):
            assert server.body() == "B", "Compile failure replaced last good worker"
            time.sleep(0.02)
        server.edit(routes, source("C"), "C", "compile_error_recovery")
        ready_count = server.count("Reload complete")
        builds = server.count("Building application")
        for message in ("D", "E", "F"):
            routes.write_text(source(message))
            time.sleep(0.025)
        server.wait_log("Reload complete", ready_count)
        server.response("F")
        assert server.count("Building application") == builds + 1, "Burst not coalesced"
        server.edit(routes, source("G"), "G", "atomic_save", atomic=True)
        # A newly added translation unit links without editing CMake.
        helper = app / "app/message.cpp"
        helper.write_text('const char* message() { return "new source"; }\n')
        linked = source("unused").replace('void web_routes', 'const char* message();\nvoid web_routes').replace('"unused"', 'message()')
        server.edit(routes, linked, "new source", "new_translation_unit")
        count = server.count("Reload complete")
        helper.rename(app / "app/renamed.cpp")
        server.wait_log("Reload complete", count)
        server.response("new source")
        (app / "app/renamed.cpp").unlink()
        server.edit(routes, source("removed"), "removed")
        # Resources/config can restart without invoking CMake.
        count = server.count("Building application")
        old_pid = server.pid()
        server.edit(app / "resources/views/welcome.txt", "asset changed", "removed", "runtime_asset")
        assert server.count("Building application") == count
        assert server.pid() != old_pid
        # Watch extensions and explicit exclusions.
        extra = app / "extra"
        extra.mkdir()
        header = extra / "value.hpp"
        header.write_text('#define VALUE "header one"\n')
        with_header = '#include "extra/value.hpp"\n' + source("unused").replace('"unused"', 'VALUE')
        server.edit(routes, with_header, "header one")
        server.edit(header, '#define VALUE "header two"\n', "header two", "extra_watch_header")
        count = server.count("Reload complete")
        for directory in ("storage/logs", ".git", "build/noise", "resources/ignored", "app/build"):
            path = app / directory
            path.mkdir(parents=True, exist_ok=True)
            (path / "noise.cpp").write_text("ignored")
        time.sleep(0.5)
        assert server.count("Reload complete") == count, "Ignored outputs caused reload"
        # Remove app/build before next explicit CMake build (CMake's glob isn't a watcher).
        (app / "app/build/noise.cpp").unlink()
        # Edits during an actual build queue another build before publishing.
        cmake = app / "CMakeLists.txt"
        original_cmake = cmake.read_text()
        slow = '\nadd_custom_target(slow_build COMMAND ${CMAKE_COMMAND} -E echo CARAMEL_TEST_BUILD_ACTIVE COMMAND ${CMAKE_COMMAND} -E sleep 1)\nadd_dependencies(caramel-app slow_build)\n'
        marker_count = server.count("CARAMEL_TEST_BUILD_ACTIVE")
        cmake.write_text(original_cmake + slow)
        server.wait_log("CARAMEL_TEST_BUILD_ACTIVE", marker_count)
        routes.write_text(source("queued edit"))
        server.wait_log("Changes during build")
        server.response("queued edit")
        server.wait_log("Reload complete", count)
        server.edit(cmake, original_cmake, "queued edit")
        # Sample outage durations for reloads only (exclude intentional crash tests).
        sampling_start = metrics.pop("sampling_start")
        samples = [(at, body) for at, body in server.samples if at >= sampling_start]
        outage = None
        for at, body in samples:
            if body is None and outage is None:
                outage = at
            if body is not None and outage is not None:
                metrics["reload_outages_ms"].append(round((at - outage) * 1000, 2))
                outage = None
        metrics["outage_note"] = "10ms HTTP sampling; excludes intentional startup failure and worker crash tests; not a zero-downtime guarantee"
        # A valid build whose bootstrap crashes must roll back, then recover on edit.
        bootstrap = app / "bootstrap/app.cpp"
        original_bootstrap = bootstrap.read_text()
        failures = server.count("Worker failed readiness")
        bootstrap.write_text(original_bootstrap.replace("try {", 'try { throw std::runtime_error("test startup failure");'))
        server.wait_log("Worker failed readiness", failures)
        server.response("queued edit")
        server.edit(bootstrap, original_bootstrap, "queued edit", "startup_failure_recovery")
        # Unexpected worker exit has a bounded restart budget, reset by an edit.
        for index in range(3):
            ready_count = server.count("Ready http")
            os.kill(server.pid(), signal.SIGKILL)
            server.wait_log("Ready http", ready_count)
            server.response("queued edit")
        os.kill(server.pid(), signal.SIGKILL)
        server.wait_log("Restart limit reached")
        assert server.process.poll() is None
        server.edit(routes, source("after crash limit"), "after crash limit")
        # Shut down during a long CMake child tree; no listeners or active descendants.
        mark = server.count("CARAMEL_TEST_BUILD_ACTIVE")
        cmake.write_text(original_cmake + slow.replace("sleep 1", "sleep 30"))
        server.wait_log("CARAMEL_TEST_BUILD_ACTIVE", mark)
    except BaseException:
        print(server.text(), file=sys.stderr)
        raise
    finally:
        server.close()
    # --no-watch builds once and does not reload, clean TERM.
    cmake.write_text(original_cmake)
    server = Server(app, ["--no-watch"])
    try:
        server.response("after crash limit")
        server.wait_log("Reload complete")
        routes.write_text(source("not watched"))
        time.sleep(0.5)
        assert server.body() == "after crash limit"
    finally:
        server.close()
    # Initial compilation failure has no last-good worker, but still recovers.
    broken = base / "initial failure"
    create(broken)
    broken_routes = broken / "routes/web.cpp"
    broken_routes.write_text("invalid initial source")
    server = Server(broken)
    try:
        server.wait_log("Build failed")
        assert server.process.poll() is None and server.body() is None
        server.edit(broken_routes, source("initial recovery"), "initial recovery")
        # A CMake configuration failure also keeps the last working response.
        manifest = broken / "CMakeLists.txt"
        manifest_source = manifest.read_text()
        failures = server.count("Build failed")
        manifest.write_text(manifest_source + "\nmessage(FATAL_ERROR intentional)\n")
        server.wait_log("Build failed", failures)
        assert server.body() == "initial recovery"
        server.edit(manifest, manifest_source, "initial recovery")
    finally:
        server.close()
    # CLI errors and worker bind failure are bounded and nonzero.
    for args in (["serve", "--port", "0"], ["serve", "--watch", "../outside"]):
        assert subprocess.run([CLI, "--app", app, *args], capture_output=True, timeout=10).returncode != 0
    with socket.socket() as occupied:
        occupied.bind(("127.0.0.1", 0))
        occupied.listen()
        result = subprocess.run([CLI, "--app", app, "serve", "--no-watch", "--port", str(occupied.getsockname()[1])], capture_output=True, timeout=20)
        assert result.returncode != 0

result_file = ROOT / "build/hot_reload_metrics.json"
result_file.write_text(json.dumps(metrics, indent=2) + "\n")
print(json.dumps(metrics, indent=2))
