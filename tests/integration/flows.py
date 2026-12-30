#!/usr/bin/env python3
"""The flows as a reader sees them: audio at 59.94, flash and beep on the same sample, a flow or the
whole domain removed from outside. Then what the web API must refuse."""

import json
import os
import signal
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("PLAYER_BUILD_DIR", ROOT / "build"))
WEB = 18430
NMOS = 18431


def http(method, path, body=None, raw=None):
    data = raw if raw is not None else (None if body is None else json.dumps(body).encode())
    req = urllib.request.Request(f"http://127.0.0.1:{WEB}{path}", data=data, method=method)
    try:
        with urllib.request.urlopen(req, timeout=10) as res:
            code, answer = res.status, res.read()
    except urllib.error.HTTPError as ex:
        code, answer = ex.code, ex.read()
    try:
        return code, json.loads(answer)
    except ValueError:
        return code, answer


def wait(what, check, timeout=10):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            if check():
                return
        except (OSError, ValueError):
            pass
        time.sleep(0.05)
    raise SystemExit(f"timeout: {what}")


def remove(directory):
    for entry in directory.iterdir():
        remove(entry) if entry.is_dir() else entry.unlink()
    directory.rmdir()


failures = []


def expect(ok, text):
    print("ok  " if ok else "FAIL", text)
    if not ok:
        failures.append(text)


def files(domain):
    """The flows of the domain with their inodes: the same files, not only the same names."""
    paths = [domain / "domain_def.json", *domain.glob("*.mxl-flow/data")]
    return {str(p.relative_to(domain)): p.stat().st_ino for p in paths if p.exists()}


