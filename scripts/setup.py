#!/usr/bin/env python3
"""Get this machine ready to build OpenRave with the given features. Run by `make build` and `make test`.

    python3 scripts/setup.py [feature ...]

Checks what those features need (a C++ compiler, CMake, Ninja, Qt 6.8+ with its QML modules, libmpv, and Node.js
and npm for the Bare-based ones). What's missing and can be installed with this system's package manager (Homebrew,
apt, dnf or pacman) is shown as one command and run only if you say yes. What can't be installed that way is
explained. Then it installs the features' Bare packages itself (npm ci in p2p/ and resolver/). Exits 1 if anything is
still missing, so make stops before the build. Without a terminal it only checks: it never installs anything.
Standard library only.
"""
import glob
import json
import os
import platform
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
QT_MIN = (6, 8)
CMAKE_MIN = (3, 21)
QML_MODULES = ["QtQuick/Controls", "QtQuick/Layouts", "QtQuick/Dialogs", "QtCore"]  # those the app imports

# Packages that provide each requirement, per package manager. None: this manager can't install it (explained instead).
PACKAGES = {
    "brew": {"compiler": None, "cmake": ["cmake"], "ninja": ["ninja"], "qt": ["qt"], "mpv": ["mpv"], "node": ["node"],
             "torrent": ["libtorrent-rasterbar"]},
    "apt": {"compiler": ["build-essential", "patchelf"], "cmake": ["cmake"], "ninja": ["ninja-build"],
            "qt": ["qt6-base-dev", "qt6-declarative-dev", "qt6-svg-dev", "qt6-svg-plugins", "qml6-module-qtquick", "qml6-module-qtquick-controls",
                   "qml6-module-qtquick-layouts", "qml6-module-qtquick-dialogs", "qml6-module-qtquick-window",
                   "qml6-module-qtcore", "qml6-module-qtqml-workerscript", "libqt6sql6-sqlite"],
            "mpv": ["libmpv-dev", "libavformat-dev", "libswresample-dev", "libswscale-dev"], "node": ["nodejs", "npm"],
            "torrent": ["libtorrent-rasterbar-dev"]},
    "dnf": {"compiler": ["gcc-c++", "patchelf"], "cmake": ["cmake"], "ninja": ["ninja-build"],
            "qt": ["qt6-qtbase-devel", "qt6-qtdeclarative-devel", "qt6-qtsvg-devel"], "mpv": ["mpv-devel", "ffmpeg-devel"],
            "node": ["nodejs", "npm"], "torrent": ["rb_libtorrent-devel"]},
    "pacman": {"compiler": ["base-devel", "patchelf"], "cmake": ["cmake"], "ninja": ["ninja"],
               "qt": ["qt6-base", "qt6-declarative", "qt6-svg"], "mpv": ["mpv"], "node": ["nodejs", "npm"],
               "torrent": ["libtorrent-rasterbar"]},
}
INSTALL = {"brew": ["brew", "install"], "apt": ["sudo", "apt", "install"], "dnf": ["sudo", "dnf", "install"],
           "pacman": ["sudo", "pacman", "-S", "--needed"]}
LABELS = {"compiler": "a C++17 compiler", "cmake": "CMake 3.21+", "ninja": "Ninja", "qt": "Qt 6.8+ (Quick, Controls, SVG, Network)",
          "mpv": "libmpv and FFmpeg's libraries", "node": "Node.js and npm",
          "torrent": "libtorrent-rasterbar (the download client)"}


def needed(features):
    """What a build with these features needs, in install order."""
    base = ["compiler", "cmake", "ninja", "qt", "mpv"]
    return base + (["node"] if set(features) & {"rooms", "web-video", "extensions"} else []) \
        + (["torrent"] if "downloads" in features else [])


def bare_packages(features, installed=()):
    """The Bare packages (folders under the source tree) these features need. Extensions only need the Bare runtime,
    which either package brings: one already installed will do, else p2p."""
    out = []
    if "rooms" in features:
        out.append("p2p")
    if "web-video" in features:
        out.append("resolver")
    if "extensions" in features and not out and not set(installed) & {"p2p", "resolver"}:
        out.append("p2p")
    return out


def install_plan(missing, manager):
    """(command, fixable, unfixable): one install command for what this manager provides, and the rest."""
    table = PACKAGES.get(manager, {})
    packages, unfixable = [], []
    for need in missing:
        names = table.get(need)
        if names:
            packages += [p for p in names if p not in packages]
        else:
            unfixable.append(need)
    command = INSTALL[manager] + packages if packages else None
    return command, [n for n in missing if n not in unfixable], unfixable


def version(text):
    m = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", text or "")
    return tuple(int(x) for x in m.groups(default="0")) if m else None


def run(command):
    try:
        return subprocess.run(command, capture_output=True, text=True, timeout=30).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def system():
    s = platform.system()
    return "darwin" if s == "Darwin" else "linux" if s == "Linux" else "windows" if s.startswith(("Windows", "MINGW", "MSYS", "CYGWIN")) else s.lower()


