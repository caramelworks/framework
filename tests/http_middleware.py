"""End-to-end middleware pipeline: global, group-scoped, execution order, short-circuit."""
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

cli = pathlib.Path(sys.argv[1]).resolve()
fixtures = pathlib.Path(__file__).resolve().parents[1] / "build/test-fixtures"
fixtures.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="http middleware ", dir=fixtures) as directory:
    app = pathlib.Path(directory) / "app"
    subprocess.run([cli, "new", app], check=True, stdout=subprocess.DEVNULL, timeout=10)
    (app / "routes/web.cpp").write_text(r'''
#include <caramel/http.hpp>
#include <string>
void web_routes(caramel::Application& app) {
    // Global middleware: prepend "G:" to response body
    app.use([](const caramel::Request& req, caramel::Application::Next next) {
        auto r = next();
        r.body = "G:" + r.body;
        return r;
    });

    // Route without group middleware
    app.get("/plain", [](const caramel::Request&) {
        return caramel::Response{"plain"};
    });

    // Group middleware: prepend "A:" to response body
    app.group("/api", [](caramel::RouteGroup& g) {
        g.middleware([](const caramel::Request&, caramel::RouteGroup::Next next) {
            auto r = next();
            r.body = "A:" + r.body;
            return r;
        });
        g.get("/data", [](const caramel::Request&) {
            return caramel::Response{"data"};
        });
        // Nested group adds its own middleware
        g.group("/admin", [](caramel::RouteGroup& sub) {
            sub.middleware([](const caramel::Request&, caramel::RouteGroup::Next next) {
                auto r = next();
                r.body = "X:" + r.body;
                return r;
            });
            sub.get("/stats", [](const caramel::Request&) {
                return caramel::Response{"stats"};
            });
        });
    });

    // Short-circuit: global middleware can bypass handler
    app.get("/blocked", [](const caramel::Request&) {
        return caramel::Response{"should not reach"};
    });
    app.use([](const caramel::Request& req, caramel::Application::Next next) {
        if (req.path == "/blocked")
            return caramel::Response{"blocked", 403};
        return next();
    });
}
''')
    subprocess.run(["cmake", "-S", app, "-B", app / "build", "-DCMAKE_BUILD_TYPE=Release"],
                   check=True, timeout=30)
    subprocess.run(["cmake", "--build", app / "build", "--parallel", "2"],
                   check=True, timeout=60)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    process = subprocess.Popen([app / "build/caramel-app", "--port", str(port)], cwd=app)

    def get(path):
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", timeout=5) as response:
                return response.status, response.read().decode()
        except urllib.error.HTTPError as error:
            return error.code, error.read().decode()

    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                assert get("/plain")[0] == 200
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(0.02)
        # Global middleware wraps plain route
        assert get("/plain") == (200, "G:plain"), "global middleware on plain route"
        # Global + group middleware on /api/data
        assert get("/api/data") == (200, "G:A:data"), "global+group middleware order"
        # Global + group + nested group middleware on /api/admin/stats
        assert get("/api/admin/stats") == (200, "G:A:X:stats"), "nested group middleware order"
        # Short-circuit middleware (second use() call) blocks /blocked.
        # Outer middleware (first use()) still wraps the response from the
        # inner short-circuit, so body starts with "G:".
        status, body = get("/blocked")
        assert status == 403, f"short-circuit status: {status}"
        assert body == "G:blocked", f"short-circuit body: {body}"
    finally:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
            raise
    assert process.returncode == 0
    print("http_middleware: all tests passed")
