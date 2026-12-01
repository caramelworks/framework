"""End-to-end route parameter extraction via live HTTP server."""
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
with tempfile.TemporaryDirectory(prefix="http params ", dir=fixtures) as directory:
    app = pathlib.Path(directory) / "app"
    subprocess.run([cli, "new", app], check=True, stdout=subprocess.DEVNULL, timeout=10)
    (app / "routes/web.cpp").write_text(r'''
#include <caramel/http.hpp>
void web_routes(caramel::Application& app) {
    app.get("/users/:id", [](const caramel::Request& req) {
        return caramel::Response{req.param("id")};
    });
    app.get("/posts/:year/:slug", [](const caramel::Request& req) {
        return caramel::Response{req.param("year") + "/" + req.param("slug")};
    });
    app.get("/static", [](const caramel::Request&) {
        return caramel::Response{"static"};
    });
    app.get("/missing", [](const caramel::Request& req) {
        return caramel::Response{req.param("gone", "default-value")};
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
                assert get("/static") == (200, "static")
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(0.02)
        # Single path param
        assert get("/users/42") == (200, "42"), "single param"
        assert get("/users/hello-world") == (200, "hello-world"), "param with dash"
        # Multiple path params
        assert get("/posts/2026/my-post") == (200, "2026/my-post"), "multi param"
        # Static route still works alongside param routes
        assert get("/static") == (200, "static"), "static route unaffected"
        # Param default via handler
        assert get("/missing") == (200, "default-value"), "default param"
        # Non-matching path → 404
        assert get("/users") == (404, "Not Found"), "missing segment is 404"
    finally:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
            raise
    assert process.returncode == 0
    print("http_params: all tests passed")
