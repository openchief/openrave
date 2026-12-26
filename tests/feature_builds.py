#!/usr/bin/env python3
"""Every optional part is left out of builds without it, not just hidden (src/app/Features.h). This builds a few
feature sets, checks that each app holds the QML types and C++ classes of its own parts and no others, and starts each
one (in a scratch home, driven through its hooks) to see that its QML loads with no errors.

    python3 tests/feature_builds.py <source dir> <work dir> [cmake args...]

The builds stay in <work dir>, so later runs only rebuild what changed. Standard library only.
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

FEATURES = ["rooms", "web-video", "cast", "library", "movies", "iptv", "available", "requests", "downloads", "voa", "extensions", "hooks"]
# Feature sets to build, hooks always on (it's how this drives them): none, the shapes people pick, and no library.
SETS = {
    "player": [],
    "rooms-iptv": ["rooms", "library", "iptv"],
    "movies-available": ["library", "movies", "available", "downloads", "voa"],
    "no-library": ["web-video", "cast", "extensions"],
}
# Types that belong to one part: in a build with it, and in no other.
OWNER = {
    "P2PBridge": "rooms", "SyncController": "rooms", "RoomDock": "rooms", "RoomPanel": "rooms",
    "LibraryView": "library", "LibraryHeader": "library", "FavoritesPage": "library", "Favorites": "library", "PauseScreen": "library",
    "TmdbClient": "movies", "MoviesPages": "movies", "BrowsePage": "movies", "TitlePage": "movies", "TrailerPlayer": "movies",
    "IptvClient": "iptv", "IptvPages": "iptv", "IptvScreen": "iptv", "ChannelTile": "iptv",
    "Recordings": "available", "AvailablePage": "available", "MediaLinks": "available", "LinkMenu": "available",
    "CastSession": "cast", "CastMenu": "cast", "CastCard": "cast",
    "Extensions": "extensions", "ExtensionLoader": "extensions",
    "Downloads": "downloads", "DownloadsPage": "downloads", "DownloadsSettings": "downloads",
    "Indexers": "voa", "VoaPage": "voa", "VoaSettings": "voa", "ReleaseList": "voa", "VoaProfilesEditor": "voa",
}
QML_TROUBLE = ("qrc:", "ReferenceError", "TypeError", "is not a type", "is not defined", "Cannot assign", "Cannot read")


def types_in(build):
    """The OpenRave module's types in a build: C++ ones (qmltypes) and QML files (qmldir), by name."""
    module = os.path.join(build, "OpenRave")
    names = set(re.findall(r'"OpenRave/(\w+) ', open(os.path.join(module, "openrave.qmltypes")).read()))
    for root, _, files in os.walk(module):
        if "qmldir" in files:
            names |= set(re.findall(r"^(\w+) \d+\.\d+ \S+\.qml$", open(os.path.join(root, "qmldir")).read(), re.M))
    return names


def app_path(build):
    for path in ("openrave.app/Contents/MacOS/openrave", "openrave.exe", "openrave"):
        if os.path.isfile(os.path.join(build, path)):
            return os.path.join(build, path)
    return None


def start(app):
    """Run the app in a scratch home until its hooks answer, ask its state, quit. Returns (why it failed or "", output)."""
    home = tempfile.mkdtemp(prefix="openrave-features-")
    out = tempfile.TemporaryFile(mode="w+")
    proc = subprocess.Popen([app], env=dict(os.environ, OPENRAVE_HOME=home), stdout=out, stderr=subprocess.STDOUT)
    why = ""
    try:
        hooks = os.path.join(home, "hooks.json")
        for _ in range(120):
            if os.path.exists(hooks) or proc.poll() is not None:
                break
            time.sleep(0.25)
        if not os.path.exists(hooks):
            why = "no hooks answered (did it start?)"
        else:
            time.sleep(1.5)  # the first frame, and the parts' Loaders
            info = json.load(open(hooks))
            s = socket.socket(socket.AF_UNIX)
            s.connect(info["socket"])
            read = s.makefile("r", encoding="utf-8").readline
            s.sendall((info["token"] + "\nstate\nquit\n").encode())
            answers = [read(), read(), read()]
            if not all(a.startswith("ok") for a in answers):
                why = "hooks said: " + " | ".join(a.strip() for a in answers)
            proc.wait(timeout=15)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        shutil.rmtree(home, ignore_errors=True)
    out.seek(0)
    return why, out.read()


def main():
    source, work, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
    can_start = os.name != "nt" and (sys.platform == "darwin" or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))
    failed = []
    for name, chosen in SETS.items():
        build = os.path.join(work, name)
        on = set(chosen) | {"hooks"}
        flags = ["-DOPENRAVE_%s=%s" % (f.upper().replace("-", "_"), "ON" if f in on else "OFF") for f in FEATURES]
        print("== %s: %s" % (name, " ".join(sorted(on))), flush=True)
        built = True
        for cmd in (["cmake", "-S", source, "-B", build, "-DCMAKE_BUILD_TYPE=Debug"] + extra + flags,
                    ["cmake", "--build", build, "--target", "openrave"]):
            done = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if done.returncode != 0:
                print(done.stdout[-4000:])
                failed.append("%s: %s failed" % (name, " ".join(cmd[:2])))
                built = False
                break
        if not built:
            continue
        types = types_in(build)
        for t, part in sorted(OWNER.items()):
            if (t in types) != (part in on):
                failed.append("%s: %s %s" % (name, t, "is in it, but %s is off" % part if t in types else "is missing"))
        if can_start:
            why, output = start(app_path(build))
            if why:
                failed.append("%s: %s" % (name, why))
            failed += ["%s: %s" % (name, l) for l in output.splitlines() if any(k in l for k in QML_TROUBLE)][:10]
    if not can_start:
        print("(no display: built and checked, not started)")
    print("\n".join(failed) if failed else "every feature set holds only its own parts, and starts cleanly")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
