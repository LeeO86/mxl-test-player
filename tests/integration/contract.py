#!/usr/bin/env python3
"""Readiness, NMOS and clean stop against a registry that comes, goes, forgets and falls silent."""

import json
import os
import signal
import subprocess
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("PLAYER_BUILD_DIR", ROOT / "build"))
WEB = 18530
NMOS = 18531
REG = 18532


class Registry(BaseHTTPRequestHandler):
    mode = "refuse"  # refuse: 503; ok; silent: takes the request, never answers
    resources = {}
    posts = 0
    health = 0

    def log_message(self, *args):
        pass

    def answer(self, code, body=b"{}"):
        if Registry.mode == "silent":
            time.sleep(30)
        self.send_response(503 if Registry.mode == "refuse" else code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if "/health/" in self.path:
            Registry.health += 1
            return self.answer(200 if self.path.rsplit("/", 1)[-1] in Registry.resources else 404)
        Registry.posts += 1
        if Registry.mode == "ok":
            doc = json.loads(raw)
            Registry.resources[doc["data"]["id"]] = doc["data"]
        self.answer(201)

    def do_DELETE(self):
        if "/nodes/" in self.path:
            Registry.resources.clear()  # with its devices, sources, flows and senders
        Registry.resources.pop(self.path.rsplit("/", 1)[-1], None)
        self.answer(204, b"")


def http(method, path, body=None, port=WEB):
    data = body if isinstance(body, bytes) else None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=data, method=method)
    try:
        with urllib.request.urlopen(req, timeout=10) as res:
            code, answer = res.status, res.read()
    except urllib.error.HTTPError as ex:
        code, answer = ex.code, ex.read()
    try:
        return code, json.loads(answer)
    except ValueError:
        return code, answer.decode()


def wait(what, check, timeout=12):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            if check():
                return
        except OSError:
            pass
        time.sleep(0.05)
    failures.append(what)
    print("FAIL", what)


failures = []


def expect(ok, text):
    print("ok  " if ok else "FAIL", text)
    if not ok:
        failures.append(text)


def metric(name):
    return next((float(line.split()[1]) for line in http("GET", "/metrics")[1].splitlines() if line.startswith(name + " ")), None)


class Player:
    def __init__(self, name, work, **extra):
        self.domain = Path(f"/dev/shm/mtp-contract-{name}-{os.getpid()}")
        env = os.environ.copy()
        env.update(
            {
                "PLAYER_FORMAT": "720p50",
                "PLAYER_OUTPUTS": "1",
                "PLAYER_AUDIO_CHANNELS": "2",
                "PLAYER_LIBRARY_DIR": str(work / "lib"),
                "CONFIG_DIR": str(work),
                "PLAYER_FONT_DIR": str(ROOT / "assets" / "fonts"),
                "PLAYER_WEB_ROOT": str(ROOT / "web" / "dist"),
                "MXL_OUTPUT_DOMAIN_DIR": str(self.domain),
                "MXL_CLEANUP_ON_EXIT": "true",
                "NMOS_SEED": "contract-player",
                "NMOS_HOST_ADDRESS": "10.9.8.7",
                "NMOS_REGISTRY_ADDRESS": "127.0.0.1",
                "NMOS_REGISTRY_PORT": str(REG),
                "WEB_PORT": str(WEB),
                "NMOS_PORT": str(NMOS),
                **extra,
            }
        )
        self.log = open(work / "player.log", "a")
        self.proc = subprocess.Popen([str(BUILD / "mxl-test-player")], env=env, stdout=self.log, stderr=subprocess.STDOUT)

    def stop(self):
        t = time.time()
        self.proc.send_signal(signal.SIGTERM)
        code = self.proc.wait(timeout=20)
        return code, round(time.time() - t, 1)


