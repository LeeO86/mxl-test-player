#!/usr/bin/env python3
"""What an output is after a restart: its settings, source and transport come back, the label, the format
and the audio channels come from the deployment, a sender that is off stays off. An import does the
same. Then: a library item that is on air is not deleted."""

import os
import signal
import subprocess
import time
from pathlib import Path

from contract import NMOS, Player, expect, failures, http, wait

SETTINGS = {"key_mode": "fill_key", "anc": False, "tc_source": "free", "drop_frame": False, "atc": "vitc1", "loop": False,
            "pause_audio": "hold_tone", "idle_key": "transparent"}
KEPT = [*SETTINGS, "source", "burnin", "transport", "master_video", "master_audio", "master_data", "master_key",
        "video_flow_id", "video_sender_id", "key_flow_id", "key_sender_id"]


def output(index=0):
    return http("GET", f"/api/v1/outputs/{index}")[1]


def start(work):
    player = Player("restart", work, NMOS_REGISTRY_ADDRESS="", PLAYER_OUTPUTS="3")
    wait("ready", lambda: http("GET", "/readyz")[0] == 200)
    return player


def on_disk(player, flow):
    return (player.domain / f"{flow}.mxl-flow" / "data").exists()


def same(before, after):
    return [f"{k}: {before[k]} -> {after[k]}" for k in KEPT if before[k] != after[k]]


def upload(name, content):
    meta = http("POST", "/api/v1/uploads", {"name": name, "size": len(content)})[1]
    http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", content)
    return http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})[1]["id"]


def restart(work):
    player = start(work)
    try:
        fresh = output()
        http("PATCH", "/api/v1/outputs/0", SETTINGS)
        http("PUT", "/api/v1/outputs/0/source", {"pattern": "av_sync", "audio": "sync_beep"})
        http("PUT", "/api/v1/outputs/0/burnin", {"timecode": False, "label": False})
        http("PATCH", f"/x-nmos/connection/v1.1/single/senders/{fresh['audio_sender_id']}/staged",
             {"master_enable": False, "activation": {"mode": "activate_immediate"}}, NMOS)
        for index, action in ((1, "pause"), (2, "stop")):
            http("POST", f"/api/v1/outputs/{index}/transport", {"action": action})
        before = [output(i) for i in range(3)]
        expect(all(before[0][k] == v for k, v in SETTINGS.items()) and before[0]["transport"] == "play", "settings taken")

        for how in (signal.SIGTERM, signal.SIGKILL):
            player.proc.send_signal(how)
            player.proc.wait(timeout=15)
            player = start(work)
            after = [output(i) for i in range(3)]
            changed = [text for b, a in zip(before, after) for text in same(b, a)]
            expect(not changed, f"after {how.name} everything is as before {changed}")
            count = after[0]["grains"]
            time.sleep(0.5)
            expect(output()["grains"] > count and on_disk(player, after[0]["video_flow_id"]) and on_disk(player, after[0]["key_flow_id"])
                   and not on_disk(player, after[0]["audio_flow_id"]), f"after {how.name} it plays; the sender that is off has no flow")

        # An import of the same state changes nothing: the flows are the same files.
        doc = http("GET", "/api/v1/config/export")[1]
        data = player.domain / f"{after[0]['video_flow_id']}.mxl-flow" / "data"
        inode = data.stat().st_ino
        code = http("POST", "/api/v1/config/import", doc)[0]
        time.sleep(0.7)
        expect(code == 200 and data.stat().st_ino == inode and not same(before[0], output()), "import of the running state: the flows go on")
        http("PATCH", "/api/v1/outputs/0", {"key_mode": "off", "loop": True, "master_audio": True})
        http("POST", "/api/v1/config/import", doc)
        wait("imported key flow", lambda: on_disk(player, after[0]["key_flow_id"]) and not on_disk(player, after[0]["audio_flow_id"]), 3)
        active = http("GET", f"/x-nmos/connection/v1.1/single/senders/{fresh['audio_sender_id']}/active", port=NMOS)[1]
        expect(not same(before[0], output()) and active["master_enable"] is False, f"import restores the settings, IS-05 agrees {same(before[0], output())}")

        # These belong to the deployment.
        http("PATCH", "/api/v1/outputs/0", {"label": "Changed", "format": "720p25", "audio_channels": 4})
        player.stop()
        player = start(work)
        after = output()
        expect([after[k] for k in ("label", "format", "audio_channels")] == [fresh[k] for k in ("label", "format", "audio_channels")],
               "label, format and audio channels come from the settings")
    finally:
        player.stop()


def on_air(work):
    player = start(work)
    try:
        for name, size in (("still.png", "64x36"), ("other.png", "80x45")):
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"testsrc=s={size}", "-frames:v", "1", str(work / name)], check=True)
        item, other = (upload(name, (work / name).read_bytes()) for name in ("still.png", "other.png"))
        delete = lambda which: http("DELETE", f"/api/v1/library/{which}")
        there = lambda which: http("GET", f"/api/v1/library/{which}")[0] == 200
        label = output()["label"]
        out = "/api/v1/outputs/0"
        http("PUT", f"{out}/source", {"type": "pattern"})
        http("PUT", f"{out}/burnin", {})
        http("POST", f"{out}/transport", {"action": "restart"})

        def refused(what):
            code, body = delete(item)
            expect(code == 409 and label in body["error"] and there(item), f"{what}: {code} {body}")

        http("PUT", f"{out}/source", {"type": "still", "item_id": item})
        refused("item that plays")
        http("POST", f"{out}/transport", {"action": "pause"})
        refused("item that is held")
        http("POST", f"{out}/transport", {"action": "play"})
        http("PUT", f"{out}/source", {"type": "playlist", "entries": [{"item_id": other, "frames": 50}, {"item_id": item, "frames": 50}]})
        refused("second item of the playlist")
        http("PUT", f"{out}/source", {"type": "pattern"})
        http("PUT", f"{out}/burnin", {"boxes": [{"enabled": True, "content": item}]})
        refused("moving box")
        http("PUT", f"{out}/burnin", {})
        code = delete(item)[0]
        expect(code == 200 and not there(item), f"item that no output shows: {code}")
        http("PUT", f"{out}/source", {"type": "still", "item_id": other})
        http("POST", f"{out}/transport", {"action": "stop"})
        code = delete(other)[0]
        expect(code == 200 and not there(other), f"item of a stopped output: {code}")
    finally:
        player.stop()


def main():
    work = Path(f"/tmp/mtp-restart-{os.getpid()}")
    (work / "lib").mkdir(parents=True)
    restart(work)
    on_air(work)
    if failures:
        raise SystemExit(f"{len(failures)} failed")
    print("restart ok")


if __name__ == "__main__":
    main()
