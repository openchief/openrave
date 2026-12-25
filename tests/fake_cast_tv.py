#!/usr/bin/env python3
"""A pretend Cast TV on this computer, for trying OpenRave's casting (src/cast/, idea.md §7d) without a real one.

    python3 tests/fake_cast_tv.py [--name "Test TV"] [--show] [--mkv] [--video h264,vp9] [--audio aac,mp3]

It answers mDNS for _googlecast._tcp, so it shows in OpenRave's "Play on" list; speaks the Cast protocol over TLS
(a throwaway self-signed certificate, as real TVs have); and, like Google's Default Media Receiver, fetches what it's
asked to load from OpenRave's file server. It looks at the file with ffprobe and refuses containers and codecs a real
receiver wouldn't take (MP4/WebM, H.264/VP8/VP9, AAC/MP3/Opus/Vorbis/FLAC unless told otherwise), so conversion can be
tested. --show plays it in an mpv window that follows play, pause, seek and volume, and reports mpv's real position;
without it, the position is a clock. Every message is printed. Standard library only; needs openssl and ffprobe (and
mpv for --show). Ctrl+C to stop.
"""
import argparse
import json
import os
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
import uuid

CONNECTION = "urn:x-cast:com.google.cast.tp.connection"
HEARTBEAT = "urn:x-cast:com.google.cast.tp.heartbeat"
RECEIVER = "urn:x-cast:com.google.cast.receiver"
MEDIA = "urn:x-cast:com.google.cast.media"
APP = "CC1AD845"  # the Default Media Receiver
SERVICE = "_googlecast._tcp.local"
lock = threading.Lock()


def log(*parts):
    with lock:
        print(time.strftime("%H:%M:%S"), *parts, flush=True)


# ---- The Cast protocol's framing (as src/cast/CastV2Data.h): a 4-byte length, then a hand-made protobuf. ----

def varint(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | 0x80 if v else b)
        if not v:
            return bytes(out)


def frame(source, destination, ns, payload):
    def field(n, data):
        return varint(n << 3 | 2) + varint(len(data)) + data
    body = (varint(1 << 3) + varint(0) + field(2, source.encode()) + field(3, destination.encode())
            + field(4, ns.encode()) + varint(5 << 3) + varint(0) + field(6, json.dumps(payload).encode()))
    return struct.pack(">I", len(body)) + body


def read_varint(b, pos):
    v = shift = 0
    while True:
        c = b[pos]
        pos += 1
        v |= (c & 0x7F) << shift
        if not c & 0x80:
            return v, pos
        shift += 7


def decode(body):
    msg, pos = {}, 0
    while pos < len(body):
        key, pos = read_varint(body, pos)
        number, wire = key >> 3, key & 7
        if wire == 0:
            _, pos = read_varint(body, pos)
        elif wire == 2:
            n, pos = read_varint(body, pos)
            msg[number] = body[pos:pos + n]
            pos += n
        else:
            raise ValueError("wire type")
    return {"source": msg.get(2, b"").decode(), "destination": msg.get(3, b"").decode(),
            "ns": msg.get(4, b"").decode(), "payload": msg.get(6, b"")}


# ---- The TV's player: a clock, or mpv when shown. ----

class Player:
    def __init__(self, show):
        self.show = show
        self.mpv = self.ipc = None
        self.reset()

    def reset(self):
        self.url = self.content_type = self.stream_type = ""
        self.metadata = {}
        self.duration = 0.0
        self.state = "IDLE"
        self.idle_reason = None
        self.time = 0.0
        self.since = time.monotonic()
        self.session = 0

    def position(self):
        if self.mpv:
            t = self.command("get_property", "time-pos")
            if isinstance(t, (int, float)):
                return float(t)
        moved = time.monotonic() - self.since if self.state == "PLAYING" else 0
        t = self.time + moved
        return min(t, self.duration) if self.duration else t

    def set_state(self, state):
        self.time = self.position()
        self.since = time.monotonic()
        self.state = state
        self.command("set_property", "pause", state != "PLAYING")

    def seek(self, t):
        self.time = max(0.0, t)
        self.since = time.monotonic()
        self.command("seek", self.time, "absolute")

    def open(self, url, start):
        self.close()
        if not self.show:
            return
        sock = os.path.join(tempfile.mkdtemp(prefix="fake-tv-"), "mpv.sock")
        self.mpv = subprocess.Popen(["mpv", "--no-terminal", "--force-window=yes", "--title=Fake Cast TV",
                                     "--input-ipc-server=" + sock, "--start=%s" % start, "--keep-open=yes", url])
        for _ in range(50):
            if os.path.exists(sock):
                break
            time.sleep(0.1)
        self.ipc = socket.socket(socket.AF_UNIX)
        self.ipc.connect(sock)
        self.ipc.settimeout(2)
        self.ipc_file = self.ipc.makefile("r")

    def command(self, *args):
        if not self.ipc:
            return None
        try:
            rid = int(time.time() * 1000) % 100000
            self.ipc.sendall((json.dumps({"command": list(args), "request_id": rid}) + "\n").encode())
            while True:
                reply = json.loads(self.ipc_file.readline())
                if reply.get("request_id") == rid:
                    return reply.get("data")
        except (OSError, ValueError):
            return None

    def close(self):
        if self.mpv:
            self.mpv.terminate()
        self.mpv = self.ipc = None