def readiness():
    wait("start", lambda: http("GET", "/livez")[0] == 200)
    time.sleep(0.5)
    code, body = http("GET", "/readyz")
    expect(code == 503 and "NMOS" in body["reason"], f"registry refuses: {code} {body}")
    Registry.mode = "ok"
    wait("ready after registration", lambda: http("GET", "/readyz")[0] == 200)
    expect(metric("mxl_test_player_nmos_registered") == 1, "metric nmos_registered 1")
    # Ready means the node is accepted. Its device, sources, flows and senders follow one by one:
    # node, device and video, audio and data with a source, a flow and a sender each.
    wait("all resources in the registry", lambda: len(Registry.resources) == 11)
    before = {k: v["version"] for k, v in Registry.resources.items()}
    posts, health = Registry.posts, Registry.health
    wait("heartbeats", lambda: Registry.health >= health + 2, 15)
    expect(Registry.posts == posts and {k: v["version"] for k, v in Registry.resources.items()} == before, "only heartbeats while nothing changes")
    Registry.resources.clear()
    wait("registry that lost its content has all again", lambda: len(Registry.resources) == len(before))
    Registry.mode = "refuse"
    wait("lost registry in the metric", lambda: metric("mxl_test_player_nmos_registered") == 0)
    code, body = http("GET", "/readyz")
    expect(code == 200 and body["nmos_registered"] is False, f"registry lost later: {code} {body}")
    Registry.mode = "ok"
    wait("registered again", lambda: metric("mxl_test_player_nmos_registered") == 1)


def nmos():
    out = http("GET", "/api/v1/outputs/0")[1]
    sender = out["video_sender_id"]
    staged = f"/x-nmos/connection/v1.1/single/senders/{sender}/staged"
    active = staged.replace("staged", "active")

    def patch(body):
        return http("PATCH", staged, body, NMOS)

    def writes():
        return http("GET", "/api/v1/outputs/0")[1]["master_video"]

    now = {"mode": "activate_immediate"}
    expect(http("GET", "/x-nmos/connection/v1.1/single/senders/", port=NMOS)[1][0].endswith("/"), "IS-05 lists ids")
    for kind, wanted in (("senders", sender), ("flows", out["video_flow_id"]), ("devices", None)):
        ident = wanted or http("GET", "/x-nmos/node/v1.3/devices", port=NMOS)[1][0]["id"]
        code, one = http("GET", f"/x-nmos/node/v1.3/{kind}/{ident}", port=NMOS)
        expect(code == 200 and one["id"] == ident and one == Registry.resources[ident], f"Node API {kind}/<id> as in the registry")
    expect(http("GET", f"/x-nmos/node/v1.3/senders/{out['video_flow_id']}", port=NMOS)[0] == 404, "unknown id 404")
    hints = [r["tags"]["urn:x-nmos:tag:grouphint/v1.0"][0] for r in Registry.resources.values() if "transport" in r]
    expect(len(hints) == 3 and len(set(hints)) == 3, f"senders with group hint {hints}")
    constraints = http("GET", staged.replace("staged", "constraints"), port=NMOS)[1]
    expect(constraints[0]["mxl_flow_id"] == {"enum": [out["video_flow_id"]]}, "constraints")

    for name, body, wanted in (
        ("broken JSON", b"{", 400),
        ("a list", [], 400),
        ("deep JSON", b'{"transport_params":' + b"[" * 100000 + b"]" * 100000 + b"}", 400),
        ("master_enable as text", {"master_enable": "no", "activation": now}, 400),
        ("another flow", {"master_enable": False, "transport_params": [{"mxl_flow_id": sender}], "activation": now}, 400),
        ("unknown property", {"master_enable": False, "x": 1, "activation": now}, 400),
        ("scheduled", {"master_enable": False, "activation": {"mode": "activate_scheduled_absolute", "requested_time": "1:0"}}, 501),
    ):
        code = patch(body)[0]
        expect(code == wanted and writes(), f"PATCH with {name}: {code}, nothing changed")
    own = http("GET", active, port=NMOS)[1]["transport_params"]
    for value, enable in ((None, False), (None, True), ("auto", False), ("auto", True)):
        ids = [{"mxl_domain_id": value, "mxl_flow_id": value}]
        code, body = patch({"master_enable": enable, "transport_params": ids, "activation": now})
        state = http("GET", active, port=NMOS)[1]
        expect(code == 200 and body["transport_params"] == own and (state["master_enable"], state["transport_params"]) == (enable, own),
               f"PATCH with {json.dumps(value)}, master_enable {enable}: the own ids")
    code, body = patch({"master_enable": False})
    expect(code == 200 and body["master_enable"] is False and writes() and http("GET", active, port=NMOS)[1]["master_enable"], "staged only: active stays")
    patch({"activation": now})
    state = http("GET", active, port=NMOS)[1]
    wait("subscription in the registry", lambda: Registry.resources[sender]["subscription"]["active"] is False)
    expect(not writes() and state["master_enable"] is False and state["activation"]["mode"] == "activate_immediate", "activated: off")
    patch({"master_enable": True, "activation": now})
    expect(writes(), "on again")

    http("PATCH", "/api/v1/outputs/0", {"format": "720p25"})
    flow = http("GET", "/api/v1/outputs/0")[1]["video_flow_id"]
    # The old flow is deleted after the new one is there.
    wait("new flow in the registry", lambda: Registry.resources[sender]["flow_id"] == flow and flow in Registry.resources
         and out["video_flow_id"] not in Registry.resources)
    expect(flow != out["video_flow_id"] and http("GET", active, port=NMOS)[1]["transport_params"][0]["mxl_flow_id"] == flow
           and out["video_flow_id"] not in Registry.resources, "format change: new flow in IS-04 and IS-05, old one deleted")


