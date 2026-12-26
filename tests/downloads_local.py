#!/usr/bin/env python3
"""The download client end to end, on this computer only. Built in: a libtorrent seeder here serves files it made up,
OpenRave downloads them from a magnet that names that seeder (x.pe) and from a .torrent file, with the DHT, trackers
and the router off (OPENRAVE_TORRENT_OFFLINE). Checks the file arrives whole, pause and resume, that torrents come back
after a restart, and remove with its files. Then the same through a pretend qBittorrent (its Web API, here): login,
add with our category and limits, the list, pause, remove, and a wrong password.

    python3 tests/downloads_local.py <the app> [work dir]

Needs a build with downloads and hooks, and a Python with libtorrent's bindings (Homebrew's libtorrent-rasterbar has
them; exits 77, skipped, without).
"""
import hashlib
import http.server
import json
import threading
import urllib.parse
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import warnings

warnings.simplefilter("ignore", DeprecationWarning)  # the bindings' older calls, kept because every version has them
try:
    import libtorrent as lt
except ImportError:  # the bindings come with a particular Python: try those
    for py in ("/opt/homebrew/bin/python3", "/usr/local/bin/python3", "/usr/bin/python3"):
        if os.path.exists(py) and os.path.realpath(py) != os.path.realpath(sys.executable) \
                and subprocess.run([py, "-c", "import libtorrent"], capture_output=True).returncode == 0:
            os.execv(py, [py] + sys.argv)
    print("skipped: no Python with libtorrent's bindings")
    sys.exit(77)

failures = []


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    if not ok:
        failures.append(what)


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


