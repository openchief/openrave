---
name: hooks
description: Control a running OpenRave video player through its hooks socket - play files, links and IPTV channels, pause, seek, change volume, tracks, full screen, browse the library, star favourites, run rooms, take screenshots, and read the player's state. Use when the user asks to do something in a running OpenRave app (built with FEATURES=hooks, e.g. make test), or to check or test the app the way a user would. Not for Settings, which hooks can't touch.
---

# Controlling OpenRave with hooks

A build with the `hooks` feature (every `make test` build, or `make build FEATURES="... hooks"`) listens on a local
socket that only the user's account can open. While it runs, it writes the socket's path and a random token to
`<home>/hooks.json`, where `<home>` is `$OPENRAVE_HOME` if set, else `~/.openrave`. The file is removed when the app
quits, and when the user turns **Allow hooks** off in Settings. Hooks are experimental.

## Talking to it

1. Read `<home>/hooks.json`: `{"socket": "<path>", "token": "<hex>", "pid": <n>}`.
2. Connect to `socket` (a Unix socket on macOS and Linux; a named pipe `\\.\pipe\openrave-hooks-<pid>` on Windows).
3. Send the token as the first line. The app answers `ok ready`, or `error bad token` and closes.
4. Send one command per line. Each gets exactly one line back: `ok <result>` or `error <why>`.

Send a batch like this (no files needed; pass the commands as arguments):

```sh
python3 - state "section=iptv" "key=Down" <<'PY'
import json, os, socket, sys
home = os.environ.get("OPENRAVE_HOME") or os.path.expanduser("~/.openrave")
try:
    info = json.load(open(os.path.join(home, "hooks.json")))
except OSError:
    sys.exit("no app to control (no hooks.json): run a hooks build, with Allow hooks on in its Settings")
if os.name == "nt":
    pipe = open(info["socket"], "r+b", buffering=0)
    send, read = pipe.write, lambda: pipe.readline().decode()
else:
    s = socket.socket(socket.AF_UNIX)
    try:
        s.connect(info["socket"])
    except OSError:
        sys.exit("the app isn't running any more (stale hooks.json)")
    send, read = s.sendall, s.makefile("r", encoding="utf-8").readline
send((info["token"] + "\n").encode())
if not read().startswith("ok"):
    sys.exit("token refused")
failed = False
for command in sys.argv[1:]:
    send((command + "\n").encode())
    answer = read().rstrip("\n")
    print(answer)
    failed |= not answer.startswith("ok")
sys.exit(1 if failed else 0)
PY
```

Without Python (macOS, Linux), `nc` works too:

```sh
H=${OPENRAVE_HOME:-~/.openrave}/hooks.json
{ printf '%s\nstate\n' "$(jq -r .token $H)"; sleep 1; } | nc -U "$(jq -r .socket $H)"  # nc quits when input ends: give it a moment
```

To start an app to control: `make test`, then run `build/test/openrave.app/Contents/MacOS/openrave &` (macOS) or
`build/test/openrave &`, and wait until `hooks.json` appears. With `OPENRAVE_HOME=<scratch dir>` the user's own data
stays untouched. Don't launch or quit the user's own running app unless they ask.

## Commands

Commands are `name` or `name=value`.