def state(work):
    before = http("GET", "/api/v1/config/export")[1]["state"]
    for name, doc in (("a number", 5), ("a list", []), ("nothing known", {"a": 1}), ("a wrong type", {"outputs": [{"transport": 5}]}),
                      ("a wrong type in the settings", {"outputs": [{"loop": False, "key_mode": 1}]}),
                      ("an unknown key mode", {"outputs": [{"loop": False, "key_mode": "fillkey"}]}),
                      ("an unknown timecode source", {"outputs": [{"loop": False, "tc_source": "gps"}]}),
                      ("a preset with a number as id", {"presets": [{"id": 5}]})):
        code = http("POST", "/api/v1/config/import", doc)[0]
        expect(code == 400 and http("GET", "/api/v1/config/export")[1]["state"] == before, f"import of {name} refused: {code}")
    codes = [http("POST", f"/api/v1/{kind}", {"id": 5, "name": "x"})[0] for kind in ("presets", "playlists")]
    expect(codes == [400, 400] and http("GET", "/api/v1/config/export")[1]["state"] == before, f"a number as id refused: {codes}")
    text = http("GET", "/metrics")[1]
    names = {line.split("{")[0].split(" ")[0] for line in text.splitlines() if line and line[0] != "#"}
    types = {line.split()[2] for line in text.splitlines() if line.startswith("# TYPE")}
    missing = [n for n in names if n not in types and n.rsplit("_", 1)[0] not in types]
    expect(not missing and 'duration_seconds_bucket{le="+Inf"}' in text, f"every metric has a TYPE {missing}")


def main():
    work = Path(f"/tmp/mtp-contract-{os.getpid()}")
    (work / "lib").mkdir(parents=True)
    server = ThreadingHTTPServer(("127.0.0.1", REG), Registry)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    players = []
    try:
        players.append(Player("a", work))
        readiness()
        nmos()
        state(work)
        code, secs = players[-1].stop()
        expect(code == 143 and not players[-1].domain.exists() and not Registry.resources, f"clean stop {code} in {secs} s: domain and node gone")

        # A state file that cannot be read is kept aside; a registry that never answers does not hold the stop.
        (work / "state.json").write_text('{"outputs": [{"transport": 5}]}')
        Registry.mode = "silent"
        players.append(Player("b", work))
        wait("start", lambda: http("GET", "/livez")[0] == 200)
        expect((work / "state.json.invalid").exists(), "unreadable state kept as state.json.invalid")
        time.sleep(1)
        code, secs = players[-1].stop()
        expect(code == 143 and secs < 7 and not players[-1].domain.exists(), f"silent registry: stop {code} in {secs} s, domain gone")

        # A directory with another domain's id, and one with another domain inside, are not removed.
        for name in ("other", "nested"):
            player = Player(name, work, NMOS_REGISTRY_ADDRESS="")
            players.append(player)
            wait("start", lambda: http("GET", "/readyz")[0] == 200)
            other = player.domain / "domain_def.json"
            if name == "nested":
                (player.domain / "inside").mkdir()
                other = player.domain / "inside" / "domain_def.json"
            other.write_text('{"id": "11111111-1111-5111-8111-111111111111"}')
            player.stop()
            expect(other.exists(), f"domain {name}: not removed")
            for path in player.domain.rglob("*.json"):
                path.unlink()
            for path in player.domain.iterdir():
                path.rmdir()
            player.domain.rmdir()
    finally:
        for player in players:
            if player.proc.poll() is None:
                player.proc.kill()
                player.proc.wait(timeout=5)
    if failures:
        raise SystemExit(f"{len(failures)} failed")
    print("contract ok")


if __name__ == "__main__":
    main()