class FakeQbt(http.server.BaseHTTPRequestHandler):
    """qBittorrent's Web API v2, as much as OpenRave uses: one user, torrents in categories, a log of what was asked."""
    password = "secret"
    torrents = [{"hash": "1" * 40, "name": "Someone else's torrent", "category": "", "state": "uploading"}]
    asked = []

    def log_message(self, *args):
        pass

    def reply(self, code, body=b"", cookie=None):
        self.send_response(code)
        if cookie:
            self.send_header("Set-Cookie", cookie)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def form(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if self.headers.get("Content-Type", "").startswith("multipart/form-data"):
            boundary = self.headers["Content-Type"].split("boundary=")[1].strip('"').encode()
            fields = {}
            for part in body.split(b"--" + boundary)[1:-1]:
                head, _, value = part.strip(b"\r\n").partition(b"\r\n\r\n")
                fields[head.split(b'name="')[1].split(b'"')[0].decode()] = value.decode(errors="replace")
            return fields
        return {k: v[0] for k, v in urllib.parse.parse_qs(body.decode()).items()}

    def authed(self):
        return "SID=ok" in self.headers.get("Cookie", "")

    def do_GET(self):
        url = urllib.parse.urlparse(self.path)
        if url.path == "/api/v2/app/webapiVersion":
            return self.reply(200, b"2.11.4")
        if not self.authed():
            return self.reply(403, b"Forbidden")
        if url.path == "/api/v2/torrents/info":
            category = urllib.parse.parse_qs(url.query).get("category", [None])[0]
            items = [dict(t, progress=0.5, size=1000, completed=500, dlspeed=100, upspeed=0, eta=5, num_seeds=1,
                          num_leechs=2, ratio=0.0, save_path="/remote/downloads", content_path="")
                     for t in FakeQbt.torrents if category is None or t["category"] == category]
            return self.reply(200, json.dumps(items).encode())
        self.reply(404)

    def do_POST(self):
        path, fields = urllib.parse.urlparse(self.path).path, self.form()
        FakeQbt.asked.append((path, fields))
        if path == "/api/v2/auth/login":
            ok = fields.get("password") == FakeQbt.password
            # As qBittorrent 5: 204 when in, 401 when not
            return self.reply(204, b"", "SID=ok; path=/") if ok else self.reply(401, b"Fails.")
        if not self.authed():
            return self.reply(403, b"Forbidden")
        if path == "/api/v2/torrents/add":
            xt = urllib.parse.parse_qs(urllib.parse.urlparse(fields["urls"]).query)["xt"][0]
            FakeQbt.torrents.append({"hash": xt.split(":")[-1].lower(), "name": "Added Film", "category": fields.get("category"),
                                     "state": "downloading"})
            return self.reply(200, b"Ok.")
        if path in ("/api/v2/torrents/stop", "/api/v2/torrents/start"):
            for t in FakeQbt.torrents:
                if t["hash"] == fields["hashes"]:
                    t["state"] = "stoppedDL" if path.endswith("stop") else "downloading"
            return self.reply(200)
        if path == "/api/v2/torrents/delete":
            FakeQbt.torrents = [t for t in FakeQbt.torrents if t["hash"] != fields["hashes"]]
            return self.reply(200)
        self.reply(200)  # createCategory, setShareLimits


def options(start, quit, home, folder, magnet):
    """Options from config.ini, as someone editing it by hand would set them: a speed limit holds, seeding off stops a
    finished torrent at once, and the debug log is written."""
    log = os.path.join(home, "downloads", "client.log")
    if os.path.exists(log):
        os.remove(log)
    open(os.path.join(home, "config.ini"), "w").write(
        "[downloads]\nfolder=%s\ndownloadLimit=256\nlimitLocal=true\nseeding=false\ndebugLog=true\nmaxActiveDownloads=0\n" % folder)  # 0: out of range, so 3
    proc, h = start()
    try:
        t0 = time.time()
        check(h("torrent=add:" + magnet) == "ok torrent added", "options: a torrent added under a 256 KB/s limit")
        fastest = [0]

        def done():
            t = next((t for t in h.json("torrents")["items"] if t["name"] == "Slow File.mkv"), None)
            if t:
                fastest[0] = max(fastest[0], t["down"])
            return t if t and t["progress"] == 1 else None
        slow = wait(done, 90)
        took = time.time() - t0
        check(slow is not None and took >= 9, "options: 3 MB at 256 KB/s takes its time (%.0f s)" % took)
        check(fastest[0] <= 400 * 1024, "options: never much over the limit (fastest %d KB/s)" % (fastest[0] // 1024))
        check(wait(lambda: next((t for t in h.json("torrents")["items"] if t["name"] == "Slow File.mkv" and t["state"] == "done"), None), 10)
              is not None, "options: seeding off, it's Done as soon as it's downloaded")
        text = open(log).read() if os.path.exists(log) else ""
        check("libtorrent" in text and "add " in text, "options: the debug log is written, with libtorrent's lines")
        check("qbtPassword" not in text and "apikey" not in text, "options: and holds no passwords or keys")
        quit(proc, h)
    finally:
        if proc.poll() is None:
            proc.kill()


def qbittorrent(start, quit, home, app_port):
    """The same client through the pretend qBittorrent: what OpenRave sends it and shows of it."""
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeQbt)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d/" % server.server_port
    config = "[downloads]\nclient=qbittorrent\nqbtUrl=%s\nqbtUser=admin\nqbtPassword=%s\nratioLimit=2\nseedDays=3\ndownloadLimit=100\nsequential=true\n"
    open(os.path.join(home, "config.ini"), "w").write(config % (base, "wrong"))
    proc, h = start()
    try:
        check(h is not None and wait(lambda: "refused the login" in h.json("torrents").get("problem", ""), 10),
              "qBittorrent: a wrong password says so")
        time.sleep(5)  # a few polls: qBittorrent bans an address after a handful of wrong passwords
        check(sum(p == "/api/v2/auth/login" for p, _ in FakeQbt.asked) == 1, "qBittorrent: a refused password isn't tried again")
        quit(proc, h)
        open(os.path.join(home, "config.ini"), "w").write(config % (base, FakeQbt.password))
        proc, h = start()
        magnet = "magnet:?xt=urn:btih:" + "AB" * 20 + "&dn=Added+Film"
        answer = h("torrent=add:" + magnet)  # at once: before the login is through, so it waits for it
        check(answer == "ok torrent added", "qBittorrent: a magnet added while connecting (%s)" % answer)
        added = wait(lambda: next(iter(h.json("torrents")["items"]), None), 10)
        listed = h.json("torrents")
        check(listed["client"] == "qbittorrent" and listed["problem"] == ""
              and [t["id"] for t in listed["items"]] == ["ab" * 20], "qBittorrent: connects, and lists only its own category")
        sent = next((f for p, f in FakeQbt.asked if p == "/api/v2/torrents/add"), {})
        check(sent.get("dlLimit") == str(100 * 1024) and sent.get("upLimit") == "0" and sent.get("sequentialDownload") == "true",
              "qBittorrent: sent with our speed limits and download order")
        check(sent.get("category") == "openrave" and sent.get("ratioLimit") == "2" and sent.get("seedingTimeLimit") == str(3 * 24 * 60),
              "qBittorrent: sent with our category and seeding limits")
        check(added is not None and added["id"] == "ab" * 20 and added["state"] == "downloading" and added["peers"] == 2,
              "qBittorrent: listed with its state and peers")
        h("torrent=pause:" + "ab" * 20)
        check(wait(lambda: h.json("torrents")["items"][0]["state"] == "paused", 10), "qBittorrent: pause (stop, Web API 2.11)")
        h("torrent=pause:" + "1" * 40)
        check(not any(f.get("hashes") == "1" * 40 for _, f in FakeQbt.asked), "qBittorrent: never touches a torrent not ours")
        h("torrent=remove:%s:delete" % ("ab" * 20))
        check(wait(lambda: h.json("torrents")["items"] == [], 10)
              and any(p == "/api/v2/torrents/delete" and f.get("deleteFiles") == "true" for p, f in FakeQbt.asked),
              "qBittorrent: remove with its files")
        quit(proc, h)
    finally:
        if proc.poll() is None:
            proc.kill()
        server.shutdown()


def make_torrent(path):
    fs = lt.file_storage()
    lt.add_files(fs, path)
    t = lt.create_torrent(fs)  # the deprecated form: the one every version of the bindings has
    lt.set_piece_hashes(t, os.path.dirname(path))
    return lt.bencode(t.generate())


def digest(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest() if os.path.exists(path) else None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    app = sys.argv[1]
    work = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="openrave-downloads-")
    src, home, folder = (os.path.join(work, d) for d in ("seed", "home", "downloads"))
    for d in (src, home):
        os.makedirs(d, exist_ok=True)

    # Two made-up files and their torrents, seeded from here only.
    files, torrents = {}, {}
    for name, size in (("Test Film.mkv", 6 * 1024 * 1024), ("Second File.mkv", 2 * 1024 * 1024), ("Slow File.mkv", 3 * 1024 * 1024)):
        path = os.path.join(src, name)
        open(path, "wb").write(os.urandom(size))
        files[name] = path
        torrents[name] = make_torrent(path)
    open(os.path.join(work, "second.torrent"), "wb").write(torrents["Second File.mkv"])
    seeder = lt.session({"listen_interfaces": "127.0.0.1:0", "enable_dht": False, "enable_lsd": False,
                         "enable_upnp": False, "enable_natpmp": False})
    infos, handles = {}, {}
    for name, data in torrents.items():
        atp = lt.add_torrent_params()
        atp.ti = infos[name] = lt.torrent_info(lt.bdecode(data))
        atp.save_path = src
        atp.flags |= lt.torrent_flags.seed_mode
        handles[name] = seeder.add_torrent(atp)
    peer = "127.0.0.1:%d" % seeder.listen_port()
    magnet = lt.make_magnet_uri(infos["Test Film.mkv"]) + "&x.pe=" + peer

    open(os.path.join(home, "config.ini"), "w").write("[downloads]\nfolder=%s\n" % folder)
    with socket.socket() as s:  # a free port for the app, so the seeder can reach it for the .torrent (no x.pe there)
        s.bind(("127.0.0.1", 0))
        app_port = s.getsockname()[1]
    env = dict(os.environ, OPENRAVE_HOME=home, OPENRAVE_TORRENT_OFFLINE=str(app_port))
    log = open(os.path.join(work, "app.log"), "a")

    def start():
        p = subprocess.Popen([app], env=env, stdout=log, stderr=subprocess.STDOUT)
        if not wait(lambda: os.path.exists(os.path.join(home, "hooks.json")), 30):
            p.kill()
            return p, None
        return p, Hooks(home)

    def quit(p, h):
        h("quit")
        try:
            p.wait(timeout=15)
        except subprocess.TimeoutExpired:
            p.kill()
        wait(lambda: not os.path.exists(os.path.join(home, "hooks.json")), 5)

    proc, h = start()
    try:
        check(h is not None, "the app started (hooks answered)")
        if h is None:
            raise SystemExit
        check(h("torrent=add:magnet:?dn=nothing").startswith("error torrent: That isn't a magnet link"), "a magnet without a hash is refused")
        check(h("torrent=add:" + os.path.join(work, "missing.torrent")).startswith("error torrent:"), "a missing .torrent is refused")

        check(h("torrent=add:" + magnet) == "ok torrent added", "a magnet is added")
        check(h("torrent=add:" + magnet).startswith("error torrent: That torrent is already"), "the same magnet twice is refused")
        film = wait(lambda: next((t for t in h.json("torrents").get("items", []) if t["name"] == "Test Film.mkv"
                                  and t["state"] == "seeding"), None), 60)
        check(film is not None, "the magnet downloads, then seeds")
        if film is None:
            print(h("torrents"))
            raise SystemExit
        got = os.path.join(folder, "Test Film.mkv")
        check(digest(got) == digest(files["Test Film.mkv"]), "the file arrived whole in the download folder")
        check(film["path"] == got and film["size"] == 6 * 1024 * 1024 and film["progress"] == 1, "its path, size and progress")
        film_id = film["id"]

        h("torrent=pause:" + film_id)
        check(wait(lambda: any(t["id"] == film_id and t["state"] == "paused" for t in h.json("torrents")["items"]), 10), "pause")
        h("torrent=resume:" + film_id)
        check(wait(lambda: any(t["id"] == film_id and t["state"] == "seeding" for t in h.json("torrents")["items"]), 10), "resume")

        check(h("torrent=add:" + os.path.join(work, "second.torrent")) == "ok torrent added", "a .torrent file is added")
        handles["Second File.mkv"].connect_peer(("127.0.0.1", app_port))
        second = wait(lambda: next((t for t in h.json("torrents")["items"] if t["name"] == "Second File.mkv" and t["state"] == "seeding"), None), 60)
        check(second is not None and digest(os.path.join(folder, "Second File.mkv")) == digest(files["Second File.mkv"]),
              "the .torrent downloads whole")
        check([t["name"] for t in h.json("torrents")["items"]][:2] == ["Second File.mkv", "Test Film.mkv"], "newest first")

        # A restart keeps both, without asking anyone: the files are checked from disk.
        quit(proc, h)
        check(len([f for f in os.listdir(os.path.join(home, "downloads")) if f.endswith(".resume")]) == 2, "both saved on quit")
        proc, h = start()
        check(h is not None, "the app started again")
        if h is None:
            raise SystemExit
        back = wait(lambda: len([t for t in h.json("torrents")["items"] if t["progress"] == 1 and t["state"] == "seeding"]) == 2, 30)
        check(back, "both torrents are back after a restart, complete")
        check([t["name"] for t in h.json("torrents")["items"]] == ["Second File.mkv", "Test Film.mkv"], "still newest first")

        h("torrent=remove:%s:delete" % film_id)
        check(wait(lambda: all(t["id"] != film_id for t in h.json("torrents")["items"]), 10), "remove takes it off the list")
        check(wait(lambda: not os.path.exists(got), 10), "remove with delete deletes its file")
        check(not os.path.exists(os.path.join(home, "downloads", film_id + ".resume")), "and forgets it")
        check(os.path.exists(os.path.join(folder, "Second File.mkv")), "the other torrent's file stays")
        quit(proc, h)
        options(start, quit, home, folder, lt.make_magnet_uri(infos["Slow File.mkv"]) + "&x.pe=" + peer)
        qbittorrent(start, quit, home, app_port)
    except SystemExit:
        pass
    finally:
        if proc.poll() is None:
            proc.kill()
    print("PASS" if not failures else "FAIL (%d): logs in %s" % (len(failures), work))
    if not failures and len(sys.argv) < 3:
        shutil.rmtree(work, ignore_errors=True)
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