# ---- What a Default Media Receiver plays (roughly). ----

def probe(url):
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=format_name,duration:stream=codec_type,codec_name",
                          "-of", "json", url], capture_output=True, text=True, timeout=20)
    return json.loads(out.stdout) if out.returncode == 0 else None


def playable(info, args):
    containers = {"mov", "mp4", "m4a", "3gp", "3g2", "mj2", "webm", "hls"} | ({"matroska"} if args.mkv else set())
    if not set(info["format"]["format_name"].split(",")) & containers:
        return "container " + info["format"]["format_name"]
    for s in info.get("streams", []):
        if s["codec_type"] == "video" and s["codec_name"] not in args.video.split(","):
            return "video codec " + s["codec_name"]
        if s["codec_type"] == "audio" and s["codec_name"] not in args.audio.split(","):
            return "audio codec " + s["codec_name"]
    return ""


# ---- One sender's connection. ----

class Connection(threading.Thread):
    def __init__(self, conn, tv):
        super().__init__(daemon=True)
        self.conn, self.tv = conn, tv

    def send(self, source, destination, ns, payload):
        if ns != HEARTBEAT:
            log("  ->", ns.rsplit(".", 1)[-1], json.dumps(payload)[:220])
        self.conn.sendall(frame(source, destination, ns, payload))

    def run(self):
        buffer = b""
        try:
            while True:
                data = self.conn.recv(65536)
                if not data:
                    break
                buffer += data
                while len(buffer) >= 4:
                    n = struct.unpack(">I", buffer[:4])[0]
                    if len(buffer) < 4 + n:
                        break
                    m = decode(buffer[4:4 + n])
                    buffer = buffer[4 + n:]
                    self.handle(m)
        except (OSError, ssl.SSLError, ValueError) as e:
            log("connection ended:", e)
        log("sender disconnected")

    def handle(self, m):
        p = json.loads(m["payload"] or b"{}")
        kind, rid = p.get("type"), p.get("requestId", 0)
        if m["ns"] == HEARTBEAT:
            if kind == "PING":
                self.send(m["destination"], m["source"], HEARTBEAT, {"type": "PONG"})
            return
        log("<-", m["ns"].rsplit(".", 1)[-1], m["destination"], json.dumps(p)[:220])
        tv = self.tv
        if m["ns"] == RECEIVER:
            if kind == "LAUNCH" and p.get("appId") == APP:
                tv.session = str(uuid.uuid4())
                self.send("receiver-0", m["source"], RECEIVER, {"type": "LAUNCH_STATUS", "launchRequestId": rid, "status": "USER_ALLOWED"})
            elif kind == "LAUNCH":
                self.send("receiver-0", m["source"], RECEIVER, {"type": "LAUNCH_ERROR", "requestId": rid, "reason": "NOT_FOUND"})
                return
            elif kind == "STOP":
                tv.session = None
                tv.player.close()
                tv.player.reset()
            elif kind == "SET_VOLUME":
                v = p.get("volume", {})
                tv.volume = min(1.0, max(0.0, v.get("level", tv.volume)))
                tv.muted = v.get("muted", tv.muted)
                tv.player.command("set_property", "volume", tv.volume * 100)
                tv.player.command("set_property", "mute", tv.muted)
            self.send("receiver-0", m["source"], RECEIVER, {"type": "RECEIVER_STATUS", "requestId": rid, "status": tv.receiver_status()})
            return
        if m["ns"] == MEDIA and tv.session and m["destination"] == tv.session:
            pl = tv.player
            if kind == "LOAD":
                media = p.get("media", {})
                url = media.get("contentId", "")
                log("  loading", url)
                why = tv.check(url)
                if why:
                    log("  REFUSED:", why)
                    pl.reset()
                    self.send(tv.session, m["source"], MEDIA, {"type": "LOAD_FAILED", "requestId": rid})
                    return
                for track in media.get("tracks", []):  # subtitles: fetched and checked, as the receiver shows them
                    why = tv.check_track(track)
                    if why:
                        log("  subtitles REFUSED:", why)
                pl.reset()
                tv.next_session += 1
                pl.session = tv.next_session
                pl.url, pl.content_type = url, media.get("contentType", "")
                pl.stream_type, pl.metadata = media.get("streamType", "BUFFERED"), media.get("metadata", {})
                pl.duration = float(media.get("duration") or tv.last_duration)  # the sender's, when it gives one
                pl.open(url, p.get("currentTime", 0))
                pl.seek(p.get("currentTime", 0))
                pl.set_state("PLAYING" if p.get("autoplay", True) else "PAUSED")
            elif kind == "PLAY":
                pl.set_state("PLAYING")
            elif kind == "PAUSE":
                pl.set_state("PAUSED")
            elif kind == "SEEK":
                pl.seek(p.get("currentTime", 0))
            elif kind == "STOP":
                pl.close()
                pl.reset()
            self.send(tv.session, m["source"], MEDIA, {"type": "MEDIA_STATUS", "requestId": rid, "status": tv.media_status()})