| Kind | Commands |
|---|---|
| Reading | `state`: JSON with section, focus, playerMode (`full`/`mini`/`hidden`), fullscreen, search, category, settingsOpen, player (loaded, opening, paused, name, channel, stream, live, position, duration, `video` size like `1920x1080`, quality, volume, muted, rate, aspect, crop, liveBack and liveAhead (live TV: seconds it can rewind, at most 60, and buffered ahead), recording, error), room (state, code, host, peers, open, requests: `[{id, label, answering}]` waiting for our answer), iptv (country, showAll). Also `tracks`, `favorites`, `channels=<text>` (IPTV channels with a stream, any country), `peers`, `live`, `shot=<file.png>` |
| Input | `key=` Left, Right, Up, Down, Enter, Space, Tab, I, F, M, R or Escape; `click=<objectName>`; `drag=<objectName>`; `type=<text>` (typed where the focus is) |
| Playing | `open=<link>` (as pasted), `file=<path>`, `channel=<iptv-org id>` (its best stream), `stream=<n>`, `play`, `pause`, `toggle`, `seek=<s>`, `skip=<±s>`, `golive`, `rate=<x>`, `record[=on|off]` (to `<home>/recordings`), `volume=<0-100>`, `mute[=on\|off]`, `audio=<id>`, `sub=<id>` (`sub=0` turns captions off), `subfile=<path>`, `quality=<height>`, `aspect=<w:h>` (empty for the source's), `crop=`, `fill=on\|off`, `fullscreen[=on\|off]`, `size=<w>x<h>` (the window, no longer maximised: to check narrow layouts), `player` (show the full player), `stop` |
| Library | `section=` discover, movies, series, iptv, favorites, available, requests or downloads; `search=<text>`; `category=<id>` (a TMDB genre id or an iptv-org category); `title=movie/<id>` or `tv/<id>`; `trailer`; `favorite` (stars or unstars what's showing) or `favorite=movie/<id>`, `tv/<id>`, `channel/<id>`; `link=<path>` (link a file, or a series' folder, to the title page showing) and `links` (what's linked); with cast, `cast` (the TVs found), `cast=to:<id>`, `cast=file:<path>`, `cast=play|pause|stop|state`, `cast=seek:<s>`, `cast=volume:<0-100>`, `cast=file:<path>|start=<s>|audio=<stream>|subs=<file or #stream>` (test against `tests/fake_cast_tv.py`, not someone's TV); click `castButton`, then `castTo:<TV name>`, `castHere` or `castStop`; `back` (as Esc); `country=<code>`; `showall=on\|off` |
| Downloads | `torrents` (JSON: client, problem, items with id, name, state, progress, size, down, up, eta, seeds, peers, ratio, path), `torrent=add:<magnet or .torrent path>`, `torrent=pause:<id>`, `torrent=resume:<id>`, `torrent=remove:<id>[:delete]`; click `torrentPause:<id>`, `torrentRemove:<id>`. Test with `tests/downloads_local.py` (seeded on this computer), not public torrents |
| VOA | `indexers` (with `titles`, VOA's list), `imports` (grabs and their import: downloading, importing, imported, failed), `voa=scan:movie\|tv`, `voa=add:<kind>\|<tmdb>\|<title>\|<year>`, `voa=monitor:<kind>\|<tmdb>\|on\|off`, `voa=missing:<kind>\|<tmdb>`, `voa=rss`, `voa=anime:<tmdb>[\|on\|off]`, `voa=names:<kind>\|<tmdb>\|<a>;<b>`, `releases` (JSON: pending, failures, results with key, title, quality, seeders, indexer, matches, why), `voa=movie:<tmdb>\|<imdb>\|<title>\|<year>[\|<alias>;…]`, `voa=episode:<tmdb>\|<tvdb>\|<title>\|<season>\|<episode, -1 for the season>[\|<alias>;…]`, `voa=grab:<key>`; on the page click `voaAddField` then `type=`, `voaFound:<tmdb id>`, `voaTitle:<tmdb id>`, `voaSearchMovie`, `voaSeason:<n>`, `voaSearchEpisode:<n>`, `voaSearchSeason`, `grab:<key>`. Prowlarr's address and key are set in Settings (or the scratch home's config.ini `[voa]`), never by hooks; read keys without printing them |
| Rooms | `room=create[:host\|all\|free]`, `room=join:<code>`, `room=leave`, `room=chat:<text>`, `room=approve:<id>`, `room=deny:<id>`, `room=kick:<id>`, `room=host:<id>`, `room=end`, `room=newcode`, `room=close`, `room=sync`, `room=panel:on\|off` |
| App | `quit` |

Objects `click=` can find by name include `searchField`, `headerArrow` (opens the header's drawer; click it before
`favoritesButton`, `availableButton`, `requestsButton`, `downloadsButton`, `playerButton` or `drawerRoomButton`, which
live there), `favoritesButton`, `roomButton` (beside Settings only while in a room), `roomMenuButton`, `allowButton`, `declineButton` (the oldest request's), `openAnyway` (a stream whose certificate failed), `moreButton` (opens the second row of controls: record, aspect ratio, crop, open video, extensions), `recordButton` and
`aspectButton` (in that row), `recordingBadge` (while recording: stops it), `toast` (a note; clicking opens its link, e.g. a recording's folder), `favoriteChannel` (a channel in Favourites), `recordingCard` (a recording in Available), `playButton`, `linkButton` and `favoriteButton` (on a title page), `playerStar`,
`streamButton`, `liveButton`, `tileStar`, `errorClose` and `miniClose`. For list items (IPTV tiles) it takes the first
visible match.

## Working with it

- **Wait on state, not on time.** After `channel=`, `open=` or `file=`, poll `state` until `player.loaded` is true or
  `player.error` is set, rather than sleeping a fixed time.
- **The IPTV list loads on first use** (a few seconds). `channels=` answers "still loading" until it's ready: ask
  again. `channel=` waits for it by itself.
- **Answers reflect what happened.** `volume`, `mute` and the others read back at once. Opening something answers
  `(opening)`; whether it played shows in `state`.
- **Live TV rewinds a minute.** On live streams `skip=<±s>` moves within the last minute played (and back up to live),
  as the player's own controls do; `seek` is refused, and `golive` jumps to live. `state` has `liveBack` and
  `liveAhead`: seconds it can rewind and seconds buffered ahead (the cushion, about 10).
- **Settings are the user's.** While Settings is open, every command except the reading ones (`state`, `tracks`,
  `favorites`, `channels`, `peers`, `live`, `shot`, `quit`) is refused. No command opens Settings or changes a setting,
  **Allow hooks** included. Never try to work around that.
- **Keys need the window in front.** `key=` brings the window forward first, but a window launched in the background
  may take a few seconds to get focus; check `focus` in `state`.
- **Only what the build has.** Each part is a build feature; a command for one it doesn't have (`room=` without rooms,
  `channel=` without IPTV, `title=` or `trailer` without movies, `section=` without the library) answers
  `error <name>: not in this build`, and `state` leaves out what isn't there (no `room` without rooms).
- **A failed open** leaves what was playing alone and puts the reason in `player.error`. Its dialog stays up until
  dismissed: `click=errorClose`.
- **Screenshots** are of the window. Read the image back to check what the user would see.
- **Rooms** act as the user: chat is sent in their name. Only create, join, chat or approve when the user asked.
- **Done:** leave the app as you found it (`fullscreen=off`, `stop`), and `quit` only an app you started.
