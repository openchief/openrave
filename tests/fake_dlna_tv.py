#!/usr/bin/env python3
"""A pretend DLNA TV (a UPnP MediaRenderer) on this computer, for trying OpenRave's casting to TVs that don't speak
Cast (src/cast/DlnaClient.h) without a real one.

    python3 tests/fake_dlna_tv.py [--name "DLNA TV"] [--port N] [--mkv] [--show] [--no-ssdp]

It serves a device description and the AVTransport, RenderingControl and ConnectionManager services over HTTP, answers
SSDP searches for MediaRenderers (unless --no-ssdp: then give OpenRave its description link), and, like a TV, fetches
what it's told to play and looks at it with ffprobe, refusing what its protocol list doesn't name (MP4 with H.264 and
AAC/MP3/AC-3; --mkv adds Matroska). --show plays it in mpv. Every action is printed. Standard library only; needs
ffprobe (and mpv for --show). Ctrl+C to stop.
"""
import argparse
import http.server
import os
import re
import socket
import sys
import threading
import time
import urllib.request
import uuid
from xml.sax.saxutils import escape, unescape

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fake_cast_tv import Player, log, probe  # noqa: E402  the same probing and player as the pretend Cast TV

AVT = "urn:schemas-upnp-org:service:AVTransport:1"
RC = "urn:schemas-upnp-org:service:RenderingControl:1"
CM = "urn:schemas-upnp-org:service:ConnectionManager:1"


def description(name, udn):
    services = "".join("<service><serviceType>%s</serviceType><serviceId>urn:upnp-org:serviceId:%s</serviceId>"
                       "<controlURL>/%s/control</controlURL><eventSubURL>/%s/event</eventSubURL><SCPDURL>/%s.xml</SCPDURL></service>"
                       % (t, n, n, n, n) for t, n in ((AVT, "AVTransport"), (RC, "RenderingControl"), (CM, "ConnectionManager")))
    return ('<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion>'
            "<device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>%s</friendlyName>"
            "<manufacturer>OpenRave tests</manufacturer><modelName>Fake DLNA TV</modelName><UDN>%s</UDN><serviceList>%s</serviceList>"
            "</device></root>" % (escape(name), udn, services)).encode()


def reply(service, action, fields):
    body = "".join("<%s>%s</%s>" % (k, escape(str(v)), k) for k, v in fields.items())
    return ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
            's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body><u:%sResponse xmlns:u="%s">%s</u:%sResponse>'
            "</s:Body></s:Envelope>" % (action, service, body, action)).encode()


def fault(code, text):
    return ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><s:Fault>'
            "<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\">"
            "<errorCode>%d</errorCode><errorDescription>%s</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>"
            % (code, escape(text))).encode()