def package_manager(os_name):
    if os_name == "darwin":
        return "brew" if shutil.which("brew") else None
    if os_name == "linux":
        for manager, tool in (("apt", "apt-get"), ("dnf", "dnf"), ("pacman", "pacman")):
            if shutil.which(tool):
                return manager
    return None


def qt_tools():
    """Where to ask Qt for its version: CMAKE_PREFIX_PATH first (a Qt from the online installer), then Homebrew's,
    then PATH."""
    dirs = [os.path.join(p, "bin") for p in os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep) if p]
    if shutil.which("brew"):
        prefix = run(["brew", "--prefix", "qt"])
        if prefix:
            dirs.append(os.path.join(prefix, "bin"))
    for d in dirs:
        for tool in ("qtpaths6", "qtpaths", "qmake6", "qmake"):
            if os.access(os.path.join(d, tool), os.X_OK):
                yield os.path.join(d, tool)
    for tool in ("qtpaths6", "qtpaths", "qmake6", "qmake"):
        if shutil.which(tool):
            yield shutil.which(tool)


def check_qt():
    """(ok, detail)."""
    for tool in qt_tools():
        flag = "--query" if "qtpaths" in os.path.basename(tool) else "-query"
        found = version(run([tool, flag, "QT_VERSION"]))
        if not found or found[0] != 6:
            continue
        if found[:2] < QT_MIN:
            return False, "Qt %d.%d.%d found (%s), but OpenRave needs 6.8 or newer" % (found + (tool,))
        qml = run([tool, flag, "QT_INSTALL_QML"])
        lacking = [m for m in QML_MODULES if qml and not os.path.isdir(os.path.join(qml, m))]
        if lacking:
            return False, "Qt %d.%d is there but lacks QML modules: %s" % (found[0], found[1], ", ".join(lacking))
        return True, "Qt %d.%d.%d" % found
    return False, "no Qt 6 found"


def check(need, os_name):
    """(ok, detail) for one requirement."""
    if need == "compiler":
        if os_name == "darwin":
            ok = run(["xcode-select", "-p"]) != "" and shutil.which("clang++") is not None
            return ok, "Xcode command line tools" if ok else "no Xcode command line tools (the compiler)"
        found = next((c for c in ("c++", "g++", "clang++", "cl") if shutil.which(c)), None)
        return found is not None, found or "no C++ compiler"
    if need == "cmake":
        found = version(run(["cmake", "--version"])) if shutil.which("cmake") else None
        if found and found[:2] < CMAKE_MIN:
            return False, "CMake %d.%d.%d is too old (3.21+)" % found
        return found is not None, ("CMake %d.%d.%d" % found) if found else "no CMake"
    if need == "ninja":
        return shutil.which("ninja") is not None, "Ninja" if shutil.which("ninja") else "no Ninja"
    if need == "qt":
        return check_qt()
    if need == "mpv":  # what CMake looks for: mpv/render_gl.h
        prefixes = ["/opt/homebrew", "/usr/local", "/usr"] + [p for p in os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep) if p]
        if shutil.which("brew"):
            prefixes.append(run(["brew", "--prefix", "mpv"]))
        def found(header):
            return any(os.path.isfile(os.path.join(p, "include", header)) for p in prefixes if p) \
                or bool(glob.glob("/usr/include/*/" + header))
        if not found("mpv/render_gl.h"):
            return False, "no libmpv (mpv/render_gl.h)"
        # FFmpeg's, which libmpv is built on: recordings are cut to start at a keyframe (RecordingTrim)
        if not found("libavformat/avformat.h"):
            return False, "no FFmpeg headers (libavformat/avformat.h)"
        return True, "libmpv"
    if need == "torrent":  # what CMake looks for: LibtorrentRasterbarConfig.cmake, with the headers beside it
        prefixes = ["/opt/homebrew", "/usr/local", "/usr"] + [p for p in os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep) if p]
        ok = any(os.path.isfile(os.path.join(p, "include", "libtorrent", "session.hpp")) for p in prefixes) \
            or bool(glob.glob("/usr/include/*/libtorrent/session.hpp"))
        return ok, "libtorrent" if ok else "no libtorrent-rasterbar (libtorrent/session.hpp)"
    if need == "node":
        ok = shutil.which("node") is not None and shutil.which("npm") is not None
        return ok, ("Node.js %s" % run(["node", "--version"])) if ok else "no Node.js and npm"
    return False, need


