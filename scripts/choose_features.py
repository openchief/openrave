#!/usr/bin/env python3
"""Pick OpenRave's build features from a checkbox menu. Run by `make build` when FEATURES isn't given.

    python3 scripts/choose_features.py <output file> <feature>...

The features come from the Makefile (KNOWN_FEATURES). On Enter the chosen ones are written to <output file>,
space-separated, and make goes on to build with them; q or Ctrl+C cancels (exit 1). Standard library only: curses
where it exists, a numbered prompt where it doesn't (some Windows Pythons).
"""
import sys

DESCRIPTIONS = {
    "rooms": "Watch together, peer to peer (adds the Bare runtime)",
    "web-video": "Video links and trailers (adds the Bare runtime; off in Settings until turned on)",
    "cast": "Play on a TV: Cast and DLNA, over your home network (adds FFmpeg's converters)",
    "library": "A browsing screen with search and Favourites, for the sections below; without it the app opens to the player",
    "movies": "The library's movies and series from TMDB: Discover, Movies, Series and title pages",
    "iptv": "The library's IPTV section",
    "available": "The library's Available section",
    "requests": "The library's Requests section",
    "downloads": "The library's download client: torrents, built in or through your qBittorrent",
    "voa": "VOA: find movies and series on your own indexers (Prowlarr) and download them into your library (needs movies, downloads, available)",
    "extensions": "Add-ons from ~/.openrave/extensions (mpv scripts, video sources; adds the Bare runtime)",
    "hooks": "Testing and automation: lets tests and agents control the app (a local socket; the openrave:hooks skill)",
}
# Not for everyday builds: shown with a warning, and never ticked by "all".
EXPERIMENTAL = {"hooks", "cast", "downloads", "voa"}
WARNINGS = {
    "hooks": "EXPERIMENTAL: hooks can break things, and anything running as you can drive the app. Only for testing.",
    "cast": "EXPERIMENTAL: cast is new; it was tested against pretend TVs, barely on real ones.",
    "downloads": "EXPERIMENTAL: the download client is new; it was tested with torrents seeded on this computer.",
    "voa": "EXPERIMENTAL: VOA is being built: for now it searches your indexers and grabs by hand.",
}


def warning(chosen):
    """The warnings for the experimental features chosen, one line each."""
    return "\n".join(WARNINGS[f] for f in sorted(chosen & EXPERIMENTAL))
# What a feature needs: a section its library; VOA the titles (movies) and the client (downloads).
PARENT = {"movies": ["library"], "iptv": ["library"], "available": ["library"], "requests": ["library"],
          "downloads": ["library"], "voa": ["movies", "downloads", "available"]}


def toggle(chosen, name):
    """Flip one feature, keeping what it needs, and what needs it, consistent. Returns a new set."""
    chosen = set(chosen)
    if name in chosen:
        drop = {name}
        while True:  # and everything that needs what's dropped, however indirectly
            more = {child for child, parents in PARENT.items() if child in chosen and set(parents) & drop} - drop
            if not more:
                break
            drop |= more
        chosen -= drop
    else:
        need = [name]
        while need:  # and everything it needs, however indirectly
            f = need.pop()
            chosen.add(f)
            need += [p for p in PARENT.get(f, []) if p not in chosen]
    return chosen


def ordered(features, chosen):
    return [f for f in features if f in chosen]


def curses_menu(features):
    import curses

    def run(screen):
        curses.curs_set(0)
        curses.use_default_colors()
        curses.init_pair(1, curses.COLOR_GREEN, -1)
        curses.init_pair(2, curses.COLOR_YELLOW, -1)
        accent, warn = curses.color_pair(1), curses.color_pair(2)
        chosen, row = set(), 0
        while True:
            screen.erase()
            height, width = screen.getmaxyx()

            def put(y, x, text, attr=0):
                if y < height - 1:
                    screen.addnstr(y, x, text, max(0, width - x - 1), attr)

            put(1, 2, "OpenRave build", curses.A_BOLD | accent)
            put(2, 2, "Choose what goes into the app. Nothing chosen builds just the player.")
            for i, name in enumerate(features):
                y = 4 + i * 2
                mark = "[x]" if name in chosen else "[ ]"
                indent = 4 if name in PARENT else 0
                attr = curses.A_REVERSE if i == row else 0
                put(y, 2 + indent, " %s %s " % (mark, name), attr | (accent if name in chosen else 0))
                if name in EXPERIMENTAL:
                    put(y, 2 + indent + len(name) + 7, " EXPERIMENTAL ", curses.A_BOLD | warn)
                put(y + 1, 8 + indent, DESCRIPTIONS.get(name, ""), curses.A_DIM)
            put(5 + len(features) * 2, 2, "↑/↓ move   Space select   a all (not experimental)   n none   Enter build   q cancel", curses.A_DIM)
            for i, line in enumerate(warning(chosen).splitlines()):
                put(7 + len(features) * 2 + i, 2, line, curses.A_BOLD | warn)
            screen.refresh()

            key = screen.getch()
            if key in (curses.KEY_UP, ord("k")):
                row = (row - 1) % len(features)
            elif key in (curses.KEY_DOWN, ord("j"), 9):  # 9: Tab
                row = (row + 1) % len(features)
            elif key == ord(" "):
                chosen = toggle(chosen, features[row])
            elif key == ord("a"):
                chosen = set(features) - EXPERIMENTAL
            elif key == ord("n"):
                chosen = set()
            elif key in (curses.KEY_ENTER, 10, 13):
                return ordered(features, chosen)
            elif key == ord("q"):  # not Esc: an unrecognised key sequence starts with Esc too
                return None

    return curses.wrapper(run)


def prompt_menu(features):
    print("OpenRave build: choose what goes into the app (nothing builds just the player).")
    for i, name in enumerate(features, 1):
        tag = " [EXPERIMENTAL]" if name in EXPERIMENTAL else ""
        print("  %d) %-10s %s%s" % (i, name, DESCRIPTIONS.get(name, ""), tag))
    answer = input("Numbers separated by spaces, 'a' for all (not experimental), Enter for none, 'q' to cancel: ").strip().lower()
    if answer == "q":
        return None
    if answer == "a":
        return [f for f in features if f not in EXPERIMENTAL]
    chosen = set()
    for part in answer.replace(",", " ").split():
        if not part.isdigit() or not 1 <= int(part) <= len(features):
            sys.exit("not a choice: %s" % part)
        name = features[int(part) - 1]
        if name not in chosen:
            chosen = toggle(chosen, name)
    if chosen & EXPERIMENTAL:
        print(warning(chosen))
    return ordered(features, chosen)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out, features = sys.argv[1], sys.argv[2:]
    try:
        import curses  # noqa: F401
        menu = curses_menu
    except ImportError:
        menu = prompt_menu
    try:
        chosen = menu(features)
    except KeyboardInterrupt:
        chosen = None
    if chosen is None:
        print("Build cancelled.")
        return 1
    with open(out, "w") as f:
        f.write(" ".join(chosen))
    print("Building with: %s" % (" ".join(chosen) or "no features (just the player)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
