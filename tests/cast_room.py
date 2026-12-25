#!/usr/bin/env python3
"""Casting in a room (idea.md §7d, stage 4): two app copies watch together over the public DHT, each with its own
pretend TV (tests/fake_cast_tv.py). When the host casts, the room follows the host's TV; when the guest casts too, its
TV follows the host's; pause and seek reach both TVs; and both see who's watching on a TV.

    python3 tests/cast_room.py <the app> [work dir]

Needs a build with rooms, cast and hooks, ffmpeg, ffprobe and openssl (exits 77, skipped, without them, or when the
two copies can't find each other on the DHT). Standard library only.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
failures = []


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    if not ok:
        failures.append(what)


def wait(predicate, seconds):
    end = time.time() + seconds
    while time.time() < end:
        value = predicate()
        if value:
            return value
        time.sleep(0.3)
    return None


class Hooks:
    def __init__(self, home):
        info = json.load(open(os.path.join(home, "hooks.json")))
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect(info["socket"])
        self.read = self.s.makefile("r", encoding="utf-8").readline
        self.s.sendall((info["token"] + "\n").encode())
        assert self.read().startswith("ok")

    def __call__(self, command):
        self.s.sendall((command + "\n").encode())
        return self.read().rstrip("\n")

    def json(self, command):
        answer = self(command)
        return json.loads(answer[3:]) if answer.startswith("ok ") else {}


def start_tv(work, name):
    log = open(os.path.join(work, name.replace(" ", "-") + ".log"), "w+")
    proc = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_cast_tv.py"), "--name", name, "--no-mdns"], stdout=log, stderr=subprocess.STDOUT)

    def port():
        log.flush()
        log.seek(0)
        m = re.search(r"Cast on port (\d+)", log.read())
        return m and m.group(1)
    return proc, wait(port, 20)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    missing = [t for t in ("ffmpeg", "ffprobe", "openssl") if not shutil.which(t)]
    if missing:
        print("skipped: needs " + ", ".join(missing))
        sys.exit(77)
    app = sys.argv[1]
    work = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="openrave-castroom-")
    os.makedirs(work, exist_ok=True)
    film = os.path.join(work, "film.mp4")
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25", "-f", "lavfi", "-i",
                    "sine=frequency=440", "-t", "120", "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p", "-g", "25",
                    "-c:a", "aac", "-movflags", "+faststart", film], check=True)
    tv_host, port_host = start_tv(work, "Host TV")
    tv_guest, port_guest = start_tv(work, "Guest TV")
    code = os.path.join(work, "code")
    procs = []
    homes = {}
    for side, room, port, name in (("host", "OPENRAVE_CREATE", port_host, "Host TV"), ("guest", "OPENRAVE_JOIN", port_guest, "Guest TV")):
        home = os.path.join(work, side)
        os.makedirs(home, exist_ok=True)
        homes[side] = home
        env = dict(os.environ, OPENRAVE_HOME=home, OPENRAVE_OPEN=film, OPENRAVE_CAST_DEVICE="127.0.0.1:%s:%s" % (port, name))
        env[room] = code
        if side == "host":
            env["OPENRAVE_MEDIA"] = "host"
        procs.append(subprocess.Popen([app], env=env, stdout=open(os.path.join(work, side + ".log"), "w"), stderr=subprocess.STDOUT))
    try:
        if not all(wait(lambda h=h: os.path.exists(os.path.join(h, "hooks.json")), 30) for h in homes.values()):
            check(False, "both copies started")
            raise SystemExit
        host, guest = Hooks(homes["host"]), Hooks(homes["guest"])
        room = lambda h: h.json("state").get("room", {})
        if not wait(lambda: room(host).get("peers", 0) >= 1 and room(guest).get("state") == "inRoom", 90):
            print("skipped: the two copies didn't meet on the DHT (no network?)")
            sys.exit(77)
        check(True, "host and guest are in one room")
        for h in (host, guest):
            h("size=1000x600")
            h("player")
        cast = lambda h: h.json("cast=state")
        player = lambda h: h.json("state").get("player", {})
        host("play")
        check(bool(wait(lambda: player(guest).get("paused") is False and player(host).get("paused") is False, 20)), "both play the film")
        time.sleep(3)

        # The host casts: the room now follows the host's TV.
        host("cast=to:env:Host TV")
        wait(lambda: cast(host).get("state") == "ready", 15)
        host("cast=file:%s|start=%.1f" % (film, player(host).get("position", 0)))
        check(bool(wait(lambda: cast(host).get("state") == "playing", 20)), "the host's TV plays it")
        time.sleep(6)
        gaps = []
        for _ in range(10):
            gaps.append(abs(cast(host).get("position", 0) - player(guest).get("position", 0)))
            time.sleep(0.5)
        check(max(gaps) < 1.0, "the guest's player follows the host's TV (gap at most %.2f s)" % max(gaps))

        # The guest casts too: its TV follows the host's.
        guest("cast=to:env:Guest TV")
        wait(lambda: cast(guest).get("state") == "ready", 15)
        guest("cast=file:%s|start=%.1f" % (film, player(guest).get("position", 0)))
        check(bool(wait(lambda: cast(guest).get("state") == "playing", 20)), "the guest's TV plays it")
        time.sleep(8)
        gaps = []
        for _ in range(10):
            gaps.append(abs(cast(host).get("position", 0) - cast(guest).get("position", 0)))
            time.sleep(0.5)
        check(max(gaps) < 1.5, "the guest's TV follows the host's (gap at most %.2f s)" % max(gaps))
        me = {"host": room(host).get("me"), "guest": room(guest).get("me")}
        check(bool(wait(lambda: set(room(guest).get("casting", [])) == set(me.values()) and set(room(host).get("casting", [])) == set(me.values()), 10)),
              "both see that both watch on a TV")

        if os.environ.get("CAST_ROOM_SHOT"):  # a look at the host's room panel with the guest's TV mark
            host("room=panel:on")
            time.sleep(1.5)
            host("click=roomMenuButton")  # the members are in the room's menu
            time.sleep(0.8)
            host("shot=" + os.environ["CAST_ROOM_SHOT"])
            host("key=Escape")
            host("room=panel:off")

        # The host pauses, then seeks: both TVs follow.
        host("pause")
        check(bool(wait(lambda: cast(host).get("state") == "paused" and cast(guest).get("state") == "paused", 8)), "pause reaches both TVs")
        host("seek=60")
        check(bool(wait(lambda: abs(cast(host).get("position", 0) - 60) < 1 and abs(cast(guest).get("position", 0) - 60) < 1.5, 12)),
              "a seek reaches both TVs (host %.1f, guest %.1f)" % (cast(host).get("position", -1), cast(guest).get("position", -1)))
        host("play")
        check(bool(wait(lambda: cast(host).get("state") == "playing" and cast(guest).get("state") == "playing", 10)), "play reaches both TVs")

        # The guest stops casting: its mark goes.
        guest("cast=stop")
        check(bool(wait(lambda: room(host).get("casting", []) == [me["host"]], 10)), "the guest's TV mark goes when it stops")
        for h in (host, guest):
            h("cast=stop")
            h("quit")
    except SystemExit:
        pass
    finally:
        for p in procs:
            try:
                p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                p.kill()
        for t in (tv_host, tv_guest):
            t.terminate()
    print("PASS" if not failures else "FAIL (%d): logs in %s" % (len(failures), work))
    if not failures and len(sys.argv) < 3:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
