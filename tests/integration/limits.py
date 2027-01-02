#!/usr/bin/env python3
"""Requests of other sites, body sizes, uploads and list changes at the same time, files of others in the domain."""

import json
import os
import signal
import subprocess
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BIN = Path(os.environ.get("PLAYER_BUILD_DIR", ROOT / "build")) / "mxl-test-player"
WEB = 18540
NMOS = 18541
OTHER = {"Origin": "http://other.example"}
failures = []


def expect(ok, text):
    print("ok  " if ok else "FAIL", text)
    if not ok:
        failures.append(text)


def http(method, path, body=None, headers=None, port=WEB):
    data = body if isinstance(body, bytes) else None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=data, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=60) as res:
            code, answer, got = res.status, res.read(), res.headers
    except urllib.error.HTTPError as ex:
        code, answer, got = ex.code, ex.read(), ex.headers
    except OSError as ex:  # refused before the whole body was sent
        return 0, str(ex), {}
    try:
        return code, json.loads(answer), got
    except ValueError:
        return code, answer.decode(errors="replace"), got


def start(env):
    proc = subprocess.Popen([str(BIN)], env=env)
    for _ in range(200):
        if http("GET", "/readyz")[0] == 200:
            return proc
        time.sleep(0.1)
    raise SystemExit("not ready")


def stop(proc):
    proc.send_signal(signal.SIGTERM)
    return proc.wait(timeout=20)


def other_sites():
    before = http("GET", "/api/v1/presets")[1]
    for origin in ("http://other.example", "null"):
        codes = [http(m, p, {"name": "x"}, {"Origin": origin, "Content-Type": "text/plain"})[0]
                 for m, p in (("POST", "/api/v1/presets"), ("PATCH", "/api/v1/outputs/0"), ("DELETE", "/api/v1/presets/x"))]
        expect(codes == [403] * 3, f"writes with Origin {origin}: {codes}")
    expect(http("GET", "/api/v1/presets")[1] == before, "nothing changed")
    cors = [p for p in ("/api/v1/outputs", "/api/v1/config/export", "/metrics", "/") if http("GET", p, headers=OTHER)[2].get("Access-Control-Allow-Origin")]
    expect(not cors, f"no CORS on WEB_PORT {cors}")
    expect(http("GET", "/x-nmos/node/v1.3/self", headers=OTHER, port=NMOS)[2].get("Access-Control-Allow-Origin") == "*", "CORS on NMOS_PORT")
    code = http("PATCH", "/api/v1/outputs/0", {"loop": True}, {"Origin": f"http://127.0.0.1:{WEB}"})[0]
    expect(code == 200, f"a write of the own page: {code}")


def uploads(lib):
    # 12 files at once with one name, in chunks of 8 MiB as the web UI sends them.
    def upload(i):
        content = bytes([i]) * (20 << 20)
        code, meta, _ = http("POST", "/api/v1/uploads", {"name": "clip.bin", "size": len(content)})
        size = meta["chunk_size"]
        codes = [http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/{n}", content[off:off + size])[0] for n, off in enumerate(range(0, len(content), size))]
        return meta["id"], codes

    with ThreadPoolExecutor(12) as pool:
        done = list(pool.map(upload, range(1, 13)))
    expect(len({i for i, _ in done}) == 12, f"12 uploads with one name have {len({i for i, _ in done})} ids")
    expect(all(codes == [200] * 3 for _, codes in done), "every chunk was taken")
    whole = [(lib / "_uploads" / ident / f"chunk-{n}").read_bytes() for ident, _ in done for n in range(3)]
    expect(all(len(set(c)) == 1 for c in whole) and sum(map(len, whole)) == 12 * (20 << 20), "every chunk has the bytes of its file")
    # An upload that ends does not give its id to the next one of that name.
    first, second = (http("POST", "/api/v1/uploads", {"name": "same.bin", "size": 1})[1]["id"] for _ in range(2))
    http("PUT", f"/api/v1/uploads/{first}/chunks/0", b"x")
    http("POST", f"/api/v1/uploads/{first}/complete", {})
    third = http("POST", "/api/v1/uploads", {"name": "same.bin", "size": 1})[1]["id"]
    expect(len({first, second, third}) == 3, "every upload has its own id")
    code = http("POST", "/api/v1/config/import", b" " * (1 << 20) + b"{}")[0]
    expect(code in (0, 413), f"a body above 1 MiB is refused: {code}")


def lists():
    """Presets and playlists changed by 8 clients at once: none is lost."""
    def change(i):
        codes = []
        for n in range(40):
            for kind in ("presets", "playlists"):
                codes.append(http("POST", f"/api/v1/{kind}", {"id": f"{i}-{n}", "name": "n" * 200})[0])
                http("GET", f"/api/v1/{kind}")
                if n % 2:
                    codes.append(http("DELETE", f"/api/v1/{kind}/{i}-{n}")[0])
        return codes

    with ThreadPoolExecutor(8) as pool:
        codes = [c for part in pool.map(change, range(8)) for c in part]
    expect(set(codes) == {200, 201}, f"answers {sorted(set(codes))}")
    wanted = {f"{i}-{n}" for i in range(8) for n in range(0, 40, 2)}
    for kind in ("presets", "playlists"):
        code, entries, _ = http("GET", f"/api/v1/{kind}")
        got = {e["id"] for e in entries if not e.get("builtin")} if code == 200 else set()
        expect(got == wanted, f"{kind}: {code}, {len(got)} of {len(wanted)}")


def main():
    work = Path(f"/tmp/mtp-limits-{os.getpid()}")
    lib = work / "lib"
    lib.mkdir(parents=True)
    domain = Path(f"/dev/shm/mtp-limits-{os.getpid()}")
    env = os.environ.copy()
    env.update({"PLAYER_FORMAT": "720p25", "PLAYER_OUTPUTS": "1", "PLAYER_AUDIO_CHANNELS": "2", "PLAYER_LIBRARY_DIR": str(lib),
                "CONFIG_DIR": str(work), "PLAYER_FONT_DIR": str(ROOT / "assets" / "fonts"), "MXL_OUTPUT_DOMAIN_DIR": str(domain),
                "MXL_CLEANUP_ON_EXIT": "true", "NMOS_SEED": "limits-player", "NMOS_HOST_ADDRESS": "10.9.8.7",
                "WEB_PORT": str(WEB), "NMOS_PORT": str(NMOS)})
    proc = start(env)
    try:
        other_sites()
        uploads(lib)
        lists()
        # A file that is not MXL's stays, and with it the directory. The next start works in it.
        keep = domain / "notes" / "keep.txt"
        keep.parent.mkdir()
        keep.touch()
        for _ in range(2):
            code = stop(proc)
            left = sorted(p.name for p in domain.iterdir()) if domain.exists() else None
            expect(code == 143 and left == ["notes"] and keep.exists(), f"stop {code}, left in the domain: {left}")
            proc = start(env)
        if keep.exists():
            keep.unlink()
            keep.parent.rmdir()
        stop(proc)
        expect(not domain.exists(), "domain removed when nothing else is in it")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=5)
    if failures:
        raise SystemExit(f"{len(failures)} failed")
    print("limits ok")


if __name__ == "__main__":
    main()
