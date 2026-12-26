"""Checks the feature menu's selection rules (scripts/choose_features.py). Run by ctest, or directly."""
import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ in the source tree
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
from choose_features import ordered, toggle  # noqa: E402

FEATURES = ["rooms", "web-video", "library", "iptv", "available", "requests"]

assert toggle(set(), "rooms") == {"rooms"}
assert toggle({"rooms"}, "rooms") == set()
assert toggle(set(), "iptv") == {"iptv", "library"}  # a section brings its library
assert toggle(set(), "movies") == {"movies", "library"}  # movies is a section too
assert toggle({"library", "iptv", "requests", "rooms"}, "library") == {"rooms"}  # and leaves with it
assert toggle({"library", "iptv"}, "iptv") == {"library"}  # dropping a section keeps the library
assert toggle(set(), "voa") == {"voa", "movies", "downloads", "available", "library"}  # what it needs, and their library
assert toggle({"voa", "movies", "downloads", "available", "library"}, "downloads") == {"movies", "available", "library"}  # needs it: goes
assert toggle({"voa", "movies", "downloads", "available", "library", "rooms"}, "library") == {"rooms"}  # all of it, indirectly
assert ordered(FEATURES, {"requests", "rooms", "library"}) == ["rooms", "library", "requests"]
print("choose_features: ok")
