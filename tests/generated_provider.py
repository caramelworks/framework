"""Provider generator safety, explicit bootstrap registration and runnable HTTP route."""
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

cli = pathlib.Path(sys.argv[1]).resolve()
fixtures = pathlib.Path(__file__).resolve().parents[1] / "build/test-fixtures"
fixtures.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="provider ", dir=fixtures) as directory:
    base = pathlib.Path(directory)
    app = base / "blog"
    subprocess.run([cli, "new", app], check=True, timeout=10)
    command = [cli, "--app", app, "make:provider"]
    result = subprocess.run([*command, "AuditProvider"], text=True, capture_output=True, timeout=10)
    assert result.returncode == 0 and "bootstrap/providers.cpp" in result.stdout, result
    provider = app / "app/Providers/AuditProvider.hpp"
    original = provider.read_text()
    assert subprocess.run([*command, "AuditProvider"], capture_output=True, timeout=10).returncode != 0
    assert provider.read_text() == original
    for name in ("../Escape", "/Escape", "class", "Bad-Name", "Bad__Name"):
        assert subprocess.run([*command, name], capture_output=True, timeout=10).returncode != 0, name
    # An existing output symlink must not be overwritten or followed.
    target = base / "keep.txt"
    target.write_text("keep")
    (app / "app/Providers/LinkProvider.hpp").symlink_to(target)
    assert subprocess.run([*command, "LinkProvider"], capture_output=True, timeout=10).returncode != 0
    assert target.read_text() == "keep"
    # Reject an app/Providers symlink that redirects generation outside the application.
    other = base / "other"
    subprocess.run([cli, "new", other], check=True, timeout=10)
    providers = other / "app/Providers"
    (providers / "AppServiceProvider.hpp").unlink()
    providers.rmdir()
    providers.symlink_to(base, target_is_directory=True)
    assert subprocess.run([cli, "--app", other, "make:provider", "OutsideProvider"], capture_output=True, timeout=10).returncode != 0
    assert not (base / "OutsideProvider.hpp").exists()
    provider.write_text(original.replace("// Boot after every provider has registered.",
        'app.get("/audit", [](const auto&) { return caramel::Response{"audit ready"}; });'))
    bootstrap = app / "bootstrap/providers.cpp"
    bootstrap.write_text('#include "app/Providers/AuditProvider.hpp"\n' + bootstrap.read_text().replace(
        'app.provider<AppServiceProvider>();', 'app.provider<AppServiceProvider>();\n    app.provider<AuditProvider>();'))
    listed = subprocess.check_output([cli, "--app", app, "route:list"], text=True, timeout=60)
    assert "GET  /audit" in listed, listed
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    process = subprocess.Popen([app / "build/caramel-app", "--port", str(port)], cwd=app)
    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                with urllib.request.urlopen(f"http://127.0.0.1:{port}/audit", timeout=1) as response:
                    assert response.read() == b"audit ready"
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(0.02)
    finally:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
            raise
    assert process.returncode == 0
