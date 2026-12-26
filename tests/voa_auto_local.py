#!/usr/bin/env python3
"""VOA's automation end to end, on this computer only (a pretend Prowlarr, a libtorrent seeder here, the built-in client
offline): a monitored movie is grabbed as soon as it's added; an RSS check grabs a better release, whose import replaces
the old file; a second check grabs nothing once the profile's cutoff is met; a download nobody seeds is dropped, blocked,
and the next best grabbed; and an unmonitored title is left alone.

    python3 tests/voa_auto_local.py <the app> [work dir]

Needs a build with voa and hooks, and a Python with libtorrent's bindings (exits 77, skipped, without).
"""
import http.server
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import voa_local as v  # noqa: E402

d, lt = v.d, v.lt
ITEMS = {"movie": [], "rss": []}  # what the pretend indexer answers: (title, magnet, size, seeders)


class Prowlarr(v.FakeProwlarr):
    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        q = {k: x[0] for k, x in urllib.parse.parse_qs(url.query).items()}
        if url.path != "/1/api" or q.get("t") == "caps":
            return super().do_GET()
        if q.get("apikey") != v.KEY:
            return self.reply(401, '<error code="100" description="Invalid API Key"/>')
        items = ITEMS["rss"] if q.get("t") == "search" and not q.get("q") else \
            [i for i in ITEMS["movie"] if q.get("q", "").split(" ")[0].lower() in i[0].lower()]
        body = "".join("<item><title>%s</title><guid>%s</guid><size>%d</size><category>2000</category>"
                       '<torznab:attr name="seeders" value="%d"/><torznab:attr name="peers" value="0"/></item>'
                       % (t, m.replace("&", "&amp;"), s, seeds) for t, m, s, seeds in items)
        self.reply(200, '<?xml version="1.0"?><rss version="1.0" xmlns:torznab="http://torznab.com/schemas/2015/feed">'
                        "<channel><title>Prowlarr</title>%s</channel></rss>" % body)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    app = sys.argv[1]
    work = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="openrave-voa-auto-")
    seed, home, dl, movies = (os.path.join(work, x) for x in ("seed", "home", "dl", "lib/Movies"))
    os.makedirs(home, exist_ok=True)
    seeder = lt.session({"listen_interfaces": "127.0.0.1:0", "enable_dht": False, "enable_lsd": False,
                         "enable_upnp": False, "enable_natpmp": False})
    magnets = {}
    for name in ("Sintel.2010.720p.WEB-DL.x264-GRP", "Sintel.2010.1080p.BluRay.x264-GRP", "Old.Dead.2001.720p.WEB-DL.x264-ALIVE"):
        top = os.path.join(seed, name)
        v.write(os.path.join(top, name + ".mkv"), 2 * 1024 * 1024)
        info = v.folder_torrent(top)
        atp = lt.add_torrent_params()
        atp.ti, atp.save_path = info, seed
        atp.flags |= lt.torrent_flags.seed_mode
        seeder.add_torrent(atp)
        magnets[name] = (lt.make_magnet_uri(info) + "&x.pe=127.0.0.1:%d" % seeder.listen_port(), info.total_size())
    dead = ("Old.Dead.2001.1080p.BluRay.x264-DEAD", "magnet:?xt=urn:btih:" + os.urandom(20).hex(), 3 * 1024 * 1024, 50)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Prowlarr)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        app_port = s.getsockname()[1]
    open(os.path.join(home, "config.ini"), "w").write(
        "[voa]\nprowlarrUrl=http://127.0.0.1:%d/\nprowlarrKey=%s\nmoviesFolder=%s\n\n[downloads]\nfolder=%s\n"
        % (server.server_port, v.KEY, movies, dl))
    env = dict(os.environ, OPENRAVE_HOME=home, OPENRAVE_TORRENT_OFFLINE=str(app_port), OPENRAVE_VOA_STALL_SECONDS="20")
    if os.path.exists(os.path.join(home, "hooks.json")):
        os.remove(os.path.join(home, "hooks.json"))
    proc = subprocess.Popen([app], env=env, stdout=open(os.path.join(work, "app.log"), "a"), stderr=subprocess.STDOUT)

    def item(name, seeds=5):
        return (name, magnets[name][0], magnets[name][1], seeds)

    def imported(h, release):
        return d.wait(lambda: next((i for i in h.json("imports") if i["release"] == release and i["state"] in ("imported", "failed")), None), 90)

    try:
        d.wait(lambda: os.path.exists(os.path.join(home, "hooks.json")), 30)
        h = d.Hooks(home)
        d.check(d.wait(lambda: len(h.json("indexers")["list"]) == 1, 20) is not None, "the pretend Prowlarr's indexer")

        ITEMS["movie"] = [item("Sintel.2010.720p.WEB-DL.x264-GRP")]
        h("voa=add:movie|45745|Sintel|2010")
        first = imported(h, "Sintel.2010.720p.WEB-DL.x264-GRP")
        d.check(first is not None and first["state"] == "imported", "added and monitored: grabbed and imported by itself")
        old = os.path.join(movies, "Sintel (2010)", "Sintel (2010) WEBDL-720p.mkv")
        d.check(os.path.exists(old), "the 720p file is in")

        ITEMS["rss"] = [item("Sintel.2010.1080p.BluRay.x264-GRP")]
        h("voa=rss")
        up = imported(h, "Sintel.2010.1080p.BluRay.x264-GRP")
        d.check(up is not None and up["state"] == "imported", "RSS: a better release grabbed and imported (an upgrade)")
        d.check(os.path.exists(os.path.join(movies, "Sintel (2010)", "Sintel (2010) Bluray-1080p.mkv")) and not os.path.exists(old),
                "the upgrade replaced the 720p file VOA put there")
        d.check(len([l for l in h.json("links") if l["id"] == 45745]) == 1, "one title linked, to the new file")

        h("voa=rss")
        d.check(d.wait(lambda: any(w in h.json("indexers")["automation"] for w in ("RSS: nothing wanted", "grabbed 0")), 20) is not None,
                "RSS again: nothing grabbed once the cutoff is met (%s)" % h.json("indexers")["automation"])

        ITEMS["movie"] = [dead, item("Old.Dead.2001.720p.WEB-DL.x264-ALIVE", 3)]
        h("voa=add:movie|1001|Old Dead|2001")
        dropped = d.wait(lambda: next((i for i in h.json("imports") if i["release"] == dead[0] and i["state"] == "failed"), None), 90)
        d.check(dropped is not None and "Nobody to download from" in dropped["message"],
                "a download nobody seeds is dropped (%s)" % (dropped and dropped["message"]))
        alive = imported(h, "Old.Dead.2001.720p.WEB-DL.x264-ALIVE")
        d.check(alive is not None and alive["state"] == "imported", "and the next best is grabbed and imported")
        d.check(not any(t["id"] == dead[1][20:60] for t in h.json("torrents")["items"]), "the dead one is gone from Downloads")

        h("voa=add:movie|2002|Quiet Film|2002")
        h("voa=monitor:movie|2002|off")
        ITEMS["rss"] = [("Quiet.Film.2002.1080p.BluRay.x264-GRP", item("Sintel.2010.720p.WEB-DL.x264-GRP")[1], 1000, 5)]
        h("voa=rss")
        d.wait(lambda: "RSS" in h.json("indexers")["automation"], 20)
        d.check(not any(i["release"].startswith("Quiet.Film") for i in h.json("imports")), "an unmonitored title is left alone")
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
