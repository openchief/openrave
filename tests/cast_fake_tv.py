#!/usr/bin/env python3
"""Casting end to end against the pretend TV (tests/fake_cast_tv.py): OpenRave finds it, connects, and plays files on
it sent as they are, repackaged and converted, with subtitles and a chosen audio track, and follows play, pause,
seek, volume and stop; then links, IPTV channels and web videos, straight to the TV or through OpenRave; then the same
on a pretend DLNA TV (tests/fake_dlna_tv.py). Checks both what OpenRave says (its hooks) and what the TVs, and the
test's own stream server, received.

    python3 tests/cast_fake_tv.py <the app> [work dir]

Needs a build with cast and hooks, and ffmpeg, ffprobe and openssl (exits 77, skipped, without them). Standard
library only.
"""
import http.server
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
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
    # B-frames, as real films have: copied video whose first packets come without decode times (MKV) must still work.
    h264 = ["-c:v", "libx264", "-preset", "ultrafast", "-x264-params", "bframes=2", "-pix_fmt", "yuv420p", "-g", "25"]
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
    # Streams for the second half: an HLS link, the same behind a host that wants headers, and a web video's picture
    # and sound as two HLS links (what tests/fake_resolve.mjs hands out: v720, v360, sound).
    hls = ["-c", "copy", "-f", "hls", "-hls_time", "2", "-hls_playlist_type", "vod"]
    for folder in ("plain", "locked"):
        os.makedirs(os.path.join(d, folder))
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", os.path.join(d, "direct.mp4")] + hls + [os.path.join(d, folder, "film.m3u8")], check=True)
    src = os.path.join(d, "direct.mp4")
    for name, keep in (("v720", "-an"), ("v360", "-an"), ("sound", "-vn")):
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", src, keep, "-c", "copy", "-f", "hls", "-hls_time", "2",
                        "-hls_playlist_type", "vod", "-hls_segment_filename", os.path.join(d, name + "-%d.ts"), os.path.join(d, name + ".m3u8")], check=True)
    return d


REFERRER, AGENT = "https://tv.example/", "TestTV/1.0"