class FakeTV:
    def __init__(self, args):
        self.args = args
        self.name = args.name
        self.id = uuid.uuid4().hex
        self.session = None
        self.volume, self.muted = 0.5, False
        self.next_session = 0
        self.last_duration = 0.0
        self.last_subtitles = ""
        self.player = Player(args.show)

    def receiver_status(self):
        status = {"volume": {"controlType": "master", "level": self.volume, "muted": self.muted, "stepInterval": 0.01}}
        if self.session:
            status["applications"] = [{"appId": APP, "displayName": "Default Media Receiver", "sessionId": self.session,
                                       "transportId": self.session, "namespaces": [{"name": MEDIA}]}]
        return status

    def media_status(self):
        pl = self.player
        if not pl.session:
            return []
        t = pl.position()
        if pl.state == "PLAYING" and pl.duration and t >= pl.duration - 0.05:  # ended: back to 0, as real TVs report
            pl.state, pl.idle_reason, pl.time, t = "IDLE", "FINISHED", 0.0, 0
        s = {"mediaSessionId": pl.session, "playbackRate": 1, "playerState": pl.state, "currentTime": round(t, 3),
             "supportedMediaCommands": 274447, "volume": {"level": 1, "muted": False},
             "media": {"contentId": pl.url, "contentType": pl.content_type, "streamType": pl.stream_type,
                       "duration": pl.duration, "metadata": pl.metadata}}
        if pl.idle_reason:
            s["idleReason"] = pl.idle_reason
        return [s]

    def check_track(self, track):
        """A text track's file: WebVTT, with cues. "" if fine, else why not."""
        if track.get("type") != "TEXT" or track.get("trackContentType") != "text/vtt":
            return "not a WebVTT text track: %s" % track
        try:
            with urllib.request.urlopen(track.get("trackContentId", ""), timeout=10) as r:
                text = r.read().decode("utf-8")
        except Exception as e:
            return "fetch failed: %s" % e
        cues = [b for b in text.split("\n\n") if "-->" in b]
        if not text.startswith("WEBVTT") or not cues:
            return "not WebVTT, or no cues"
        first = cues[0].strip().split("\n")
        log("  subtitles: %d cues, first %s %r" % (len(cues), first[0], " / ".join(first[1:])[:60]))
        self.last_subtitles = text
        return ""

    def check(self, url):
        """Fetch the start of it, as a TV does, then look at it with ffprobe. "" if it plays, else why not."""
        try:
            req = urllib.request.Request(url, headers={"Range": "bytes=0-65535"})
            with urllib.request.urlopen(req, timeout=10) as r:
                data = r.read()
                log("  fetched %d bytes, HTTP %s, %s" % (len(data), r.status, r.headers.get("Content-Type")))
        except Exception as e:  # what a TV would see: it can't reach the file
            return "fetch failed: %s" % e
        info = probe(url)
        if not info:
            return "ffprobe couldn't read it"
        self.last_duration = float(info["format"].get("duration") or 0)
        streams = ", ".join("%s %s" % (s["codec_type"], s["codec_name"]) for s in info.get("streams", []))
        log("  %s, %s, %.1f s" % (info["format"]["format_name"], streams, self.last_duration))
        return playable(info, self.args)