def main():
    domain = Path(f"/dev/shm/mtp-flows-{os.getpid()}")
    work = Path(f"/tmp/mtp-flows-{os.getpid()}")
    (work / "lib").mkdir(parents=True)
    env = os.environ.copy()
    env.update(
        {
            "PLAYER_FORMAT": "720p59.94",
            "PLAYER_OUTPUTS": "1",
            "PLAYER_AUDIO_CHANNELS": "2",
            "PLAYER_LIBRARY_DIR": str(work / "lib"),
            "CONFIG_DIR": str(work),
            "PLAYER_FONT_DIR": str(ROOT / "assets" / "fonts"),
            "PLAYER_WEB_ROOT": str(ROOT / "web" / "dist"),
            "MXL_OUTPUT_DOMAIN_DIR": str(domain),
            "MXL_CLEANUP_ON_EXIT": "true",
            "MXL_HISTORY_DURATION_NS": "1000000000",
            "NMOS_SEED": "flows-player",
            "WEB_PORT": str(WEB),
            "NMOS_PORT": str(NMOS),
        }
    )
    log = open(work / "player.log", "w")
    proc = subprocess.Popen([str(BUILD / "mxl-test-player")], env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        wait("start", lambda: http("GET", "/livez")[0] == 200)

        # Taken at two moments that are no whole second apart: the flash must not count from the take.
        for i in range(2):
            http("PUT", "/api/v1/outputs/0/source", {"pattern": "av_sync", "audio": "sync_beep"})
            time.sleep(1.37)
            out = http("GET", "/api/v1/outputs/0")[1]
            ran = subprocess.run(
                [str(BUILD / "player_av_sync"), str(domain), out["video_flow_id"], out["audio_flow_id"], "200"],
                capture_output=True, text=True, timeout=30,
            )
            offsets = [int(line.split()[1]) for line in ran.stdout.splitlines()]
            # The first sample of the beep is 0 (a sine), and a 59.94 frame may start between two samples.
            expect(ran.returncode == 0 and len(offsets) >= 2 and all(0 <= o <= 2 for o in offsets),
                   f"take {i}: beep starts with the flash, samples off: {offsets} (exit {ran.returncode})")
        refused = http("GET", "/api/v1/outputs/0")[1]["underruns"]
        expect(refused < 10, f"every audio block of 59.94 is written: {refused} underruns")

        flows = {k: out[k] for k in ("video_flow_id", "audio_flow_id", "data_flow_id")}
        domain_id = json.loads((domain / "domain_def.json").read_text())["id"]
        for name, flow in flows.items():
            remove(domain / f"{flow}.mxl-flow")
            try:
                wait(name, (domain / f"{flow}.mxl-flow" / "data").exists, 3)
                expect(True, f"{name} removed: created again")
            except SystemExit:
                expect(False, f"{name} removed: created again")
        remove(domain)
        try:
            wait("domain", lambda: all((domain / f"{f}.mxl-flow" / "data").exists() for f in flows.values()), 3)
            expect(json.loads((domain / "domain_def.json").read_text())["id"] == domain_id and (domain / "options.json").exists(),
                   "domain removed: created again with its id and options")
        except SystemExit:
            expect(False, "domain removed: created again")

        # A second player with the same settings (a rolling update) must leave the domain alone.
        running = files(domain)
        for what, ports, code in (("stopped", {"WEB_PORT": str(WEB + 2), "NMOS_PORT": str(NMOS + 2)}, 143), ("port in use", {}, 75)):
            (work / "second").mkdir(exist_ok=True)
            second = subprocess.Popen([str(BUILD / "mxl-test-player")], env={**env, **ports, "CONFIG_DIR": str(work / "second"),
                                      "PLAYER_LIBRARY_DIR": str(work / "second")}, stdout=log, stderr=subprocess.STDOUT)
            if ports:
                wait("second player", lambda: socket.create_connection(("127.0.0.1", WEB + 2), 1).close() is None)
                time.sleep(0.5)
                second.send_signal(signal.SIGTERM)
            ended = second.wait(timeout=15)
            expect(ended == code and files(domain) == running, f"second player, {what}: exit {ended}, the domain stays")

        before = http("GET", "/api/v1/outputs/0")[1]["audio_channels"]
        for channels in (0, 1000):
            code = http("PATCH", "/api/v1/outputs/0", {"label": "changed", "audio_channels": channels})[0]
            after = http("GET", "/api/v1/outputs/0")[1]
            expect(code == 400 and after["audio_channels"] == before and after["label"] != "changed", f"{channels} audio channels refused: {code}")

        for name in (str(work / "outside"), "../../../outside"):
            code, meta = http("POST", "/api/v1/uploads", {"name": name, "size": 4})
            http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=b"test")
            http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})
            expect(not (work / "outside").exists() and [i["name"] for i in http("GET", "/api/v1/library")[1]][-1:] == ["outside"],
                   f"upload named {name} stays in the library")
        expect(http("POST", "/api/v1/uploads", {"name": "..", "size": 4})[0] == 400, "upload without a file name refused")
        expect(http("POST", "/api/v1/uploads", {"name": "x" * 201, "size": 4})[0] == 400, "upload with a very long name refused")
        code, meta = http("POST", "/api/v1/uploads", {"name": "chunk-0", "size": 4})
        http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=b"test")
        code = http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})[0]
        expect(code == 201, f"upload named like a chunk: {code}")

        # A playlist names other files: they must not become a clip.
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=s=320x180:r=25:d=1", "-c:v", "mpeg2video",
                        str(work / "secret.ts")], check=True)
        playlist = f"#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXTINF:1.0,\n{work}/secret.ts\n#EXT-X-ENDLIST\n".encode()
        for name, content, wanted in (("list.m3u8", playlist, "failed"), ("clip.ts", (work / "secret.ts").read_bytes(), "ready")):
            code, meta = http("POST", "/api/v1/uploads", {"name": name, "size": len(content)})
            http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=content)
            item = http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})[1]["id"]
            state = lambda: http("GET", f"/api/v1/library/{item}")[1]["conversions"].get("720p59.94", {}).get("status")
            wait(name, lambda: state() in ("ready", "failed"), 30)
            expect(state() == wanted, f"upload of {name}: conversion {state()}")

        deep = b"[" * 100000 + b"]" * 100000
        for path in ("/api/v1/presets", "/api/v1/playlists", "/api/v1/config/import"):
            code = http("POST", path, raw=b'{"name":"deep","state":{"presets":[' + deep + b']},"items":' + deep + b"}")[0]
            expect(code == 400 and proc.poll() is None, f"deep JSON to {path} refused: {code}")

        code, meta = http("POST", "/api/v1/uploads", {"name": "short.bin", "size": 4})
        code = http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=b"12345")[0]
        expect(code == 413, f"more bytes than announced refused: {code}")
        http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=b"123")
        code = http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})[0]
        expect(code == 400, f"incomplete upload refused: {code}")

        with socket.create_connection(("127.0.0.1", WEB)) as s:  # urllib would shorten the path
            s.sendall(b"GET //etc/passwd HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
            answer = b""
            while chunk := s.recv(65536):
                answer += chunk
        expect(b"root:" not in answer, "a file outside the web UI is not served")

        proc.send_signal(signal.SIGTERM)
        expect(proc.wait(timeout=12) == 143 and not domain.exists(), "clean stop removes the own domain")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=5)
    if failures:
        raise SystemExit(f"{len(failures)} failed")
    print("flows ok")


if __name__ == "__main__":
    main()
