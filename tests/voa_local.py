#!/usr/bin/env python3
"""VOA end to end, on this computer only: a pretend Prowlarr (its indexer list and one Torznab feed) offers a movie and
a season pack whose magnets name a libtorrent seeder here; OpenRave searches, grabs, downloads with the built-in client
(OPENRAVE_TORRENT_OFFLINE) and imports them into its Movies and Series folders. Checks the names, that they're
hardlinks of the downloads, that subtitles come along and samples don't, that the season pack is split, that they're
linked to their titles, that a scan finds a folder already there, and that the list of imports outlives a restart.

    python3 tests/voa_local.py <the app> [work dir]

Needs a build with voa and hooks, and a Python with libtorrent's bindings (exits 77, skipped, without).
"""
import http.server
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True  # no __pycache__ in the source tree
import downloads_local as d  # noqa: E402  (its libtorrent and hooks helpers; re-runs under a Python that has the bindings)

lt = d.lt
KEY = "0123456789abcdef0123456789abcdef"
RELEASES = {}  # Torznab mode -> (title, magnet, size)


class FakeProwlarr(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, code, body, kind="application/xml"):
        body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query).items()}
        if url.path == "/api/v1/indexer":
            if self.headers.get("X-Api-Key") != KEY:
                return self.reply(401, "[]", "application/json")
            return self.reply(200, json.dumps([{"id": 1, "name": "Pretend", "protocol": "torrent", "enable": True}]), "application/json")
        if url.path != "/1/api" or q.get("apikey") != KEY:
            return self.reply(401, '<error code="100" description="Invalid API Key"/>')
        if q.get("t") == "caps":
            return self.reply(200, '<caps><searching><search available="yes" supportedParams="q"/>'
                                   '<tv-search available="yes" supportedParams="q,season,ep"/>'
                                   '<movie-search available="yes" supportedParams="q,tmdbid"/></searching></caps>')
        title, magnet, size = RELEASES.get(q.get("t"), ("", "", 0))
        item = ("<item><title>%s</title><guid>%s</guid><size>%d</size><category>2000</category>"
                '<torznab:attr name="seeders" value="1"/><torznab:attr name="peers" value="0"/></item>'
                % (title, magnet.replace("&", "&amp;"), size)) if title else ""
        self.reply(200, '<?xml version="1.0"?><rss version="1.0" xmlns:torznab="http://torznab.com/schemas/2015/feed">'
                        "<channel><title>Prowlarr</title>%s</channel></rss>" % item)


def folder_torrent(top):
    fs = lt.file_storage()
    lt.add_files(fs, top)
    t = lt.create_torrent(fs)
    lt.set_piece_hashes(t, os.path.dirname(top))
    return lt.torrent_info(lt.bdecode(lt.bencode(t.generate())))


