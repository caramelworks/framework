#!/usr/bin/env python3
"""HTTP throughput and latency benchmark for a generated Caramel application.

Measures:
  - Cold start time (framework build skipped; app build + first request)
  - Requests per second (throughput) under concurrency 1, 10, 50
  - Latency percentiles (p50, p90, p99) reported by ab

Usage:
    python3 benchmarks/http_bench.py ./caramel [--requests N] [--json results.json]
"""
import argparse
import json
import os
import pathlib
import re
import socket
import subprocess
import sys
import tempfile
import time


CLI = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "./caramel").resolve()
ROOT = pathlib.Path(__file__).resolve().parent.parent  # framework root


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_ready(port: int, timeout: float = 15.0) -> float:
    """Wait for the server to accept connections; return startup time in seconds."""
    deadline = time.monotonic() + timeout
    import urllib.request, urllib.error
    while True:
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1):
                return 0.0  # already up
        except urllib.error.HTTPError:
            return 0.0  # HTTP error means it's up
        except OSError:
            if time.monotonic() > deadline:
                raise RuntimeError(f"Server did not start within {timeout}s")
            time.sleep(0.05)


def parse_ab_output(text: str) -> dict:
    """Extract key metrics from ab's text output."""
    result = {}
    patterns = {
        "requests_per_second": r"Requests per second:\s+([\d.]+)",
        "time_per_request_mean": r"Time per request:\s+([\d.]+)\s+\[ms\] \(mean\)",
        "transfer_rate_kbps": r"Transfer rate:\s+([\d.]+)",
        "failed_requests": r"Failed requests:\s+(\d+)",
    }
    for key, pat in patterns.items():
        m = re.search(pat, text)
        if m:
            result[key] = float(m.group(1))

    # Percentile table: "50%   X" etc
    for pct in (50, 66, 75, 80, 90, 95, 98, 99, 100):
        m = re.search(rf"^\s*{pct}%\s+(\d+)", text, re.MULTILINE)
        if m:
            result[f"p{pct}_ms"] = float(m.group(1))

    return result


def run_ab(url: str, requests: int = 500, concurrency: int = 10) -> dict:
    """Run apache bench; return parsed metrics dict."""
    result = subprocess.run(
        ["ab", "-n", str(requests), "-c", str(concurrency), url],
        capture_output=True, text=True, timeout=120
    )
    if result.returncode != 0 and "apr_socket_recv: Connection reset by peer" not in result.stderr:
        sys.stderr.write(result.stderr)
    return parse_ab_output(result.stdout + result.stderr)


def benchmark_app(app_dir: pathlib.Path, requests: int) -> dict:
    """Build the app, start it, run ab at multiple concurrency levels."""
    # Build
    build_dir = app_dir / "build"
    t0 = time.monotonic()
    subprocess.run(
        ["cmake", "-S", str(app_dir), "-B", str(build_dir),
         "-DCMAKE_BUILD_TYPE=Release"],
        check=True, capture_output=True
    )
    subprocess.run(
        ["cmake", "--build", str(build_dir), "--parallel", "4"],
        check=True, capture_output=True
    )
    build_time = time.monotonic() - t0

    binary = build_dir / "caramel-app"
    port = free_port()
    proc = subprocess.Popen(
        [str(binary), "--port", str(port)],
        cwd=str(app_dir),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        t_start = time.monotonic()
        wait_ready(port)
        startup_ms = (time.monotonic() - t_start) * 1000

        url = f"http://127.0.0.1:{port}/"

        metrics = {
            "build_time_s": round(build_time, 2),
            "startup_ms": round(startup_ms, 1),
            "concurrency_levels": {},
        }

        for c in (1, 10, 50):
            m = run_ab(url, requests=requests, concurrency=c)
            metrics["concurrency_levels"][str(c)] = m
            rps = m.get("requests_per_second", 0)
            p99 = m.get("p99_ms", 0)
            print(f"  c={c:3d}: {rps:8.1f} req/s   p99={p99:.0f}ms")

        return metrics
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def main():
    parser = argparse.ArgumentParser(description="Caramel HTTP benchmark")
    parser.add_argument("cli", nargs="?", default=str(CLI), help="Path to caramel CLI")
    parser.add_argument("--requests", type=int, default=500,
                        help="Number of requests per concurrency level (default 500)")
    parser.add_argument("--json", default=None, help="Write JSON results to this file")
    args = parser.parse_args()

    cli = pathlib.Path(args.cli).resolve()
    if not cli.exists():
        sys.exit(f"CLI not found: {cli}")

    with tempfile.TemporaryDirectory(prefix="caramel-bench-") as tmpdir:
        app_dir = pathlib.Path(tmpdir) / "bench_app"
        print(f"Creating app at {app_dir} ...")
        subprocess.run([str(cli), "new", str(app_dir)], check=True, capture_output=True)

        print(f"Building and benchmarking (requests={args.requests} per level) ...")
        metrics = benchmark_app(app_dir, requests=args.requests)

    # Summary
    c1 = metrics["concurrency_levels"].get("1", {})
    c10 = metrics["concurrency_levels"].get("10", {})
    c50 = metrics["concurrency_levels"].get("50", {})

    summary = {
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "platform": sys.platform,
        "build_time_s": metrics["build_time_s"],
        "startup_ms": metrics["startup_ms"],
        "throughput": {
            "c1_req_s":  round(c1.get("requests_per_second", 0), 1),
            "c10_req_s": round(c10.get("requests_per_second", 0), 1),
            "c50_req_s": round(c50.get("requests_per_second", 0), 1),
        },
        "latency_ms": {
            "c1_p50":  c1.get("p50_ms", 0),
            "c1_p99":  c1.get("p99_ms", 0),
            "c10_p50": c10.get("p50_ms", 0),
            "c10_p99": c10.get("p99_ms", 0),
            "c50_p50": c50.get("p50_ms", 0),
            "c50_p99": c50.get("p99_ms", 0),
        },
        "details": metrics,
    }

    print("\n=== Caramel HTTP Benchmark Summary ===")
    print(f"Build time:     {summary['build_time_s']:.2f} s")
    print(f"Startup time:   {summary['startup_ms']:.1f} ms")
    print(f"Throughput c=1:  {summary['throughput']['c1_req_s']:.0f} req/s")
    print(f"Throughput c=10: {summary['throughput']['c10_req_s']:.0f} req/s")
    print(f"Throughput c=50: {summary['throughput']['c50_req_s']:.0f} req/s")
    print(f"Latency  c=1   p50={summary['latency_ms']['c1_p50']:.0f}ms p99={summary['latency_ms']['c1_p99']:.0f}ms")
    print(f"Latency  c=10  p50={summary['latency_ms']['c10_p50']:.0f}ms p99={summary['latency_ms']['c10_p99']:.0f}ms")
    print(f"Latency  c=50  p50={summary['latency_ms']['c50_p50']:.0f}ms p99={summary['latency_ms']['c50_p99']:.0f}ms")

    output_file = args.json or str(ROOT / "benchmarks" / "http-bench-latest.json")
    with open(output_file, "w") as f:
        json.dump(summary, f, indent=2)
    print(f"\nResults written to {output_file}")


if __name__ == "__main__":
    main()