# ---- mDNS: answer "who's a Cast device?" as a TV does. ----

def local_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("224.0.0.251", 5353))  # no packet is sent: this only picks the interface
        return s.getsockname()[0]
    finally:
        s.close()


def dns_name(n):
    return b"".join(bytes([len(l)]) + l.encode() for l in n.split(".")) + b"\0"


def rr(owner, rtype, data, ttl=120):
    return dns_name(owner) + struct.pack(">HHIH", rtype, 1, ttl, len(data)) + data


def answer(tv, port, ip):
    instance = "%s-%s.%s" % (tv.name.replace(" ", "-"), tv.id[:8], SERVICE)
    host = "fake-tv-%s.local" % tv.id[:8]
    txt = b"".join(bytes([len(e)]) + e for e in [("id=" + tv.id).encode(), ("fn=" + tv.name).encode(), b"md=Fake Cast TV"])
    records = [rr(SERVICE, 12, dns_name(instance)), rr(instance, 33, struct.pack(">HHH", 0, 0, port) + dns_name(host)),
               rr(instance, 16, txt), rr(host, 1, socket.inet_aton(ip))]
    return struct.pack(">HHHHHH", 0, 0x8400, 0, len(records), 0, 0) + b"".join(records)


def mdns(tv, port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)  # the system's own mDNS keeps 5353 too
    s.bind(("", 5353))
    ip = local_ip()
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton("224.0.0.251") + socket.inet_aton(ip))
    log("answering mDNS as %r at %s, Cast on port %d" % (tv.name, ip, port))
    while True:
        data, (addr, sport) = s.recvfrom(9000)
        if len(data) > 12 and not data[2] & 0x80 and b"\x0b_googlecast\x04_tcp\x05local\x00" in data:  # a question for us
            reply = answer(tv, port, ip)
            # Back to the asker's own port, as a question from outside 5353 wants; else to the group.
            s.sendto(reply, (addr, sport) if sport != 5353 else ("224.0.0.251", 5353))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--name", default="OpenRave Test TV")
    ap.add_argument("--port", type=int, default=0, help="the Cast port (default: any free one)")
    ap.add_argument("--no-mdns", action="store_true", help="don't announce it on the network (tests give it by address)")
    ap.add_argument("--show", action="store_true", help="play it in an mpv window")
    ap.add_argument("--mkv", action="store_true", help="also take Matroska (newer Cast devices do)")
    ap.add_argument("--video", default="h264,vp8,vp9", help="video codecs it plays")
    ap.add_argument("--audio", default="aac,mp3,opus,vorbis,flac", help="audio codecs it plays")
    args = ap.parse_args()
    tv = FakeTV(args)

    certs = tempfile.mkdtemp(prefix="fake-tv-cert-")
    key, cert = os.path.join(certs, "key.pem"), os.path.join(certs, "cert.pem")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert,
                    "-days", "1", "-subj", "/CN=fake-cast-tv"], check=True, capture_output=True)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("", args.port))
    server.listen()
    port = server.getsockname()[1]
    if args.no_mdns:
        log("not announced on the network; Cast on port %d" % port)
    else:
        threading.Thread(target=mdns, args=(tv, port), daemon=True).start()
    try:
        while True:
            conn, addr = server.accept()
            try:
                conn = context.wrap_socket(conn, server_side=True)
            except ssl.SSLError as e:
                log("TLS failed from", addr, e)
                continue
            log("sender connected from", addr[0])
            Connection(conn, tv).start()
    except KeyboardInterrupt:
        tv.player.close()


if __name__ == "__main__":
    sys.exit(main())
