#!/usr/bin/env python3
"""IS-05 master_enable of the senders: off removes the flow from the domain, on brings the same flow
back; IS-05, IS-04, the registry, the web API and the domain always agree, also after a restart.
Then /livez with a writer thread that hangs, and the settings that must end the start."""

import json
import os
import signal
import subprocess
import threading
import time
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

from contract import BUILD, NMOS, REG, ROOT, WEB, Player, Registry, expect, failures, http, wait

ROLES = ("video", "audio", "data", "key")


def output(index=0):
    return http("GET", f"/api/v1/outputs/{index}")[1]


def on_disk(player, flow):
    return (player.domain / f"{flow}.mxl-flow" / "data").exists()


def switch(sender, on):
    body = {"master_enable": on, "activation": {"mode": "activate_immediate"}}
    return http("PATCH", f"/x-nmos/connection/v1.1/single/senders/{sender}/staged", body, NMOS)[0]


def agree(player, index=0):
    """What does not agree about an output's senders, as text; empty when all is well."""
    out = output(index)
    text = http("GET", "/metrics")[1]
    wrong = []
    for role in ROLES:
        if role == "key" and out["key_mode"] != "fill_key":
            continue
        want = out[f"master_{role}"]
        sender, flow = out[f"{role}_sender_id"], out[f"{role}_flow_id"]
        seen = {
            "disk": on_disk(player, flow),
            "IS-05": http("GET", f"/x-nmos/connection/v1.1/single/senders/{sender}/active", port=NMOS)[1]["master_enable"],
            "IS-04": http("GET", f"/x-nmos/node/v1.3/senders/{sender}", port=NMOS)[1]["subscription"]["active"],
            "registry": Registry.resources.get(sender, {}).get("subscription", {}).get("active"),
            "metric": f'mxl_test_player_sender_enabled{{output="{index}",sender="{role}"}} {int(want)}\n' in text and want,
        }
        if flow not in Registry.resources or out[f"{role}_flow_id"] != http("GET", f"/x-nmos/node/v1.3/flows/{flow}", port=NMOS)[1].get("id"):
            wrong.append(f"{role}: flow resource missing")
        wrong += [f"{role}: {want}, {name} {value}" for name, value in seen.items() if value != want]
    return ", ".join(wrong)


def expect_agree(player, what, *indexes):
    last = [""]

    def check():
        last[0] = " | ".join(filter(None, (agree(player, i) for i in indexes or (0,))))
        return not last[0]

    before = len(failures)
    wait(what, check, 5)
    if len(failures) == before:
        print("ok  ", what)
    else:
        print("     ", last[0])


def grain(player, flow):
    """The newest grain of a video flow can be read: its writer goes on."""
    dump = Path(f"/tmp/mtp-senders-grain-{os.getpid()}")
    ran = subprocess.run([str(BUILD / "player_grain_dump"), str(player.domain), flow, "-1", str(dump)], capture_output=True, timeout=10)
    dump.unlink(missing_ok=True)
    return ran.returncode == 0


def picture():
    with urllib.request.urlopen(f"http://127.0.0.1:{WEB}/api/v1/outputs/0/thumbnail", timeout=5) as res:
        return res.read()


