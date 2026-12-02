"""Install-independent generated application smoke test, real HTTP, isolated fixture."""
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

cli = pathlib.Path(sys.argv[1]).resolve()
fixture_root = pathlib.Path(__file__).resolve().parents[1] / "build/test-fixtures"
fixture_root.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="caramel app ", dir=fixture_root) as root:
    app = pathlib.Path(root) / "hello space"
    subprocess.run([cli, "new", app], check=True)
    assert subprocess.run([cli, "new", app], capture_output=True).returncode != 0
    assert subprocess.run([cli, "missing"], capture_output=True).returncode != 0
    for name in ("app", "bootstrap", "config", "routes", "database", "resources", "public", "storage", "tests"):
        assert (app / name).is_dir(), name
    subprocess.run(["cmake", "-S", app, "-B", app / "build", "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run(["cmake", "--build", app / "build", "--parallel", "2"], check=True)
    binary = app / "build/caramel-app"
    assert "GET" in subprocess.check_output([binary, "route:list"], text=True)
    assert "GET" in subprocess.check_output([cli, "--app", app, "route:list"], text=True, timeout=30)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    proc = subprocess.Popen([binary, "--port", str(port)], cwd=app)
    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1) as response:
                    body = response.read()
                    assert b"Caramel" in body and b"Framework" in body
                    assert "text/html" in response.headers["Content-Type"]
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        with urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{port}/", method="HEAD")) as response:
            assert response.read() == b""
        try:
            urllib.request.urlopen(f"http://127.0.0.1:{port}/missing")
            raise AssertionError("Expected 404")
        except urllib.error.HTTPError as error:
            assert error.code == 404
    finally:
        proc.terminate()
        proc.wait(timeout=10)
    assert proc.returncode == 0
