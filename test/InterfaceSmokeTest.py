"""Exercise the built CLI with a local Nix fixture and no external network."""

import fcntl
import http.client
import os
from pathlib import Path
import selectors
import signal
import socket
import struct
import subprocess
import sys
import termios
import time
from tempfile import TemporaryDirectory
from urllib.parse import urlsplit


def check_cli(run):
    for args in [
        ["--web", "--dot"], ["--web", "--html"], ["--dot", "--html"],
        ["--port", "0"], ["--web", "--port", "65536"],
        ["--web", "--port=-1"], ["--web", "--port=80x"],
    ]:
        result = run(*args)
        assert result.returncode != 0 and "Error:" in result.stderr, args
    result = run("--html", "demo")
    assert result.returncode == 0 and result.stderr == "", result.stderr
    assert result.stdout.startswith("<!doctype html>")
    assert "/nix/store/abc-demo" in result.stdout and "<script src=" not in result.stdout


def check_tui(command, env):
    master, slave = os.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 20, 80, 0, 0))
    env.update(TERM="xterm-256color", NO_COLOR="1", LINES="20", COLUMNS="80")
    child = subprocess.Popen(
        [command, "demo"], stdin=slave, stdout=slave, env=env
    )
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(master, selectors.EVENT_READ)

            def expect(marker, keys=b""):
                if keys:
                    os.write(master, keys)
                deadline = time.monotonic() + 4
                output = b""
                while marker not in output:
                    remaining = deadline - time.monotonic()
                    assert remaining > 0 and selector.select(remaining), (marker, output[-256:])
                    output += os.read(master, 8192)

            expect(b"Dependencies")
            expect(b"Current", b"l")
            expect(b"Auto", b"v")
            expect(b"Path details", b"i")
            expect(b"Search", b"q/")
            expect(b"No matches", b"zzz")
            expect(b"Why depends", b"\x1bw")
            expect(b"Summary", b"v")
            os.write(master, b"qq")
            # Keep draining while the child exits: endwin() still writes the
            # terminal restore sequence, and on macOS a PTY whose master is not
            # being read blocks the writer, so wait() alone would deadlock.
            deadline = time.monotonic() + 4
            while child.poll() is None:
                remaining = deadline - time.monotonic()
                assert remaining > 0, "TUI did not exit after 'qq'"
                if selector.select(remaining):
                    os.read(master, 8192)
            assert child.returncode == 0
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        os.close(master)
        os.close(slave)


def check_server(command, env, run):
    # Restricted builders may forbid even loopback sockets.
    try:
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
    except PermissionError:
        sys.exit(77)
    server = subprocess.Popen(
        [command, "--web", "--port=0", "demo"], text=True, stdout=subprocess.PIPE, env=env
    )
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(server.stdout, selectors.EVENT_READ)
            assert selector.select(8), "No startup URL"
        address = urlsplit(server.stdout.readline().strip())
        assert address.hostname == "127.0.0.1" and address.port

        def get(path, status=200, method="GET", headers=None):
            client = http.client.HTTPConnection(address.hostname, address.port, timeout=3)
            try:
                client.request(method, path, headers=headers or {})
                response = client.getresponse()
                assert response.status == status, (path, response.status)
                assert response.getheader("Cache-Control") == "no-store"
                assert response.getheader("Access-Control-Allow-Origin") is None
                return response.read()
            finally:
                client.close()

        assert b"/nix/store/abc-demo" in get("/")
        assert b"querySelector" in get("/app.js")
        assert b":root" in get("/style.css")
        assert get("/", method="HEAD") == b""
        get("/missing", 404)
        get("/", 405, "POST")
        get("/", 403, headers={"Host": "unrelated.invalid"})
        assert run("--web", "--port", str(address.port), "demo").returncode != 0
    finally:
        server.send_signal(signal.SIGINT)
        try:
            server.wait(timeout=5)
        finally:
            if server.poll() is None:
                server.kill()
                server.wait()
    assert server.returncode == 0


if __name__ == "__main__":
    binary = str(Path(sys.argv[1]).resolve())
    with TemporaryDirectory() as tmp:
        env = dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"])
        env.pop("NIX_TREE_TIMING", None)
        for prog, source in [
            ("nix-instantiate", """print('"/nix/store"')"""),
            ("nix", """import json, sys
if '--version' in sys.argv:
    print('nix (Nix) 2.30.0')
else:
    child = "/nix/store/def-libdemo"
    paths = {"/nix/store/abc-demo": {"narSize": 42, "references": [child]}}
    if "--recursive" in sys.argv:
        paths[child] = {"narSize": 2000, "references": []}
    print(json.dumps(paths))
"""),
        ]:
            cmd = Path(tmp, prog)
            cmd.write_text("#!" + sys.executable + "\n" + source)
            cmd.chmod(0o700)

        def run(*args):
            return subprocess.run([binary, *args], env=env, text=True, capture_output=True, timeout=5)

        if sys.argv[2] == "web-cli":
            check_cli(run)
        elif sys.argv[2] == "tui":
            check_tui(binary, env)
        else:
            check_server(binary, env, run)