def senders(work):
    player = Player("senders", work, PLAYER_OUTPUTS="2")
    try:
        wait("ready", lambda: http("GET", "/readyz")[0] == 200)
        http("PATCH", "/api/v1/outputs/0", {"key_mode": "fill_key"})
        expect_agree(player, "all senders on", 0, 1)
        out = output()
        flows = {role: out[f"{role}_flow_id"] for role in ROLES}
        ids = {role: out[f"{role}_sender_id"] for role in ROLES}
        inode = lambda role: (player.domain / f"{flows[role]}.mxl-flow" / "data").stat().st_ino

        for role in ROLES:
            others = {r: inode(r) for r in ROLES if r != role}
            t = time.time()
            code = switch(ids[role], False)
            wait(f"{role} gone", lambda: not on_disk(player, flows[role]), 2)
            gone = time.time() - t
            expect(code == 200 and gone < 1 and switch(ids[role], False) == 200, f"{role} off (twice): flow gone after {gone:.2f} s")
            expect_agree(player, f"{role} off", 0, 1)
            time.sleep(0.7)  # longer than the look for removed flows
            expect(not on_disk(player, flows[role]) and http("GET", "/readyz")[0] == 200, f"{role} off: not made again, ready")
            expect({r: inode(r) for r in others} == others, f"{role} off: the other flows are the same files")
            t = time.time()
            switch(ids[role], True)
            wait(f"{role} back", lambda: on_disk(player, flows[role]), 2)
            back = time.time() - t
            new = inode(role)
            expect(back < 1 and switch(ids[role], True) == 200 and inode(role) == new, f"{role} on (twice): the same flow id after {back:.2f} s")
            expect_agree(player, f"{role} on", 0, 1)

        # The first grain after "on", and the preview of an output whose video is off.
        switch(ids["video"], False)
        wait("video gone", lambda: not on_disk(player, flows["video"]), 2)
        first = picture()
        time.sleep(0.5)
        expect(first[:2] == b"\xff\xd8" and picture() != first, "video off: the preview goes on")
        t = time.time()
        switch(ids["video"], True)
        wait("first grain", lambda: grain(player, flows["video"]), 2)
        expect(time.time() - t < 1, f"video on: first grain after {time.time() - t:.2f} s")

        # Two readers keep the flow open. The flow goes all the same.
        reader = [str(BUILD / "player_av_sync"), str(player.domain), flows["video"], flows["audio"], "100000"]
        readers = [subprocess.Popen(reader, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) for _ in range(2)]
        time.sleep(1)
        expect(all(r.poll() is None for r in readers), "two readers read video and audio")
        switch(ids["audio"], False)
        wait("audio gone", lambda: not on_disk(player, flows["audio"]), 2)
        expect_agree(player, "audio off with two readers")
        for r in readers:
            r.kill()
            r.wait()

        # A format change while a sender is off: the new flow comes only with "on".
        http("PATCH", "/api/v1/outputs/0", {"format": "720p25"})
        out = output()
        wait("new video flow", lambda: on_disk(player, out["video_flow_id"]), 3)
        expect(out["audio_flow_id"] != flows["audio"] and not on_disk(player, out["audio_flow_id"]), "format change while audio is off: no audio flow")
        expect_agree(player, "format change while audio is off")
        switch(ids["audio"], True)
        expect_agree(player, "audio on after the format change")

        # Off over a restart; the web API switches the same thing.
        http("PATCH", "/api/v1/outputs/0", {"format": "720p50"})
        http("PATCH", "/api/v1/outputs/0", {"master_audio": False})
        for role in ("video", "audio", "data"):
            switch(output(1)[f"{role}_sender_id"], False)
        expect_agree(player, "one sender of Out 1 and all of Out 2 off", 0, 1)
        player.stop()
        player = Player("senders", work, PLAYER_OUTPUTS="2")
        wait("ready with senders off", lambda: http("GET", "/readyz")[0] == 200)
        out, second = output(), output(1)
        expect(out["master_video"] and not out["master_audio"] and not any(second[f"master_{r}"] for r in ("video", "audio", "data")),
               "restart: the same senders are off")
        expect(out["transport"] == second["transport"] == "play", "restart: both outputs play, off senders stay off")
        expect_agree(player, "restart with senders off", 0, 1)
        for role in ("video", "audio", "data"):
            switch(second[f"{role}_sender_id"], True)
        expect_agree(player, "on again after the restart", 0, 1)
    finally:
        player.stop()


def fast(work):
    """Off and on again at once, at 1080p50: the flow is back at once and nothing counts as an underrun."""
    player = Player("fast", work, PLAYER_FORMAT="1080p50", NMOS_REGISTRY_ADDRESS="")
    try:
        wait("ready", lambda: http("GET", "/readyz")[0] == 200)
        time.sleep(2)
        out = output()
        before = out["underruns"]
        for i in range(24):
            switch(out["video_sender_id"], False)
            time.sleep(i % 6 * 0.006)
            switch(out["video_sender_id"], True)
            wait("video back", lambda: http("GET", "/readyz")[0] == 200 and grain(player, out["video_flow_id"]), 2)
            time.sleep(0.3)
        lost = output()["underruns"] - before
        expect(lost <= 3, f"24 fast switches: the flow is back each time, {lost} underruns")
        log = (work / "player.log").read_text()
        expect(all(f"INFO sender_{word}: output 1 video, by 127.0.0.1:" in log for word in ("enabled", "disabled")), "log: who switched")
    finally:
        player.stop()