def write(path, size):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(os.urandom(size))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    app = sys.argv[1]
    work = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="openrave-voa-")
    seed, home, dl, movies, series = (os.path.join(work, x) for x in ("seed", "home", "dl", "lib/Movies", "lib/Series"))
    os.makedirs(home, exist_ok=True)

    film = os.path.join(seed, "Sintel.2010.1080p.BluRay.x264-GRP")
    write(os.path.join(film, "Sintel.2010.1080p.BluRay.x264-GRP.mkv"), 5 * 1024 * 1024)
    write(os.path.join(film, "Sintel.2010.1080p.BluRay.x264-GRP.en.srt"), 2000)
    write(os.path.join(film, "Sample", "sintel-sample.mkv"), 512 * 1024)
    pack = os.path.join(seed, "Big.Show.S01.720p.WEB-DL-GRP")
    for e in (1, 2):
        write(os.path.join(pack, "Big.Show.S01E%02d.720p.WEB-DL-GRP.mkv" % e), 3 * 1024 * 1024)
    write(os.path.join(movies, "Old Film (1999)", "Old.Film.1999.DVDRip.mkv"), 64 * 1024)  # already in the library

    seeder = lt.session({"listen_interfaces": "127.0.0.1:0", "enable_dht": False, "enable_lsd": False,
                         "enable_upnp": False, "enable_natpmp": False})
    for mode, top in (("movie", film), ("tvsearch", pack)):
        info = folder_torrent(top)
        atp = lt.add_torrent_params()
        atp.ti, atp.save_path = info, seed
        atp.flags |= lt.torrent_flags.seed_mode
        seeder.add_torrent(atp)
        RELEASES[mode] = (os.path.basename(top), lt.make_magnet_uri(info) + "&x.pe=127.0.0.1:%d" % seeder.listen_port(), info.total_size())
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeProwlarr)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        app_port = s.getsockname()[1]
    open(os.path.join(home, "config.ini"), "w").write(
        "[voa]\nprowlarrUrl=http://127.0.0.1:%d/\nprowlarrKey=%s\nmoviesFolder=%s\nseriesFolder=%s\n\n[downloads]\nfolder=%s\n"
        % (server.server_port, KEY, movies, series, dl))
    env = dict(os.environ, OPENRAVE_HOME=home, OPENRAVE_TORRENT_OFFLINE=str(app_port))
    log = open(os.path.join(work, "app.log"), "a")

    def start():
        if os.path.exists(os.path.join(home, "hooks.json")):
            os.remove(os.path.join(home, "hooks.json"))
        p = subprocess.Popen([app], env=env, stdout=log, stderr=subprocess.STDOUT)
        d.wait(lambda: os.path.exists(os.path.join(home, "hooks.json")), 30)
        return p, d.Hooks(home)

    def grab(h, search, what):
        h("voa=" + search)
        d.wait(lambda: h.json("releases")["pending"] == 0, 30)
        r = [x for x in h.json("releases")["results"] if x["matches"]]
        d.check(len(r) == 1, "%s: the pretend indexer's release matches (%s)" % (what, r and r[0]["title"]))
        if r:
            d.check(h("voa=grab:" + r[0]["key"]) == "ok voa grabbing", "%s: grabbed" % what)
        done = d.wait(lambda: next((i for i in h.json("imports") if i["release"] == (r[0]["title"] if r else "")
                                    and i["state"] in ("imported", "failed")), None), 90)
        d.check(done is not None and done["state"] == "imported", "%s: downloaded and imported (%s)" % (what, done and done["message"]))
        return done

    proc, h = start()
    try:
        d.check(d.wait(lambda: len(h.json("indexers")["list"]) == 1, 20) is not None, "the pretend Prowlarr's indexer")
        grab(h, "movie:45745|tt1727587|Sintel|2010", "movie")
        target = os.path.join(movies, "Sintel (2010)", "Sintel (2010) Bluray-1080p.mkv")
        source = os.path.join(dl, "Sintel.2010.1080p.BluRay.x264-GRP", "Sintel.2010.1080p.BluRay.x264-GRP.mkv")
        d.check(os.path.exists(target), "movie: named Movies/Sintel (2010)/Sintel (2010) Bluray-1080p.mkv")
        d.check(os.path.exists(target) and os.stat(target).st_ino == os.stat(source).st_ino, "movie: a hardlink of the download (seeding goes on)")
        d.check(os.path.exists(target[:-4] + ".en.srt"), "movie: its subtitle came along, renamed")
        d.check(os.path.isdir(os.path.dirname(target)) and not any("sample" in f.lower() for f in os.listdir(os.path.dirname(target))),
                "movie: not its sample")
        d.check(any(t["media_type"] == "movie" and t["id"] == 45745 for t in h.json("links")), "movie: linked to its title (Play works)")

        grab(h, "episode:1399|0|Big Show|1|-1", "season pack")
        season = os.path.join(series, "Big Show", "Season 01")
        got = sorted(os.listdir(season)) if os.path.isdir(season) else []
        d.check(got == ["Big Show - S01E01 WEBDL-720p.mkv", "Big Show - S01E02 WEBDL-720p.mkv"], "season pack: split into its episodes (%s)" % got)
        d.check(any(t["media_type"] == "tv" and t["id"] == 1399 for t in h.json("links")), "season pack: linked to the series")

        found = json.loads(h("voa=scan:movie")[3:])
        old = next((f for f in found if f["title"] == "Old Film"), None)
        d.check(old is not None and old["year"] == 1999 and len(old["files"]) == 1, "scan: finds a film already in the folder, title and year")
        d.check(any(f["title"] == "Sintel" for f in found), "scan: and the one just imported")

        h("quit")
        proc.wait(20)
        proc, h = start()
        d.check(len([i for i in h.json("imports") if i["state"] == "imported"]) == 2, "the imports are still listed after a restart")
        h("quit")
        proc.wait(20)
    except SystemExit:
        pass
    finally:
        if proc.poll() is None:
            proc.kill()
        server.shutdown()
    print("PASS" if not d.failures else "FAIL (%d): logs in %s" % (len(d.failures), work))
    if not d.failures and len(sys.argv) < 3:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if d.failures else 0)


if __name__ == "__main__":
    main()
