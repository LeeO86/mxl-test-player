#!/usr/bin/env python3
"""A web UI that never reads its WebSocket must not hold up anything else.

One client opens /api/v1/events with a small receive buffer and never reads; a second UI reads.
For 30 s /livez and /metrics answer within 100 ms, the second UI keeps getting its ticks (10 a
second), and a UI opened meanwhile connects and gets ticks too. Before 1.3.4 the ticks were sent
with blocking writes while the list of UIs was locked: one stuck browser stopped the ticks of all
UIs and new UIs could not connect.
"""

import os
import socket
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BIN = Path(os.environ.get("PLAYER_BIN", ROOT / "build" / "mxl-test-player"))
WEB = 18240
NMOS = 18292
SECONDS = int(os.environ.get("SLOW_UI_SECONDS", "30"))


def events_client(small_buffer):
    s = socket.socket()
    if small_buffer:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    s.connect(("127.0.0.1", WEB))
    s.sendall(
        b"GET /api/v1/events HTTP/1.1\r\nHost: t\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n"
    )
    got = b""
    while b"\r\n\r\n" not in got:
        chunk = s.recv(512)
        if not chunk:
            raise RuntimeError("no upgrade answer")
        got += chunk
    if not got.startswith(b"HTTP/1.1 101"):
        raise RuntimeError(f"upgrade refused: {got[:40]!r}")
    return s, got.split(b"\r\n\r\n", 1)[1]


def frames(buf):
    """Counts complete server text frames in buf; returns (count, rest)."""
    count = 0
    while len(buf) >= 2:
        n = buf[1] & 0x7F
        head = 2
        if n == 126:
            if len(buf) < 4:
                break
            n = int.from_bytes(buf[2:4], "big")
            head = 4
        elif n == 127:
            if len(buf) < 10:
                break
            n = int.from_bytes(buf[2:10], "big")
            head = 10
        if len(buf) < head + n:
            break
        buf = buf[head + n:]
        count += 1
    return count, buf


def timed_get(path):
    started = time.monotonic()
    with urllib.request.urlopen(f"http://127.0.0.1:{WEB}{path}", timeout=1) as res:
        res.read()
        status = res.status
    return status, time.monotonic() - started


def main():
    work = Path(f"/dev/shm/mtp-slowui-{os.getpid()}")
    lib = Path(f"/tmp/mtp-slowui-lib-{os.getpid()}")
    cfg = Path(f"/tmp/mtp-slowui-cfg-{os.getpid()}")
    lib.mkdir(parents=True, exist_ok=True)
    cfg.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env.update(
        {
            "PLAYER_FORMAT": "720p25",
            "PLAYER_OUTPUTS": "1",
            "PLAYER_AUDIO_CHANNELS": "2",
            "PLAYER_LIBRARY_DIR": str(lib),
            "CONFIG_DIR": str(cfg),
            "MXL_DOMAIN_SCAN_PATH": "/dev/shm",
            "MXL_OUTPUT_DOMAIN_DIR": str(work),
            "MXL_CLEANUP_ON_EXIT": "true",
            "SHUTDOWN_TIMEOUT_S": "8",
            "NMOS_SEED": "slow-ui-player",
            "NMOS_HOST_ADDRESS": "10.9.8.7",
            "NMOS_DNS_SD": "false",
            "NMOS_PORT": str(NMOS),
            "WEB_PORT": str(WEB),
        }
    )
    proc = subprocess.Popen([str(BIN)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    stuck = reader = late = None
    try:
        deadline = time.time() + 20
        while True:
            try:
                if timed_get("/livez")[0] == 200:
                    break
            except OSError:
                pass
            if time.time() > deadline:
                raise RuntimeError("player did not start")
            time.sleep(0.2)
        stuck, _ = events_client(small_buffer=True)  # never read from here on
        reader, buf = events_client(small_buffer=False)
        reader.settimeout(0.05)
        ticks = 0
        worst = 0.0
        late_ticks = 0
        end = time.monotonic() + SECONDS
        while time.monotonic() < end:
            for path in ("/livez", "/metrics"):
                status, took = timed_get(path)
                if status != 200:
                    raise RuntimeError(f"{path} answered {status}")
                worst = max(worst, took)
            try:
                chunk = reader.recv(65536)
                if not chunk:
                    raise RuntimeError("the reading UI was disconnected")
                n, buf = frames(buf + chunk)
                ticks += n
            except socket.timeout:
                pass
            if late is None and time.monotonic() > end - SECONDS / 2:
                late, late_buf = events_client(small_buffer=False)
                late.settimeout(2)
                n, _ = frames(late_buf + late.recv(65536))
                late_ticks += n
        print(f"worst /livez or /metrics {worst * 1000:.1f} ms, ticks to the reading UI {ticks}, late UI ok {late_ticks > 0}")
        if worst > 0.1:
            raise RuntimeError(f"a request took {worst * 1000:.1f} ms (limit 100 ms)")
        if ticks < SECONDS * 5:
            raise RuntimeError(f"only {ticks} ticks in {SECONDS} s (about 10 a second expected)")
        if late_ticks == 0:
            raise RuntimeError("a UI opened during the test got no tick")
        print("PASS slow_ui")
        return 0
    finally:
        for s in (stuck, reader, late):
            if s is not None:
                s.close()
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
        subprocess.call(["rm", "-rf", str(work), str(lib), str(cfg)])


if __name__ == "__main__":
    sys.exit(main())
