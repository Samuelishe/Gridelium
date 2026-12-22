"""Проверки докачки bootstrap на локальном HTTP-сервере."""

import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading


CONTENT = bytes(range(256)) * 4096
PREFIX = 256 * 1024
SHA512 = hashlib.sha512(CONTENT).hexdigest()
CACHE_SCRIPT = Path(__file__).resolve().with_name("package-cache.ps1")


class TestHandler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        requested_range = self.headers.get("Range")
        self.server.requests.append((self.path, requested_range))
        if self.path == "/resume" and not requested_range:
            self.send_response(200)
            self.send_header("Content-Length", str(len(CONTENT)))
            self.end_headers()
            self.wfile.write(CONTENT[:PREFIX])
            self.wfile.flush()
            self.connection.shutdown(socket.SHUT_WR)
            return
        if requested_range and self.path in {"/resume", "/stale"}:
            start = int(requested_range.removeprefix("bytes=").removesuffix("-"))
            if start >= len(CONTENT):
                self.send_error(416)
                return
            content = CONTENT[start:]
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{len(CONTENT) - 1}/{len(CONTENT)}")
        else:
            content = b"damaged" if self.path == "/invalid" else CONTENT
            self.send_response(200)
        self.send_header("Content-Length", str(len(content)))
        self.end_headers()
        try:
            self.wfile.write(content)
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            # curl закрывает соединение, если сервер проигнорировал Range.
            pass


def fetch(server, directory, scenario, offline=False, success=True):
    environment = dict(os.environ)
    environment["GRIDELIUM_TEST_CACHE_SCRIPT"] = str(CACHE_SCRIPT)
    environment["GRIDELIUM_TEST_CACHE_DIR"] = str(directory)
    environment["GRIDELIUM_TEST_CACHE_URL"] = f"http://127.0.0.1:{server.server_port}/{scenario}"
    command = (
        "$ErrorActionPreference = 'Stop'; "
        ". $env:GRIDELIUM_TEST_CACHE_SCRIPT; "
        "Get-VerifiedPackage -Directory $env:GRIDELIUM_TEST_CACHE_DIR -Name package.bin "
        f"-Purpose 'bootstrap fixture' -Url $env:GRIDELIUM_TEST_CACHE_URL -Sha512 '{SHA512}'"
    )
    if offline:
        command += " -Offline"
    result = subprocess.run(["pwsh", "-NoProfile", "-Command", command], env=environment, timeout=30)
    if (result.returncode == 0) != success:
        raise AssertionError(f"{scenario}: unexpected exit code {result.returncode}")


def run():
    with ThreadingHTTPServer(("127.0.0.1", 0), TestHandler) as server, tempfile.TemporaryDirectory() as root:
        server.requests = []
        worker = threading.Thread(target=server.serve_forever)
        worker.start()
        try:
            cases = (
                ("resume", None, [None, f"bytes={PREFIX}-"]),
                ("ignore", CONTENT[:PREFIX], [f"bytes={PREFIX}-", None]),
                ("stale", CONTENT + b"suffix", [f"bytes={len(CONTENT) + 6}-", None]),
            )
            for name, prefix, expected in cases:
                directory = Path(root, name)
                directory.mkdir()
                partial = directory / "package.bin.partial"
                final = directory / "package.bin"
                if prefix:
                    partial.write_bytes(prefix)
                fetch(server, directory, name)
                assert final.read_bytes() == CONTENT and not partial.exists()
                before = len(server.requests)
                fetch(server, directory, name, offline=True)
                assert len(server.requests) == before
                assert [region for path, region in server.requests if path == f"/{name}"] == expected

            directory = Path(root, "invalid")
            directory.mkdir()
            fetch(server, directory, "invalid", success=False)
            fetch(server, directory, "invalid", offline=True, success=False)
            assert not (directory / "package.bin").exists()

            directory = Path(root, "completed-partial")
            directory.mkdir()
            partial = directory / "package.bin.partial"
            partial.write_bytes(CONTENT)
            before = len(server.requests)
            fetch(server, directory, "completed-partial", offline=True)
            assert (directory / "package.bin").read_bytes() == CONTENT and not partial.exists()
            assert len(server.requests) == before
        finally:
            server.shutdown()
            worker.join()
    print("Package cache checks passed.")


if __name__ == "__main__":
    run()
