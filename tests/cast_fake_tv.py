#!/usr/bin/env python3
"""Casting end to end against the pretend TV (tests/fake_cast_tv.py): OpenRave finds it, connects, and plays files on
it sent as they are, repackaged and converted, with subtitles and a chosen audio track, and follows play, pause,
seek, volume and stop. Checks both what OpenRave says (its hooks) and what the TV received.

    python3 tests/cast_fake_tv.py <the app> [work dir]

Needs a build with cast and hooks, and ffmpeg, ffprobe and openssl (exits 77, skipped, without them). Standard
library only.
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


def media(d):
    """Short test files, one per case. Codecs every FFmpeg has: H.264 (libx264), AAC, AC-3, MPEG-2, SubRip."""
    srt = os.path.join(d, "subs.srt")
    open(srt, "w").write("1\n00:00:01,000 --> 00:00:03,000\nHello from the <i>subtitles</i>\n\n"
                         "2\n00:00:09,000 --> 00:00:11,000\nLater & later\n")
    video = ["-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25", "-f", "lavfi", "-i", "sine=frequency=440"]
    h264 = ["-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p", "-g", "25"]
    files = {
        "direct.mp4": video + ["-t", "12"] + h264 + ["-c:a", "aac", "-movflags", "+faststart"],
        "subs.mkv": video + ["-i", srt, "-t", "12", "-map", "0", "-map", "1", "-map", "2"] + h264 + ["-c:a", "aac", "-c:s", "srt"],
        "ac3.mkv": video + ["-t", "12"] + h264 + ["-c:a", "ac3"],
        "mpeg2.mkv": video + ["-t", "12", "-c:v", "mpeg2video", "-q:v", "4", "-c:a", "aac"],
        "two-audio.mp4": video + ["-f", "lavfi", "-i", "sine=frequency=880", "-t", "12", "-map", "0", "-map", "1", "-map", "2"]
        + h264 + ["-c:a", "aac", "-movflags", "+faststart"],
    }
    for name, args in files.items():
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y"] + args + [os.path.join(d, name)], check=True)
    return d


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
        return json.loads(answer[3:]) if answer.startswith("ok ") else {"error": answer}


def wait(predicate, seconds):
    end = time.time() + seconds
    while time.time() < end:
        value = predicate()
        if value:
            return value
        time.sleep(0.3)
    return None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    missing = [t for t in ("ffmpeg", "ffprobe", "openssl") if not shutil.which(t)]
    if missing:
        print("skipped: needs " + ", ".join(missing))
        sys.exit(77)
    app = sys.argv[1]
    work = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="openrave-cast-")
    os.makedirs(work, exist_ok=True)
    files = media(tempfile.mkdtemp(dir=work, prefix="media-"))
    home = tempfile.mkdtemp(dir=work, prefix="home-")
    tv_log = open(os.path.join(work, "tv.log"), "w+")
    tv = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_cast_tv.py"), "--name", "Cast Test TV"], stdout=tv_log, stderr=subprocess.STDOUT)
    app_log = open(os.path.join(work, "app.log"), "w")
    proc = subprocess.Popen([app], env=dict(os.environ, OPENRAVE_HOME=home), stdout=app_log, stderr=subprocess.STDOUT)
    try:
        if not wait(lambda: os.path.exists(os.path.join(home, "hooks.json")), 30):
            check(False, "the app started (hooks answered)")
            return
        h = Hooks(home)

        def tv_says(since):
            tv_log.flush()
            tv_log.seek(0)
            return tv_log.read()[since:]

        def mark():
            tv_log.flush()
            return os.path.getsize(tv_log.name)

        def state():
            return h.json("cast=state")

        # Found, then connected.
        tvs = wait(lambda: [d for d in h.json("cast") if d.get("name") == "Cast Test TV"], 20)
        check(bool(tvs), "the pretend TV shows in the list")
        if not tvs:
            return
        check(h("cast=to:" + tvs[0]["id"]).startswith("ok"), "connecting to it")
        check(bool(wait(lambda: state().get("state") == "ready", 15)), "its player starts (ready)")

        def play(name, options=""):
            since = mark()
            answer = h("cast=file:" + os.path.join(files, name) + options)
            playing = wait(lambda: state().get("state") in ("playing", "failed") and state(), 30) or {}
            return answer, playing, tv_says(since)

        # As it is: an MP4 the TV plays, fetched with ranges; then every control.
        answer, st, seen = play("direct.mp4")
        check(answer.startswith("ok") and st.get("state") == "playing" and st.get("note") == "", "MP4 plays as it is")
        check("HTTP 206" in seen and "REFUSED" not in seen, "the TV fetched the file itself, with a range")
        p0 = state()["position"]
        time.sleep(1.5)
        check(state()["position"] > p0 + 0.8, "its position moves on")
        h("cast=pause")
        check(bool(wait(lambda: state().get("state") == "paused", 5)), "pause")
        h("cast=seek:8")
        check(bool(wait(lambda: abs(state().get("position", 0) - 8) < 0.5, 5)), "seek (to 8 s)")
        h("cast=play")
        check(bool(wait(lambda: state().get("state") == "playing", 5)), "play again")
        h("cast=volume:30")
        check(bool(wait(lambda: abs(state().get("volume", 0) - 0.3) < 0.02, 5)), "volume (the TV's own)")

        # Repackaged: MKV with H.264 + AAC, and its subtitle track as WebVTT.
        answer, st, seen = play("subs.mkv", "|subs=#2")
        check(st.get("state") == "playing" and st.get("note") == "", "MKV is repackaged (nothing converted)")
        check("video h264, audio aac" in seen and "REFUSED" not in seen, "the TV got MP4 with the same H.264 and AAC")
        m = re.search(r"subtitles: (\d+) cues, first 00:00:01.000 --> 00:00:03.000 '([^']*)'", seen)
        check(bool(m) and m.group(1) == "2" and m.group(2) == "Hello from the subtitles", "subtitles arrive as WebVTT, tags stripped")

        # Converted: AC-3 sound, MPEG-2 video.
        answer, st, seen = play("ac3.mkv")
        check(st.get("state") == "playing" and "sound" in st.get("note", ""), "AC-3 sound is converted (and says so)")
        check("video h264, audio aac" in seen and "REFUSED" not in seen, "the TV got AAC, the video copied")
        answer, st, seen = play("mpeg2.mkv", "|subs=" + os.path.join(files, "subs.srt"))
        check(st.get("state") == "playing" and "video" in st.get("note", ""), "MPEG-2 video is converted (and says so)")
        check("video h264" in seen and "REFUSED" not in seen, "the TV got H.264")
        check("subtitles: 2 cues" in seen, "an .srt file's subtitles arrive too")

        # A seek in a converted stream: a new stream from there, its subtitles timed to it.
        since = mark()
        h("cast=seek:8")
        st = wait(lambda: state().get("state") == "playing" and state().get("position", 0) >= 8 and state(), 20) or {}
        seen = tv_says(since)
        check(bool(st) and st["position"] < 11, "seeking a converted stream starts it again from there (position %.1f)" % st.get("position", -1))
        check("subtitles: 1 cues, first 00:00:01.000 --> 00:00:03.000 'Later &amp; later'" in seen,
              "its subtitles move with it (9 s in the film is 1 s into the new stream)")

        # The second audio track picked: repackaged with just that one.
        answer, st, seen = play("two-audio.mp4", "|audio=2")
        check(st.get("state") == "playing", "a picked audio track plays")
        check(seen.count("audio aac") == 1 and "REFUSED" not in seen, "the TV got one audio track, not two")

        # Stop: the TV's player closes.
        since = mark()
        h("cast=stop")
        check(bool(wait(lambda: state().get("state") == "" and "STOP" in tv_says(since), 5)), "stop closes the TV's player")
        h("quit")
        proc.wait(timeout=10)
    finally:
        if proc.poll() is None:
            proc.kill()
        tv.terminate()
        tv.wait(timeout=5)
    print("PASS" if not failures else "FAIL (%d): logs in %s" % (len(failures), work))
    if not failures and len(sys.argv) < 3:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
