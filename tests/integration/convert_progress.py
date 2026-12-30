#!/usr/bin/env python3
"""CPU integration: a running conversion reports its progress in /api/v1/jobs."""

import json
import os
import signal
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BIN = ROOT / "build" / "mxl-test-player"
BASE = os.environ.get("PLAYER_BASE", "http://127.0.0.1:18530")
PORT = int(BASE.rsplit(":", 1)[-1])


def http(method, path, body=None, raw=None, timeout=60):
    data = raw if raw is not None else (None if body is None else json.dumps(body).encode())
    headers = {"Content-Type": "application/json"} if body is not None else {}
    req = urllib.request.Request(BASE + path, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=timeout) as res:
        raw_body = res.read()
        if not raw_body:
            return None
        if res.headers.get("Content-Type", "").startswith("application/json"):
            return json.loads(raw_body)
        return raw_body


def main():
    work = Path(f"/tmp/mtp-progress-{os.getpid()}")
    work.mkdir(parents=True, exist_ok=True)
    clip = work / "clip.mp4"
    # 4 s at 25 fps becomes 200 frames of 1080p50 ProRes HQ: with one thread several reports long.
    subprocess.check_call(
        [
            "ffmpeg", "-hide_banner", "-y",
            "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25:duration=4",
            "-f", "lavfi", "-i", "sine=frequency=1000:duration=4:sample_rate=48000",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-ac", "2", str(clip),
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    env = os.environ.copy()
    env.update(
        {
            "PLAYER_FORMAT": "1080p50",
            "PLAYER_OUTPUTS": "1",
            "PLAYER_AUDIO_CHANNELS": "2",
            "PLAYER_CONVERT_THREADS": "1",
            "PLAYER_LIBRARY_DIR": str(work / "lib"),
            "PLAYER_STATE": str(work / "state.json"),
            "PLAYER_FONT_DIR": str(ROOT / "assets" / "fonts"),
            "PLAYER_WEB_ROOT": str(ROOT / "web" / "dist"),
            "MXL_OUTPUT_DOMAIN_DIR": f"/dev/shm/mtp-progress-{os.getpid()}",
            "NMOS_SEED": "progress-player",
            "WEB_PORT": str(PORT),
            "NMOS_PORT": str(PORT + 1),
        }
    )
    log = open(work / "player.log", "w")
    proc = subprocess.Popen([str(BIN), "--config", str(work / "missing.json")], env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.time() + 10
        while time.time() < deadline:
            try:
                assert http("GET", "/livez") == b"ok\n"
                break
            except Exception:
                time.sleep(0.1)
        else:
            raise SystemExit("player did not become ready")

        meta = http("POST", "/api/v1/uploads", {"name": clip.name, "size": clip.stat().st_size, "options": {"fit": "fit"}})
        http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", raw=clip.read_bytes())
        item = http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})

        seen = []
        job = None
        deadline = time.time() + 300
        while time.time() < deadline:
            jobs = [j for j in http("GET", "/api/v1/jobs") if j["item_id"] == item["id"]]
            assert len(jobs) == 1, jobs
            job = jobs[0]
            if job["state"] == "running":
                seen.append(job["progress"])
            if job["state"] in ("done", "failed"):
                break
            time.sleep(0.1)
        assert job and job["state"] == "done", job
        # The step to 0.95 for the audio comes without ffmpeg's report: only values below 0.9 prove it.
        partial = {p for p in seen if 0 < p < 0.9}
        assert len(partial) >= 3, f"too few progress values from ffmpeg: {sorted(set(seen))}"
        assert seen == sorted(seen), f"progress went back: {seen}"
        assert job["progress"] == 1, job
        print("progress ok", "reports", len(partial), "max while running", max(seen), "took", round(job["duration_s"], 1), "s")
    finally:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        log.close()


if __name__ == "__main__":
    sys.exit(main())
