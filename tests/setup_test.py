"""Checks the build's requirement rules (scripts/setup.py): what each feature needs, what each system can install, and
when the Bare packages count as installed. Nothing here runs a package manager. Run by ctest, or directly."""
import os
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True  # no __pycache__ in the source tree
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import setup  # noqa: E402
from setup import bare_packages, current, install_plan, needed, version  # noqa: E402

# What a build needs: Node.js only for the features that run on Bare.
assert needed([]) == ["compiler", "cmake", "ninja", "qt", "mpv"]
assert needed(["library", "iptv", "hooks"]) == needed([])
assert needed(["rooms"])[-1] == "node" and needed(["extensions"])[-1] == "node"
assert needed(["library", "downloads"])[-1] == "torrent" and "node" not in needed(["library", "downloads"])

# The Bare packages: rooms -> p2p, web videos -> resolver, extensions take whichever is there (else p2p).
assert bare_packages(["rooms", "web-video"]) == ["p2p", "resolver"]
assert bare_packages(["extensions"]) == ["p2p"]
assert bare_packages(["extensions"], installed=["resolver"]) == []
assert bare_packages(["web-video", "extensions"]) == ["resolver"]
assert bare_packages(["library"]) == []

# One install command per system; what it can't install is left to explain.
command, fixable, unfixable = install_plan(["ninja", "node"], "brew")
assert command == ["brew", "install", "ninja", "node"] and fixable == ["ninja", "node"] and unfixable == []
command, fixable, unfixable = install_plan(["compiler", "mpv"], "brew")  # the Mac compiler comes from Apple
assert command == ["brew", "install", "mpv"] and unfixable == ["compiler"]
command, _, _ = install_plan(["compiler", "node"], "apt")
assert command == ["sudo", "apt", "install", "build-essential", "patchelf", "nodejs", "npm"]
assert install_plan(["compiler"], "brew")[0] is None  # nothing to run
assert install_plan(["qt"], "pacman")[0] == ["sudo", "pacman", "-S", "--needed", "qt6-base", "qt6-declarative", "qt6-svg"]

# Versions as the tools print them.
assert version("cmake version 3.21.0") == (3, 21, 0)
assert version("6.8") == (6, 8, 0)
assert version("no version here") is None

# node_modules is current when every required package is at its locked version; other systems' optional ones don't count.
locked = {"": {}, "node_modules/a": {"version": "1.0.0"},
          "node_modules/bare-runtime-linux-x64": {"version": "1.2.0", "optional": True}}
assert current(locked, {"node_modules/a": {"version": "1.0.0"}})
assert not current(locked, {"node_modules/a": {"version": "0.9.0"}})  # an older install
assert not current(locked, {})  # nothing installed

# A fresh clone has a lock file but no node_modules: that must install, not count as current.
with tempfile.TemporaryDirectory() as root:
    os.mkdir(os.path.join(root, "p2p"))
    with open(os.path.join(root, "p2p", "package-lock.json"), "w") as f:
        f.write('{"packages": {"": {}, "node_modules/a": {"version": "1.0.0"}}}')
    ran = []
    setup.ROOT, setup.subprocess.run = root, lambda cmd, **_: ran.append(cmd) or subprocess.CompletedProcess(cmd, 0)
    assert setup.npm_ci("p2p") and ran and ran[0][:2] == ["npm", "ci"]
print("setup: ok")