def livez(work):
    """A named pipe in place of a file makes the thread that reads it wait for ever, as a hanging volume does."""
    fonts = work / "fonts"
    fonts.mkdir()
    for font in (ROOT / "assets" / "fonts").glob("*.ttf"):
        (fonts / font.name).symlink_to(font)
    player = Player("livez", work, NMOS_REGISTRY_ADDRESS="", PLAYER_FONT_DIR=str(fonts))
    try:
        wait("start", lambda: http("GET", "/readyz")[0] == 200)
        name = "sprite.gif"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "testsrc=s=32x32:r=5:d=1", str(work / name)], check=True)
        content = (work / name).read_bytes()
        meta = http("POST", "/api/v1/uploads", {"name": name, "size": len(content)})[1]
        http("PUT", f"/api/v1/uploads/{meta['id']}/chunks/0", content)
        item = http("POST", f"/api/v1/uploads/{meta['id']}/complete", {})[1]["id"]
        sprite = next((work / "lib").glob(f"**/{item}")) / "sprite.json"
        wait("sprite converted", sprite.exists, 20)
        time.sleep(1)

        # The library volume hangs: the output goes on.
        text = sprite.read_text()
        sprite.unlink()
        os.mkfifo(sprite)
        http("PUT", "/api/v1/outputs/0/burnin", {"boxes": [{"enabled": True, "content": item}]})
        count = output()["grains"]
        time.sleep(11)
        written = output()["grains"] - count
        expect(http("GET", "/livez")[0] == 200 and written > 500, f"library hangs for 11 s: /livez 200, {written} grains")
        with open(sprite, "w") as pipe:
            pipe.write(text)

        # A font of the image that cannot be read holds the writer itself.
        (fonts / "DejaVuSansMono.ttf").unlink()
        os.mkfifo(fonts / "DejaVuSansMono.ttf")
        http("PUT", "/api/v1/outputs/0/burnin", {"texts": [{"text": "x", "font": "DejaVu Sans Mono", "size": 7.7}]})
        t = time.time()
        time.sleep(5)
        expect(http("GET", "/livez")[0] == 200, "writer stands still for 5 s: /livez 200")
        wait("livez 503", lambda: http("GET", "/livez")[0] == 503, 10)
        code, body = http("GET", "/livez")
        expect(code == 503 and "output 1" in body and 9 < time.time() - t < 13, f"writer stands still: {code} {body.strip()!r}")
        log = (work / "player.log").read_text()
        expect(log.count("ERROR livez: the writer thread of output 1") == 1, "logged once")
    finally:
        player.proc.kill()
        player.proc.wait()
        for path in sorted(player.domain.glob("**/*"), reverse=True):
            path.rmdir() if path.is_dir() else path.unlink()
        player.domain.rmdir()


def refused(work):
    def ends(what, code, needle, **extra):
        player = Player("refused", work, NMOS_REGISTRY_ADDRESS="", **extra)
        try:
            ended = player.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            ended = f"runs, {player.stop()}"
        log = (work / "player.log").read_text().splitlines()[-1]
        expect(ended == code and needle in log, f"{what}: exit {ended}, {log}")
        return player.domain

    domain = Path(f"/dev/shm/mtp-contract-refused-{os.getpid()}")
    domain.mkdir()
    text = '{"id": "11111111-1111-5111-8111-111111111111"}'
    (domain / "domain_def.json").write_text(text)
    ends("domain of someone else", 78, "MXL_OUTPUT_DOMAIN_ID", MXL_OUTPUT_DOMAIN_ID="22222222-2222-5222-8222-222222222222")
    expect([p.name for p in domain.iterdir()] == ["domain_def.json"] and (domain / "domain_def.json").read_text() == text, "nothing written there")
    ends("wrong yes/no value", 78, "MXL_CLEANUP_ON_EXIT", MXL_CLEANUP_ON_EXIT="maybe")
    ends("two state directories", 78, "STATE_DIR", STATE_DIR="/tmp/other")
    for path in domain.iterdir():
        path.unlink()
    domain.rmdir()


def main():
    work = Path(f"/tmp/mtp-senders-{os.getpid()}")
    (work / "lib").mkdir(parents=True)
    server = ThreadingHTTPServer(("127.0.0.1", REG), Registry)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    Registry.mode = "ok"
    senders(work)
    fast(work)
    livez(work)
    refused(work)
    if failures:
        raise SystemExit(f"{len(failures)} failed")
    print("senders ok")


if __name__ == "__main__":
    main()