def advice(need, os_name, manager, detail):
    """What to tell someone when their package manager can't fix this requirement."""
    if os_name == "windows":
        return {"compiler": "Install Visual Studio 2022 (or its Build Tools) with \"Desktop development with C++\", and run make from Git Bash or MSYS2 started in its x64 Native Tools prompt.",
                "cmake": "CMake comes with Visual Studio's C++ workload: run make from its developer prompt.",
                "ninja": "Ninja comes with Visual Studio's C++ workload: run make from its developer prompt.",
                "qt": "Install Qt 6.8+ for MSVC 2022 64-bit with the Qt online installer (qt.io/download), then set CMAKE_PREFIX_PATH to it, e.g. C:\\Qt\\6.8.3\\msvc2022_64.",
                "mpv": "Get a mpv-dev build (e.g. github.com/shinchiro/mpv-winbuild-cmake/releases) and an FFmpeg shared build with its headers; see docs/build.md, Windows.",
                "node": "Install Node.js LTS from nodejs.org.",
                "torrent": "Install libtorrent-rasterbar with vcpkg (vcpkg install libtorrent) and add it to CMAKE_PREFIX_PATH; see docs/build.md, Windows."}[need]
    if need == "compiler" and os_name == "darwin":
        return "run: xcode-select --install   (Apple's installer opens; finish it, then run make again)"
    if need == "qt" and "needs 6.8" in detail:
        newer = "brew upgrade qt (and leave CMAKE_PREFIX_PATH unset), or " if manager == "brew" else ""
        return ("the Qt found is too old. Get Qt 6.8+: %sthe Qt online installer (qt.io/download), then run make with "
                "CMAKE_PREFIX_PATH set to it, e.g. CMAKE_PREFIX_PATH=~/Qt/6.8.3/gcc_64 make build" % newer)
    if manager is None and os_name == "darwin":
        return "install Homebrew (brew.sh), then run make again: it can install the rest"
    if manager is None:
        return "no supported package manager (apt, dnf, pacman) here: install it yourself (docs/build.md lists the packages)"
    return "install it yourself (docs/build.md)"


def ask(question):
    if not sys.stdin.isatty():
        return False
    try:
        return input(question + " [y/N] ").strip().lower() in ("y", "yes")
    except EOFError:
        return False


def current(locked, installed):
    """Whether node_modules matches the lock file: every package it requires is installed at the locked version.
    Optional ones (the Bare runtime for other systems) are skipped by npm, so they don't count. Both are the
    "packages" maps of package-lock.json and of node_modules/.package-lock.json, which npm writes on each install."""
    return all(installed.get(path, {}).get("version") == entry.get("version")
               for path, entry in locked.items() if path and not entry.get("optional"))


def npm_ci(package):
    """Install a Bare package's dependencies unless they're current."""
    folder = os.path.join(ROOT, package)
    try:
        with open(os.path.join(folder, "package-lock.json")) as f:
            locked = json.load(f).get("packages", {})
        with open(os.path.join(folder, "node_modules", ".package-lock.json")) as f:
            installed = json.load(f).get("packages", {})
        up_to_date = current(locked, installed)
    except (OSError, ValueError):
        up_to_date = False  # not installed yet, or unreadable: install
    if up_to_date:
        print("  ok      %s/ Bare packages" % package)
        return True
    print("  installing %s/ Bare packages (npm ci --prefix %s)..." % (package, package), flush=True)
    return subprocess.run(["npm", "ci", "--prefix", folder, "--no-audit", "--no-fund"]).returncode == 0


def main(features):
    os_name = system()
    manager = package_manager(os_name)
    print("Checking what this build needs (%s)..." % (" ".join(features) or "just the player"))
    for attempt in (1, 2):  # after installing, look again
        results = {need: check(need, os_name) for need in needed(features)}
        for need, (ok, detail) in results.items():
            print("  %s %s" % ("ok     " if ok else "MISSING", detail))
        missing = [n for n, (ok, _) in results.items() if not ok]
        if not missing:
            break
        command, fixable, unfixable = install_plan(missing, manager) if manager else (None, [], list(missing))
        if "qt" in fixable and "needs 6.8" in results["qt"][1]:  # installed but too old: the packages have nothing newer
            fixable.remove("qt")
            unfixable.append("qt")
            command = install_plan(fixable, manager)[0] if fixable else None
        if attempt == 1 and command:
            print("\nMissing, and %s can install it: %s" % (manager, ", ".join(LABELS[n] for n in fixable)))
            print("  " + " ".join(command))
            if manager == "dnf" and "mpv" in fixable:
                print("  (Fedora: mpv-devel comes from RPM Fusion; enable it first if this fails: rpmfusion.org)")
            if ask("Run it now?"):
                if subprocess.run(command).returncode != 0:
                    print("The install didn't finish; see its messages above.")
                print()
                continue
            print("Not installed.")
        print("\nStill needed before OpenRave can build:")
        for need in unfixable:
            print("  - %s: %s" % (LABELS[need], advice(need, os_name, manager, results[need][1])))
        if command:
            print("  - %s: install with  %s" % (", ".join(LABELS[n] for n in fixable), " ".join(command)))
        print("Then run make again.")
        return 1

    installed = [p for p in ("p2p", "resolver") if os.path.isdir(os.path.join(ROOT, p, "node_modules"))]
    for package in bare_packages(features, installed):
        if not npm_ci(package):
            print("\nnpm couldn't install %s/ (see above). Check your network, then run make again." % package)
            return 1
    print("Ready to build.\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
