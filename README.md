# OpenRave

A video player you build the way you want it, and watch together with friends, peer to peer.

At its core OpenRave is a fast, plain player: nearly any format through [libmpv](https://mpv.io), with the controls
over the picture. Everything else is a part you choose when you build it: **rooms** to watch in step with friends
over [Hyperswarm](https://github.com/holepunchto/hyperswarm) (no accounts, no servers, invites as simple as pasting a
code), a **media library** from TMDB, **live TV** from public IPTV channels, **web videos**, and
**extensions** you write or add yourself.
What you leave out isn't in the app at all.

> **Status: early.** The player, rooms (invite codes, shared join approval, chat, synced playback of local files), the
> media library, live TV, web videos and extensions work. Torrents are next; see the roadmap in [`idea.md`](idea.md).

> **Source only.** OpenRave is published as source code under the GPL-3.0. There are no prebuilt downloads or
> app-store versions: you build it yourself (below), and you choose which of its parts go in.

## Features

### The player (always in)

- Plays nearly any format through libmpv, inside the window, with the controls over the picture: ±10 s, speed,
  audio and subtitle tracks (or load a subtitle file), aspect ratio and crop (as in VLC), volume and full screen. Aspect
  ratio, crop, record, open video and extensions' buttons sit in a second row, opened with the caret at the right.
- Open a file from this computer, or paste a direct link to a stream or video file (`http(s)://…`, e.g. an IPTV
  source's `.m3u8`): it plays just for you, also in a room. Links ending in `.m3u8`, `.m3u` or `.ts` play as live TV;
  others as an ordinary video. Anything that can't be played says why in a dialog.
- **Record** what plays (the ⏺ button in the second row, or <kbd>R</kbd>), as VLC does: in the same quality, with no
  re-encoding, as an `.mkv` in `~/.openrave/recordings`. Files, live TV, stream links and web videos all record,
  picture and sound in one file, from where it plays to where you stop. A stream is recorded out of what the player
  has already downloaded, so nothing is fetched twice. A recording that caught nothing isn't kept. A recording starts
  at the first keyframe after you press record (usually within a second or two), so its picture is whole from the
  start. Opening something else, or another quality, ends the recording. While it records, a REC badge with the time
  shows above the controls (in the corner when they hide); clicking it stops. Recording what you don't have the right
  to copy is on you. With `available`, recordings show up in **Available** (the warehouse icon), laid out like
  Favourites: a hero of the latest, then rows of Live TV, Stream links and Files, each with its picture, date, length
  and size. Click one to play it; hover for Show in folder and Delete.
- **Play on a TV** (`cast`): the cast button in the control bar lists the TVs on your network: Cast devices
  (Chromecast, Google TV, Android TV, TVs with Cast built in) and DLNA smart TVs (most others), each marked which. Pick one and what plays goes to it, from where it was, and keeps going to
  it until you pick **This computer**, which carries on here from the TV's spot. Your screen shows what's playing and
  where; the control bar, keys and volume work the TV. Files on this computer are served to the TV by OpenRave: sent as
  they are when the TV plays them, repackaged (e.g. MKV) or converted (sound to AAC, video to H.264 at most 1080p)
  when it doesn't, with the subtitles and audio track you picked. A TV that disappears hands back to OpenRave, paused;
  quitting while casting asks first. IPTV channels, stream links and web videos cast too: a link the TV can fetch
  itself goes straight to it; one whose host wants headers, a web video (its picture and sound merged into one), or a
  link the TV turns down goes through OpenRave, converted as needed. Your computer and the TV must be on the same
  network; the first time, allow OpenRave to find devices on the local network and to accept incoming connections.
  On a DLNA TV, streams always go through OpenRave, what it plays comes from what it says it supports, and subtitles
  aren't sent yet (each maker does them its own way). In a room, casting keeps you in step: when the host casts, the
  room follows what's on the host's TV, and a member's TV follows the host (within about a second: TVs can't speed up
  to catch up). The room's people list marks who's watching on a TV, never which TV.
- Keys: <kbd>Space</kbd> play/pause, <kbd>←</kbd>/<kbd>→</kbd> 10 s, <kbd>↑</kbd>/<kbd>↓</kbd> volume,
  <kbd>M</kbd> mute, <kbd>R</kbd> record, <kbd>F</kbd> or double-click full screen.

### Rooms (`rooms`)

- **Invite codes.** Create a room and share its code (a long random code: copy and paste it). Anyone in the room can
  approve a join request (or only the host, if the room was created that way); the first to allow it lets them in.
  Requests wait in the room panel, so nothing pops up over what you're watching; you can hide one member's messages
  just for yourself.
- **Encrypted and authenticated.** Every link is Noise-encrypted, and every member proves they know the room secret.
- **Host control.** Each install has its own key, and each room gets a key derived from it, so nobody can pass as
  another member. The host signs the room's rules: who may let people in, who may control playback, who's a member.
  The host can remove someone, end the room, or hand over; if the host leaves, the next member in line takes over,
  and nobody can take over while the host is still there. Members who reconnect get straight back in.
- **Limits on who gets in.** The host can make a new invite code (the old one stops working) or close invitations. Where
  anyone can let people in, each person the host let in can bring in up to 8 more, and removing someone removes
  everyone they brought in.
- **Synced playback.** Everyone opens their own copy of a video; the host's player is the room's clock and the
  others follow it to within a fraction of a second. If someone's player is buffering, the room waits for them.
  Without control you can still pause just for yourself; play catches you up with the room. Speed is shared.
- **Free play rooms.** Everyone watches the same thing at their own pace, with full control of their own player;
  **Sync to host** jumps you once to exactly where the host is.
- **Chat** with usernames, shown as `name (a1b2c3)` so lookalikes stay apart.
- **Room dock:** on the right on desktop (resizable), next to the video, full screen on mobile. Toggle with the door
  button or <kbd>Ctrl</kbd>/<kbd>⌘</kbd>+<kbd>B</kbd>.

### Media library (`library`, with `movies`, `iptv`, `available`, `requests`, `downloads`)

- The library is a screen of sections, each a feature of its own: you get the tabs and icons of the ones you build,
  and nothing of the others. Without `library` the app opens straight to the player.
- **Movies and series** (`movies`): browse with information and artwork from [TMDB](https://www.themoviedb.org) (bring your own API
  key, in Settings): a trending hero, rows to scroll, title pages with cast, seasons and episodes, and a film's whole
  collection. A build without it never contacts TMDB.
- **Title pages** have round icons (☆ Favourite, and with `available` 🔗 Link media) over one wide button: **Play**
  when a file on this computer is linked to the title, else **Watch trailer**, else **Link media**. Once a file is
  linked, the trailer moves to a round icon of its own.
- **Link media** (`available`, with `movies`): link a movie to its file (or several, e.g. 1080p and 4K: Play asks
  which), or a series to its folder: episodes named like `S01E02` or `1x02` are linked at once, and each episode card
  has a link button for the rest. A series' Play opens the episode you last played. The link icon's menu shows what's
  linked, with Change file, Show in folder and Unlink. A file that was moved or deleted shows as Missing, and Play
  becomes **Find file**. In a room, when the host plays a linked file, members who linked the very same file (same
  size and hash) to the same title open theirs on their own; nobody's file paths leave their computer.
- **Favourites:** star a movie or series on its page, or a channel (the ☆ on its tile, <kbd>F</kbd>, or the ☆ in the
  player's bar while it plays); the ☆ behind the header's < arrow opens them, with a hero of the latest and rows of Movies, Series
  and Channels. A starred channel gets the backdrop of a TMDB series with exactly its name, if there is one, else its
  logo's colour (with `movies`). Kept on this computer, so the page also opens offline and without a TMDB key.
- **Pause screen:** when the full player stays paused and you leave it alone for 7 seconds, the picture fades dark on
  the left and what's playing shows there, like a hero card: a linked movie or series its title logo, year, rating,
  length, score and description (an episode its own name and description), a channel its logo and country, anything
  else its title. Any move or key only hides it. **Settings → Playback** turns it off or sets the wait (5 to 20 s).
- **The header** keeps the tabs, the category, search and Settings in view. The rest (Favourites, Available, Requests,
  the download client, the player and the room) waits behind the **<** arrow beside Settings: it slides out to the
  left, search and the category step aside meanwhile, and **>** (or <kbd>Esc</kbd>) folds it. Picking one folds it
  too, unless **Settings → Interface → Keep header buttons open** is on. In a room, its door stays beside Settings.
  **Available** shows linked movies and series (in its hero, then rows of Movies and Series) and your recordings.

### Live TV (`iptv`, a library section)

- Free-to-air channels from around the world, listed by the community project [iptv-org](https://github.com/iptv-org/iptv).
  The list is downloaded at most once a day and works offline after that; OpenRave never hosts or relays a stream.
- A TV-style screen: one country's channels (your region at first, a pill to change it) in rows by category, each a
  tile with the channel's logo on a colour picked to keep it legible. Move with the arrow keys or the mouse, Enter to
  watch. The header's search finds channels in every country, its category pill narrows the rows.
- The streams on screen are checked as you browse, and only working channels are shown unless you turn on **Show all
  channels**. Checking a stream, like watching it, shows your IP address to the broadcaster's server. A channel opens on its highest-quality working stream; the **Stream** menu in the control bar (or
  <kbd>I</kbd> / right-click on a tile) switches between its others.
- With **Live TV cushion** on (Settings → Playback; off by default), live TV plays about 10 seconds behind the
  broadcast, with those seconds already downloaded, so a slow stream doesn't freeze the picture. The last minute is kept: go back 10 seconds at a time (<kbd>←</kbd>, the buttons) or along the
  minute bar, and pause and carry on from where you left it. The **LIVE** mark shows how far behind you are and jumps
  back when clicked. In a room, rewinding is yours alone.
- In a room, picking a channel tunes everyone in to it.

### Web videos (`web-video`)

- Off in Settings until you turn them on. Then the player also takes a video link, title pages get a **Watch
  trailer** button and can play the trailer behind their backdrop, and the control bar offers each viewer their own
  video quality. In a room, a link from whoever controls playback opens for everyone. See [Web videos](#web-videos)
  for what this does and doesn't mean.

### Extensions (`extensions`)

- Add-ons in `~/.openrave/extensions`, each switched on in Settings: mpv scripts that run inside the player, video
  sources that play links from sites they name, and UI (a control-bar button, a Settings panel, a library tab). See
  [Extensions](#extensions).

## Build

OpenRave is source only, so you build it yourself, with one command:

```sh
make build
```

It asks which features to include (a checkbox menu; `make build FEATURES="rooms library extensions"` skips it), checks
what they need (a compiler, CMake, Ninja, Qt 6.8+, libmpv, and Node.js for rooms, web videos and extensions), offers
to install what's missing with your package manager (Homebrew, apt, dnf or pacman) and only does so if you say yes,
explains anything it can't install for you, installs the features' Bare packages, and builds a package in `dist/`.
**[docs/build.md](docs/build.md)** has the details for Linux, macOS and Windows.
With plain CMake, turn each on with its option, e.g. `-DOPENRAVE_ROOMS=ON`. Every feature is left out unless you ask
for it, code and all: a build has the C++, QML and icons of the features you chose and none of the others, so with
none the app is just the player. Rooms, web videos and extensions run on the Bare runtime; a build without them has no
Bare inside. See [docs/build.md](docs/build.md#build-features) for the full list.

| Feature | Adds |
|---|---|
| `rooms` | Watching together, peer to peer |
| `web-video` | Video links and trailers |
| `cast` | **Experimental.** Play on a TV over your home network: Cast devices and DLNA smart TVs |
| `library` | The library screen: search and Favourites, for the sections below |
| `movies` | Movies and series from TMDB: Discover, Movies, Series and title pages (needs `library`) |
| `iptv`, `available`, `requests` | Those library sections (need `library`) |
| `downloads` | The download client (for now its page only; torrents come later) |
| `extensions` | Extensions from `~/.openrave/extensions` |
| `hooks` | **Experimental**, things can break. For testing and automation: tests and agents control the running app over a local socket (the `openrave:hooks` skill, [docs/build.md](docs/build.md#controlling-the-app-hooks)). Not for everyday builds |

## Web videos

Web videos are **left out of the build by default** (build with `FEATURES=web-video` to include them), and even when
built in they're **off** until you turn them on; while they're off the app never contacts any video site. Turning them on in
Settings lets OpenRave look up a pasted link (or a title's trailer, as listed by TMDB) and stream it into the player.
The lookup runs in its own small process (`resolver/resolve.mjs`) and only ever handles a video's ID; rooms share that ID,
never a link. That process stays up while you use web videos, so only the first lookup pays for starting it, and it
closes itself after five idle minutes.

**OpenRave is not affiliated with, endorsed by or connected to any video site.** It is a general-purpose player.
Whether you turn web videos on, and what you watch with them, is up to you; you are responsible for using them in line
with the terms of the sites involved and the law where you live. Sites can change how they work at any time, so this
part may stop working without notice. If a site asks for a sign-in or a bot check, the player says so and offers to
open the video on the site instead.

To stay a light, steady visitor, the app keeps each lookup for three hours and reuses one session, in
`~/.openrave/video`.

## Extensions

Built with the `extensions` feature, OpenRave loads extensions from `~/.openrave/extensions`. Each one is a folder
with an `extension.json`; Settings lists them, each with its own switch, and a new one stays off until you turn it on.
An extension can carry [mpv scripts](https://mpv.io/manual/master/#lua-scripting) (`.lua` or `.js`), which run inside
the player (subtitles, audio and picture tweaks, skipping, stats); a **video source**, which plays links from the
sites it names; and **UI** in QML: a control-bar button with its own popup, a panel in Settings, a library tab.

```
~/.openrave/extensions/skip-intro/
  extension.json   { "name": "Skip intro", "description": "Jumps past openings", "version": "1.0",
                     "mpv": ["skip-intro.lua"], "controlsPlayback": true }
  skip-intro.lua
```

- Scripts load as the next video opens. mpv can't unload a running script, so one you turn off stays until you
  restart.
- `controlsPlayback: true` marks scripts that seek, pause or change speed. They aren't loaded for videos you open as a
  room member without control, where they'd fight the room's sync (a script loaded before you joined stays until
  restart).
- A video source is a Bare script, run as `source.mjs <link> <state dir>` for https links on its `hosts` (and their
  subdomains), that prints one JSON line: `{ "title", "video", "audio"?, "height"?, "qualities"? }` (https stream URLs,
  `audio` and `qualities` as in `resolver/resolve.mjs`) or `{ "error" }`. Paste a link in the player's link field and
  the first turned-on source for its host plays it. It plays only for you: rooms never share it. Its state dir,
  `~/.openrave/extension-data/<folder>`, is its own to keep sessions or caches in. The `extensions` feature ships the
  Bare runtime for this.

  ```
  { "name": "My source", "source": { "script": "source.mjs", "hosts": ["example.com"] } }
  ```
- UI is QML loaded into the app, with these keys (any of them):

  ```
  "ui": { "button":   { "qml": "Panel.qml", "icon": "icon.svg", "tip": "My tool" },
          "settings": "Settings.qml",
          "section":  { "title": "Radio", "qml": "Page.qml" } }
  ```

  The button sits in the player's control bar and opens `Panel.qml` above it; `Settings.qml` shows under the
  extension's switch; `section` adds a library tab (with the `library` feature). A root item that declares
  `property var extension` gets `{ id, name, folder, dataDir }`; with `import OpenRave` it can use `Extensions.player`
  (position, paused, seek...) and `Theme`. UI loads and unloads as you flip its switch, no restart needed.
- Every file an extension names must be inside its own folder. Extensions run code in your player, and UI extensions run
  with the whole app's rights (files, network, your rooms): add only those you trust.
- Lua scripts need mpv's LuaJIT, which a build signed with the hardened runtime (`CODESIGN_ID`, `HARDENED=1`) blocks on
  macOS; JavaScript scripts work in every build.

## Tests

See [docs/build.md](docs/build.md#tests). The `watch_party.sh` room tests (`host`, `free`, `video`, `request`, `channel`, `linked`) run two
app copies in one room and check they stay in step; the `video` and `request` modes stream a generated film from a
local server through a stand-in for the lookup (`tests/fake_resolve.mjs`), so they never contact a video site.

## Where data is stored

Everything OpenRave saves lives in `~/.openrave` (override with `OPENRAVE_HOME`), readable only by you:
`config.ini` for settings (and which extensions are on), `library.db` for your favourites and linked files (only with
`library`; an older `favorites.json` is read into it once), `node_priv_key.json` for your identity (keep it private;
deleting it makes you a new person to every room; only with rooms), `metadata/` for TMDB artwork, `video/` for recent
web-video lookups and their session (only once web videos are on), `iptv/` for the channel list and recent stream
checks (only with `iptv`), `extensions/` for your extensions and
`extension-data/` for what they keep. Rooms and chat are kept in memory only.

## Project layout

| Path | What |
|---|---|
| `src/app/` | `main.cpp`, `AppHome` (data folder), `Features` (build features), `BareRuntime` (finding Bare), `DevHooks` (test hooks) |
| `src/player/` | `MpvPlayer` (libmpv in QML, web-video lookups), `PlayerControl` (play, pause, seek as the buttons use them), `VideoLink` (video IDs from links) |
| `src/room/` | `P2PBridge` (runs the P2P core), `SyncController` + `Drift` (a `PlayerControl` that keeps the room in step), `NodeKey` (identity file), `PeerName` (cleans names from peers) |
| `src/library/` | `TmdbClient` (TMDB requests, cached), `ArtworkProvider` (artwork and logo cache), `IptvClient` and `IptvData` (the channel list, stream checks, tile colours), `Favorites` (starred titles and channels) |
| `src/extensions/` | `Extensions` (the folder, switches, sources), `ExtensionManifest` (reading and checking `extension.json`) |
| `src/qml/` | UI: `Main.qml` and `Theme.qml`, then `components/` (buttons, fields, dialogs), `player/`, `room/`, `library/`, `iptv/` (the TV screen), `settings/`, `extensions/` |
| `src/assets/` | `icons/` (Phosphor), `images/` (logos), `fonts/` (Be Vietnam Pro), `app-icon/` |
| `p2p/` | P2P core (Bare package, `rooms`): rooms, invite codes, authentication, join approval, signed room ledger (`roomstate.js`) |
| `resolver/` | Web-video lookup (Bare package, `web-video`): `resolve.mjs` and `playlist.js`, run in its own process |
| `docs/` | `build.md`: building on Linux, macOS and Windows |
| `AGENTS.md` | The rules for developing OpenRave, for people and agents (`CLAUDE.md` points to it) |
| `skills/`, `.claude-plugin/` | A Claude Code plugin: the `openrave:hooks` skill controls a running app (a build with `hooks`). Install with `/plugin install openrave --marketplace openchief/openrave` |
| `tests/` | C++ unit tests (including extension manifests), the feature menu's test, `feature_builds.py` (each feature set holds only its own parts), `watch_party.sh` (two app instances watching together), and `fake_resolve.mjs` (its stand-in for web-video lookups) |
| `scripts/` | `choose_features.py` (the feature menu of `make build`), and macOS packaging: removing Qt add-ons that can't load, signing |
| `idea.md` | Design, protocol and roadmap |

## Security notes

Invite codes are random and long, so nobody can guess one or work it out from what the network sees, and guests and
members prove the code to each other without sending it: someone without the code can't pose as the room or turn
guests away. A code can still be forwarded, so getting in the first time takes a person in the room clicking
**Allow** (only the host, if the room was created that way); join requests show a 12-character key so you can check
who is asking. If a code gets around, the host makes a new one. Details and known limits are in `idea.md` §6.

## License

[GPL-3.0](LICENSE). Published as source only; see **Source only** and [Web videos](#web-videos) above.

This product uses the TMDB API but is not endorsed or certified by TMDB.

Live TV's channel list comes from [iptv-org](https://github.com/iptv-org/api) (CC0). The streams belong to their
broadcasters; OpenRave only plays links that list publishes, and is not affiliated with iptv-org or any channel.

Third-party assets: [Phosphor Icons](https://phosphoricons.com) (MIT, `src/assets/icons/LICENSE-phosphor`) and
[Be Vietnam Pro](https://github.com/bettergui/BeVietnamPro) (SIL OFL 1.1, `src/assets/fonts/LICENSE-BeVietnamPro.txt`).