def hms(s):
    s = int(max(0, s))
    return "%d:%02d:%02d" % (s // 3600, s // 60 % 60, s % 60)


def seconds(t):
    h, m, s = t.split(":")
    return int(h) * 3600 + int(m) * 60 + float(s)


class TV:
    def __init__(self, args):
        self.args = args
        self.udn = "uuid:" + str(uuid.uuid4())
        self.player = Player(args.show)
        self.uri = ""
        self.volume, self.muted = 40, False
        self.lock = threading.Lock()

    def sink(self):
        types = ["http-get:*:video/mp4:*", "http-get:*:audio/mpeg:*"] + (["http-get:*:video/x-matroska:*"] if self.args.mkv else [])
        return ",".join(types)

    def playable(self, info):
        """As its protocol list says: MP4 (and Matroska with --mkv), H.264, AAC / MP3 / AC-3."""
        names = set(info["format"]["format_name"].split(","))
        if not names & ({"mov", "mp4", "m4a", "3gp", "3g2", "mj2"} | ({"matroska"} if self.args.mkv else set())):
            return "container " + info["format"]["format_name"]
        for s in info.get("streams", []):
            if s["codec_type"] == "video" and s["codec_name"] != "h264":
                return "video codec " + s["codec_name"]
            if s["codec_type"] == "audio" and s["codec_name"] not in ("aac", "mp3", "ac3"):
                return "audio codec " + s["codec_name"]
        return ""

    def check(self, url):
        try:
            req = urllib.request.Request(url, headers={"Range": "bytes=0-65535"})
            with urllib.request.urlopen(req, timeout=10) as r:
                data = r.read()
                log("  fetched %d bytes, HTTP %s, %s, dlna %s" % (len(data), r.status, r.headers.get("Content-Type"),
                                                                 r.headers.get("contentFeatures.dlna.org", "-")))
        except Exception as e:
            return "fetch failed: %s" % e, 0
        info = probe(url)
        if not info:
            return "ffprobe couldn't read it", 0
        streams = ", ".join("%s %s" % (s["codec_type"], s["codec_name"]) for s in info.get("streams", []))
        log("  %s, %s" % (info["format"]["format_name"], streams))
        return self.playable(info), float(info["format"].get("duration") or 0)

    def act(self, service, action, args):
        pl = self.player
        if action == "GetProtocolInfo":
            return reply(service, action, {"Source": "", "Sink": self.sink()})
        if action == "GetVolume":
            return reply(service, action, {"CurrentVolume": self.volume})
        if action == "SetVolume":
            self.volume = max(0, min(100, int(args.get("DesiredVolume", self.volume))))
            pl.command("set_property", "volume", self.volume)
            return reply(service, action, {})
        if action == "SetMute":
            self.muted = args.get("DesiredMute") in ("1", "true")
            return reply(service, action, {})
        if action == "SetAVTransportURI":
            uri = unescape(args.get("CurrentURI", ""))
            log("  loading", uri)
            why, duration = self.check(uri)
            if why:
                log("  REFUSED:", why)
                return fault(714, "Illegal MIME-type: " + why)
            meta = unescape(args.get("CurrentURIMetaData", ""), {"&quot;": '"'})  # DIDL-Lite, sent escaped
            m = re.search(r"<dc:title>(.*?)</dc:title>", meta)
            log("  title %r" % (unescape(m.group(1)) if m else ""))
            given = re.search(r'duration="([0-9:.]+)"', meta)  # the sender's, when it gives one (a stream can't say)
            self.uri = uri
            pl.reset()
            pl.url, pl.session, pl.state, pl.duration = uri, 1, "STOPPED", seconds(given.group(1)) if given else duration
            return reply(service, action, {})
        if action == "Play":
            if not self.uri:
                return fault(701, "Transition not available")
            if not pl.mpv and self.args.show:
                pl.open(self.uri, pl.position())
            pl.set_state("PLAYING")
            return reply(service, action, {})
        if action == "Pause":
            pl.set_state("PAUSED_PLAYBACK")
            return reply(service, action, {})
        if action == "Stop":
            pl.close()
            pl.set_state("STOPPED")
            pl.time = 0
            return reply(service, action, {})
        if action == "Seek":
            pl.seek(seconds(args.get("Target", "0:00:00")))
            return reply(service, action, {})
        state = self.state()
        if action == "GetTransportInfo":
            return reply(service, action, {"CurrentTransportState": state, "CurrentTransportStatus": "OK", "CurrentSpeed": "1"})
        if action == "GetPositionInfo":
            return reply(service, action, {"Track": "1", "TrackDuration": hms(pl.duration), "TrackURI": self.uri,
                                           "RelTime": hms(pl.position()), "AbsTime": "NOT_IMPLEMENTED"})
        if action == "GetMediaInfo":
            return reply(service, action, {"CurrentURI": self.uri, "MediaDuration": hms(pl.duration)})
        return fault(401, "Invalid Action")

    def state(self):
        pl = self.player
        if pl.state == "PLAYING" and pl.duration and pl.position() >= pl.duration - 0.05:  # the end: stopped by itself
            pl.state, pl.time = "STOPPED", 0
        return pl.state if pl.url else "NO_MEDIA_PRESENT"


def server(tv, port, name):
    class Handler(http.server.BaseHTTPRequestHandler):
        def send(self, code, body, kind="text/xml; charset=\"utf-8\""):
            self.send_response(code)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/description.xml":
                self.send(200, description(name, tv.udn))
            else:
                self.send(404, b"")

        def do_POST(self):
            body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace")
            service, _, action = self.headers.get("SOAPACTION", "").strip('"').partition("#")
            args = {k: v for k, v in re.findall(r"<(\w+)>(.*?)</\1>", body, re.S)}
            if action not in ("GetTransportInfo", "GetPositionInfo"):
                log("<-", action, {k: (v[:80] + "...") if len(v) > 80 else v for k, v in args.items() if k != "InstanceID"})
            with tv.lock:
                out = tv.act(service, action, args)
            self.send(500 if b"<s:Fault>" in out else 200, out)

        def log_message(self, *a):
            pass
    s = http.server.ThreadingHTTPServer(("", port), Handler)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_address[1]


def local_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("239.255.255.250", 1900))  # nothing is sent: this only picks the interface
        return s.getsockname()[0]
    finally:
        s.close()


def ssdp(tv, port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    s.bind(("", 1900))
    ip = local_ip()
    s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton("239.255.255.250") + socket.inet_aton(ip))
    location = "http://%s:%d/description.xml" % (ip, port)
    log("answering SSDP at", location)
    while True:
        data, addr = s.recvfrom(4096)
        if data.startswith(b"M-SEARCH") and b"MediaRenderer" in data:
            s.sendto(("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nLOCATION: %s\r\nST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
                      "USN: %s::urn:schemas-upnp-org:device:MediaRenderer:1\r\nSERVER: fake/1.0 UPnP/1.0\r\n\r\n" % (location, tv.udn)).encode(), addr)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--name", default="OpenRave DLNA TV")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--mkv", action="store_true", help="also take Matroska")
    ap.add_argument("--show", action="store_true", help="play it in an mpv window")
    ap.add_argument("--no-ssdp", action="store_true", help="don't answer SSDP (tests give the description link)")
    args = ap.parse_args()
    tv = TV(args)
    port = server(tv, args.port, args.name)
    log("description at http://127.0.0.1:%d/description.xml" % port)
    if not args.no_ssdp:
        threading.Thread(target=ssdp, args=(tv, port), daemon=True).start()
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        tv.player.close()


if __name__ == "__main__":
    main()
