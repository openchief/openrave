# OpenRave

Watch together with friends, peer to peer. No accounts, no servers: rooms are found and joined directly over
[Hyperswarm](https://github.com/holepunchto/hyperswarm), and invites are as simple as reading out
`question-tool-bubble`.

> **Status: early.** Rooms, invite codes, shared join approval, chat, synced playback of local files, the media
> library and (optional) web videos work. Torrents are next — see the roadmap in [`idea.md`](idea.md).

> **Source only.** OpenRave is published as source code under the GPL-3.0. There are no prebuilt downloads or
> app-store versions: you build it yourself (below), and you decide which of its parts you use.

## Features

- **Rooms with invite codes.** Create a room and share a 3-word code. Anyone in the room can approve a join request
  (or only the host, if the room was created that way); the first to allow it lets them in.
- **Encrypted and authenticated.** Every link is Noise-encrypted, and every member proves they know the room secret.
- **Host control.** Each install has its own key, and each room gets a key derived from it, so nobody can pass as
  another member. The host signs the room's rules: who may let people in, who may control playback (from the
  playback release on), who's a member. The host can remove someone, end the room, or hand over; if the host leaves,
  the next member in line takes over. Members who reconnect get straight back in.
- **Synced playback.** Everyone opens their own copy of a video; the host's player is the room's clock and the
  others follow it to within a fraction of a second. If someone's player is buffering, the room waits for them.
  Without control you can still pause just for yourself; play catches you up with the room.
- **Free play rooms.** Everyone watches the same thing at their own pace, with full control of their own player;
  **Sync to host** jumps you once to exactly where the host is.
  Plays nearly any format, through [libmpv](https://mpv.io) inside the window, with the controls over the picture:
  ±10 s, speed (shared by the room), audio and subtitle tracks (your own, or load a subtitle file), aspect ratio and crop (as in VLC), volume and full
  screen. Keys: <kbd>Space</kbd> play/pause, <kbd>←</kbd>/<kbd>→</kbd> 10 s, <kbd>↑</kbd>/<kbd>↓</kbd> volume,
  <kbd>M</kbd> mute, <kbd>F</kbd> or double-click full screen.
- **Media library.** Browse movies and series with information and artwork from [TMDB](https://www.themoviedb.org)
  (bring your own API key, in Settings): a trending hero, rows to scroll, title pages with cast, seasons and
  episodes, and a film's whole collection.
- **Web videos (optional, off by default).** Turned on in Settings, the player also takes a video link, title pages
  get a **Watch trailer** button and can play the trailer behind their backdrop, and the control bar offers each
  viewer their own video quality. In a room, a link from whoever controls playback opens for everyone. See
  [Web videos](#web-videos) for what this does and doesn't mean.
- **Chat** with usernames, shown as `name (a1b2c3)` so lookalikes stay apart.
- **Room dock:** on the right on desktop (resizable), next to the video, full screen on mobile. Toggle with the door button or
  <kbd>Ctrl</kbd>/<kbd>⌘</kbd>+<kbd>B</kbd>.

## Build

OpenRave is source only, so you build it yourself. **[docs/build.md](docs/build.md)** has the full steps for Linux,
macOS and Windows; in short, with Qt 6.8+, libmpv, CMake, Ninja and Node.js installed:

```sh
npm ci --prefix p2p        # rooms
npm ci --prefix resolver   # web videos
cmake -S . -B build -G Ninja -DOPENRAVE_ROOMS=ON -DOPENRAVE_WEB_VIDEO=ON -DOPENRAVE_LIBRARY=ON
cmake --build build
```

**Rooms, web videos and the media library are build features, left out unless you ask for them**
(`make build` asks with a checkbox menu; or `make build FEATURES="rooms web-video library"`, or the `-D` options above). Without any, the app is just the player.
Without rooms and web videos there's no P2P core or Bare runtime inside, and Node.js isn't needed. See
[docs/build.md](docs/build.md#build-features) for the full list.

## Web videos

Web videos are **left out of the build by default** (build with `FEATURES=web-video` to include them), and even when
built in they're **off** until you turn them on; while they're off the app never contacts any video site. Turning them on in
Settings lets OpenRave look up a pasted link (or a title's trailer, as listed by TMDB) and stream it into the player.
The lookup runs in its own small process (`resolver/resolve.mjs`) and only ever handles a video's ID; rooms share that ID,
never a link.

**OpenRave is not affiliated with, endorsed by or connected to any video site.** It is a general-purpose player.
Whether you turn web videos on, and what you watch with them, is up to you; you are responsible for using them in line
with the terms of the sites involved and the law where you live. Sites can change how they work at any time, so this
part may stop working without notice. If a site asks for a sign-in or a bot check, the player says so and offers to
open the video on the site instead.

To stay a light, steady visitor, the app keeps each lookup for three hours and reuses one session, in
`~/.openrave/video`.

## Tests

See [docs/build.md](docs/build.md#tests). The `watch_party.sh` room tests (`host`, `free`, `video`, `request`) run two
app copies in one room and check they stay in step; the `video` and `request` modes stream a generated film from a
local server through a stand-in for the lookup (`tests/fake_resolve.mjs`), so they never contact a video site.

## Where data is stored

Everything OpenRave saves lives in `~/.openrave` (override with `OPENRAVE_HOME`), readable only by you:
`config.ini` for settings, `node_priv_key.json` for your identity (keep it private; deleting it makes you a new
person to every room), `metadata/` for TMDB artwork, and `video/` for recent web-video lookups and their session
(only once web videos are on). Rooms and chat are kept in memory only.

## Project layout

| Path | What |
|---|---|
| `src/` | Qt app: `main.cpp`, `P2PBridge` (runs the P2P core), `MpvPlayer` (libmpv in QML), `SyncController` + `Drift` (watching in step), `PeerName` (cleans names from peers), `AppHome` (data folder), `NodeKey` (identity file) |
| `src/qml/` | UI: `Main.qml`, `PlayerView.qml`, `RoomPanel.qml`, `SettingsPage.qml`, theme and components |
| `p2p/` | P2P core (Bare package, `rooms`): rooms, invite codes, authentication, join approval, signed room ledger (`roomstate.js`) |
| `resolver/` | Web-video lookup (Bare package, `web-video`): `resolve.mjs` and `playlist.js`, run in its own process |
| `docs/` | `build.md`: building on Linux, macOS and Windows |
| `tests/` | C++ unit tests, `watch_party.sh` (two app instances watching together), and `fake_resolve.mjs` (its stand-in for web-video lookups) |
| `scripts/` | macOS packaging: removing Qt add-ons that can't load, signing |
| `idea.md` | Design, protocol and roadmap |

## Security notes

Invite codes are short so they're easy to share, which means they only help someone *find* a room. Getting in the first
time takes a person in the room clicking **Allow** (only the host, if the room was created that way); join requests show a 12-character key so you can check who is asking.
A stronger code exchange (PAKE) is planned. Details and known limits are in `idea.md` §6.

## License

[GPL-3.0](LICENSE). Published as source only; see **Source only** and [Web videos](#web-videos) above.

This product uses the TMDB API but is not endorsed or certified by TMDB.

Third-party assets: [Phosphor Icons](https://phosphoricons.com) (MIT, `src/qml/icons/LICENSE-phosphor`),
[Be Vietnam Pro](https://github.com/bettergui/BeVietnamPro) (SIL OFL 1.1, `src/fonts/LICENSE-BeVietnamPro.txt`), and the
BIP39 English wordlist from [bitcoin/bips](https://github.com/bitcoin/bips/tree/master/bip-0039).