def serve(root, seen):
    """The streams over HTTP on 127.0.0.1. /locked/ answers 403 unless asked with the right Referer and User-Agent, as
    some IPTV hosts do; every request's path and headers are kept in seen."""
    class Handler(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **k):
            super().__init__(*a, directory=root, **k)

        def do_GET(self):
            seen.append((self.path, self.headers.get("Referer"), self.headers.get("User-Agent")))
            if self.path.startswith("/locked/") and (self.headers.get("Referer") != REFERRER or self.headers.get("User-Agent") != AGENT):
                self.send_error(403)
                return
            super().do_GET()

        def log_message(self, *a):
            pass
    class Server(http.server.ThreadingHTTPServer):
        def handle_error(self, request, address):
            pass  # a player that stops reading mid-file (a seek, a stop) isn't an error here
    server = Server(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return "http://127.0.0.1:%d" % server.server_address[1]


def iptv(home, base):
    """A made-up channel whose one stream is behind the locked host, as a fresh copy of iptv-org's list."""
    d = os.path.join(home, "iptv")
    os.makedirs(d)
    data = {"channels": [{"id": "Locked.zz", "name": "Locked Channel", "country": "ZZ", "categories": ["general"]}],
            "streams": [{"channel": "Locked.zz", "url": base + "/locked/film.m3u8", "referrer": REFERRER, "user_agent": AGENT, "quality": "360p"}],
            "countries": [{"code": "ZZ", "name": "Testland", "flag": ""}], "categories": [{"id": "general", "name": "General"}],
            "logos": [], "blocklist": []}
    for name, value in data.items():
        json.dump(value, open(os.path.join(d, name + ".json"), "w"))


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
    tv = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_cast_tv.py"), "--name", "Cast Test TV", "--no-mdns"], stdout=tv_log, stderr=subprocess.STDOUT)

    def tv_port():
        tv_log.flush()
        tv_log.seek(0)
        m = re.search(r"Cast on port (\d+)", tv_log.read())
        return m and m.group(1)
    port = wait(tv_port, 20)
    if not port:
        print("FAIL  the pretend TV didn't start: see " + tv_log.name)
        sys.exit(1)
    # The TV is given by address, on 127.0.0.1: local-network privacy and multicast-blocking networks leave that alone,
    # and nobody else on the network sees a pretend TV.
    dlna_log = open(os.path.join(work, "dlna.log"), "w+")
    dlna = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_dlna_tv.py"), "--name", "DLNA Test TV", "--no-ssdp"],
                            stdout=dlna_log, stderr=subprocess.STDOUT)

    def dlna_link():
        dlna_log.flush()
        dlna_log.seek(0)
        m = re.search(r"description at (http://\S+)", dlna_log.read())
        return m and m.group(1)
    description = wait(dlna_link, 20)
    if not description:
        print("FAIL  the pretend DLNA TV didn't start: see " + dlna_log.name)
        sys.exit(1)
    requests = []
    base = serve(files, requests)
    iptv(home, base)
    open(os.path.join(home, "config.ini"), "w").write("[General]\nwebVideo=true\n")  # as a user who turned web videos on
    resolver = os.path.join(HERE, "fake_resolve.mjs")
    web_video = os.path.exists(os.path.join(HERE, "..", "resolver", "node_modules", "bare-env", "index.js"))
    app_log = open(os.path.join(work, "app.log"), "w")
    proc = subprocess.Popen([app], env=dict(os.environ, OPENRAVE_HOME=home, OPENRAVE_CAST_DEVICE="127.0.0.1:%s:Cast Test TV;%s" % (port, description),
                                            OPENRAVE_RESOLVER=resolver, FAKE_STREAMS=base),
                            stdout=app_log, stderr=subprocess.STDOUT)
    try:
        if not wait(lambda: os.path.exists(os.path.join(home, "hooks.json")), 30):
            check(False, "the app started (hooks answered)")
            raise SystemExit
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

        def cast_button():
            """The cast button, as a user reaches it: the controls hide while something plays, so wake them first (a
            click on the picture, as a mouse move would), then click it."""
            h("click=playerView")
            time.sleep(0.3)
            return h("click=castButton")

        # Found, then connected.
        tvs = wait(lambda: [d for d in h.json("cast") if d.get("name") == "Cast Test TV" and d.get("host") == "127.0.0.1"], 20)
        check(bool(tvs), "the pretend TV shows in the list")
        # It isn't announced on the network (other people's devices would see a pretend TV): mDNS is covered by the unit
        # tests, and by running tests/fake_cast_tv.py on its own.
        if not tvs:
            raise SystemExit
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
        check(bool(wait(lambda: abs(state().get("volume", 0) - 30) < 2, 5)), "volume (the TV's own)")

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

        # The way a user does it: the player's cast button, its list, the bar as the remote, back here.
        def local():
            return h.json("state").get("player", {})
        h("file=" + os.path.join(files, "direct.mp4"))
        check(bool(wait(lambda: local().get("loaded"), 15)), "a file opens in the player")
        h("play")
        time.sleep(2)
        check(cast_button().startswith("ok"), "the cast button opens its list")
        time.sleep(0.5)
        check(h("click=castTo:Cast Test TV").startswith("ok"), "the pretend TV is in the list")
        st = wait(lambda: state().get("state") == "playing" and state(), 20) or {}
        check(bool(st) and st.get("position", 0) >= 1.5, "what's open goes to the TV, from where it was (%.1f s)" % st.get("position", -1))
        check(local().get("paused") is True, "our own player waits paused")
        h("key=Space")
        check(bool(wait(lambda: state().get("state") == "paused", 5)), "Space pauses the TV")
        h("key=Space")
        check(bool(wait(lambda: state().get("state") == "playing", 5)), "Space plays it again")
        time.sleep(1)
        at = state().get("position", 0)
        cast_button()
        time.sleep(0.5)
        h("click=castHere")
        back = wait(lambda: state().get("state") == "" and local().get("paused") is False and local(), 5) or {}  # mpv reports a moment later
        check(bool(back) and abs(back.get("position", -9) - at) < 2.5 and back.get("paused") is False,
              "This computer carries on here, playing, from the TV's spot (%.1f vs %.1f)" % (back.get("position", -1), at))

        # Streams (stage 2). The TV stays picked; each thing opened goes to it as it opens.
        cast_button()
        time.sleep(0.5)
        h("click=castTo:Cast Test TV")
        wait(lambda: state().get("state") in ("ready", "playing"), 20)

        def opened(command, server_path):
            """Open something in the player and wait until the TV plays it; what the TV saw meanwhile."""
            since = mark()
            h(command)
            st = wait(lambda: state().get("state") == "playing" and server_path in (state().get("note", "") + tv_says(since)) and state(), 30) or {}
            time.sleep(0.5)
            return st, tv_says(since)

        # A plain HLS link: the TV fetches it straight from its host; OpenRave isn't in the way.
        st, seen = opened("open=" + base + "/plain/film.m3u8", "/plain/film.m3u8")
        check(bool(st), "an HLS link plays on the TV")
        check(("loading " + base + "/plain/film.m3u8") in seen and "hls" in seen and "REFUSED" not in seen,
              "the TV fetched the link itself, as HLS")

        # A channel whose host wants headers: through OpenRave, which sends them; the TV fetches only from OpenRave.
        del requests[:]
        st, seen = opened("channel=Locked.zz", "stream.mp4")
        check(bool(st), "a channel that needs headers plays on the TV")
        check("loading http://127.0.0.1:" in seen and "/stream.mp4" in seen and "REFUSED" not in seen and "video h264, audio aac" in seen,
              "it went through OpenRave, copied into one MP4 stream")
        locked = [r for r in requests if r[0].startswith("/locked/")]
        check(bool(locked) and all(r[1] == REFERRER and r[2] == AGENT for r in locked),
              "OpenRave asked the host with its referrer and user agent (%d requests)" % len(locked))

        # A plain link the TV refuses (MKV with AC-3 sound): sent straight, refused, then through OpenRave, converted.
        st, seen = opened("open=" + base + "/ac3.mkv", "/stream.mp4")
        check(bool(st) and "sound" in st.get("note", ""), "a link the TV refused plays after all, its sound converted")
        check("REFUSED" in seen and seen.rindex("REFUSED") < seen.rindex("/stream.mp4") and "video h264, audio aac" in seen,
              "first straight (refused), then through OpenRave as MP4 with AAC")
        since = mark()
        h("cast=seek:6")
        st = wait(lambda: state().get("state") == "playing" and 6 <= state().get("position", 0) < 9 and state(), 20) or {}
        check(bool(st), "seeking it starts the relay again from there (%.1f)" % st.get("position", -1))

        # A web video: its picture and sound links merged into one stream by OpenRave.
        if web_video:
            st, seen = opened("open=dQw4w9WgXcQ", "/stream.mp4")
            check(bool(st), "a web video plays on the TV")
            check("video h264, audio aac" in seen and "REFUSED" not in seen,
                  "its separate picture and sound arrive as one MP4 stream")
            check(any(r[0].startswith("/sound") for r in requests) and any(r[0].startswith("/v720") for r in requests),
                  "OpenRave fetched both the picture and the sound")
        else:
            print("skip  web videos (the resolver's packages aren't installed)")
        cast_button()
        time.sleep(0.5)
        h("click=castHere")
        wait(lambda: state().get("state") == "", 5)

        # A DLNA TV (stage 3): the same files and streams, through UPnP. It never fetches links itself.
        def dlna_says(since):
            dlna_log.flush()
            dlna_log.seek(0)
            return dlna_log.read()[since:]

        def dlna_mark():
            dlna_log.flush()
            return os.path.getsize(dlna_log.name)
        # Nothing open in the player: picking a TV sends what's open (the session's rule), and these go by cast=file.
        h("stop")
        wait(lambda: not local().get("loaded"), 10)
        found = wait(lambda: [d for d in h.json("cast") if d.get("kind") == "dlna" and d.get("name") == "DLNA Test TV"], 15)
        check(bool(found), "the pretend DLNA TV is listed, as DLNA")
        if found:
            check(h("cast=to:" + found[0]["id"]).startswith("ok"), "connecting to it")
            check(bool(wait(lambda: state().get("state") == "ready", 15)), "it answers (ready)")

            def dlna_play(command):
                """Load something and wait until the TV has taken it (its log) and plays it (OpenRave says)."""
                since = dlna_mark()
                h(command)
                st = wait(lambda: ("<- Play" in dlna_says(since) or "REFUSED" in dlna_says(since))
                          and state().get("state") in ("playing", "failed") and state(), 30) or {}
                return st, dlna_says(since)
            st, seen = dlna_play("cast=file:" + os.path.join(files, "direct.mp4"))
            check(st.get("state") == "playing" and "HTTP 206" in seen and "DLNA.ORG_OP=01" in seen and "REFUSED" not in seen,
                  "an MP4 plays as it is, fetched with ranges and the DLNA headers")
            check("title 'direct'" in seen, "it got the title in its metadata")
            h("cast=pause")
            check(bool(wait(lambda: state().get("state") == "paused", 5)), "pause (DLNA)")
            h("cast=seek:7")  # OpenRave shows it at once; the TV's log a moment later
            check(bool(wait(lambda: abs(state().get("position", 0) - 7) < 1.5 and "Target': '0:00:07'" in dlna_says(0), 5)), "seek (DLNA)")
            h("cast=play")
            check(bool(wait(lambda: state().get("state") == "playing", 5)), "play again (DLNA)")
            h("cast=volume:65")
            check(bool(wait(lambda: abs(state().get("volume", 0) - 65) < 2 and "DesiredVolume': '65'" in dlna_says(0), 5)), "volume (DLNA)")
            st, seen = dlna_play("cast=file:" + os.path.join(files, "ac3.mkv"))
            check(st.get("state") == "playing" and st.get("note") == "" and "video h264, audio ac3" in seen and "REFUSED" not in seen,
                  "an MKV with B-frames and AC-3 is repackaged, its AC-3 kept (DLNA TVs play it)")
            st, seen = dlna_play("cast=file:" + os.path.join(files, "mpeg2.mkv"))
            check(st.get("state") == "playing" and "video" in st.get("note", "") and "video h264" in seen, "MPEG-2 is converted for it")
            since = dlna_mark()
            h("open=" + base + "/plain/film.m3u8")
            wait(lambda: state().get("state") == "playing" and "/stream.mp4" in dlna_says(since), 30)
            seen = dlna_says(since)
            check("/stream.mp4" in seen and "REFUSED" not in seen and "video h264, audio aac" in seen,
                  "an HLS link goes through OpenRave, as one MP4 stream")
            since = dlna_mark()
            h("cast=stop")
            check(bool(wait(lambda: state().get("state") == "" and "<- Stop" in dlna_says(since), 5)), "stop tells it to stop")

        # The TV disappears mid-film: on here, paused, where it was.
        h("file=" + os.path.join(files, "direct.mp4"))  # something open to send (the DLNA part left another stream open)
        wait(lambda: local().get("loaded") and local().get("name") == "direct.mp4" and local().get("position", 99) < 3, 15)
        h("player")  # the full player, with its bar: the DLNA part's stop went back to the library
        h("play")
        time.sleep(1)
        check(cast_button().startswith("ok"), "the cast button is there again")
        time.sleep(0.5)
        check(h("click=castTo:Cast Test TV").startswith("ok"), "picking the Cast TV again")
        check(bool(wait(lambda: state().get("state") == "playing", 20)), "playing on the TV before it disappears")
        time.sleep(1.5)
        at = state().get("position", 0)
        tv.kill()
        tv.wait(timeout=5)
        gone = wait(lambda: state().get("state") == "" and local().get("paused") is True and local(), 30) or {}
        check(bool(gone) and abs(gone.get("position", -9) - at) < 3, "a TV that disappears: on here, paused, from its spot (%.1f vs %.1f)"
              % (gone.get("position", -1), at))
        # A new TV on the same port, so the address the app was given still points at it.
        tv = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_cast_tv.py"), "--name", "Cast Test TV", "--no-mdns", "--port", port],
                              stdout=tv_log, stderr=subprocess.STDOUT)
        check(bool(wait(lambda: tv_says(0).count("Cast on port %s" % port) >= 2, 20)), "the TV comes back")

        # Quitting while casting asks first; Quit stops the TV.
        cast_button()
        time.sleep(0.5)
        h("click=castTo:Cast Test TV")
        wait(lambda: state().get("state") == "playing", 20)
        since = mark()
        h("close")
        time.sleep(1)
        check(proc.poll() is None, "closing the window while casting asks first")
        h("click=quitAndStop")
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            pass
        check(proc.poll() is not None and "STOP" in tv_says(since), "Quit closes the app and stops the TV")
    except SystemExit:
        pass  # a check failed that the rest needs: reported below
    finally:
        if proc.poll() is None:
            proc.kill()
        tv.terminate()
        tv.wait(timeout=5)
        dlna.terminate()
        dlna.wait(timeout=5)
    print("PASS" if not failures else "FAIL (%d): logs in %s" % (len(failures), work))
    if not failures and len(sys.argv) < 3:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
