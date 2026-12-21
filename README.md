# OpenRave

Watch together with friends, peer to peer. No accounts, no servers: rooms are found and joined directly over
[Hyperswarm](https://github.com/holepunchto/hyperswarm), and invites are as simple as reading out
`question-tool-bubble`.

> **Status: early.** Rooms, invite codes, shared join approval, chat and synced playback of local files work.
> Torrents and the media library are next — see the roadmap in [`idea.md`](idea.md).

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
- **Chat** with usernames, shown as `name (a1b2c3)` so lookalikes stay apart.
- **Room dock:** on the right on desktop (resizable), next to the video, full screen on mobile. Toggle with the door button or
  <kbd>Ctrl</kbd>/<kbd>⌘</kbd>+<kbd>B</kbd>.

## Build and run

Requirements: Qt 6.8+, CMake 3.21+, Ninja, libmpv (`brew install mpv`; Debian/Ubuntu `libmpv-dev`), and Node.js/npm
(only to install the P2P core's dependencies).

```sh
npm ci --prefix p2p      # exactly the versions in package-lock.json
cmake -S . -B build -G Ninja
cmake --build build
./build/openrave.app/Contents/MacOS/openrave   # macOS; on Linux/Windows run build/openrave
```

To try a room on one machine, start two instances with separate data folders:

```sh
OPENRAVE_HOME=/tmp/a ./build/openrave.app/Contents/MacOS/openrave
OPENRAVE_HOME=/tmp/b ./build/openrave.app/Contents/MacOS/openrave
```

Create a room in one, join with its code in the other, and click **Allow**. Then open the same video in both and
press play in the host's window.

## Tests

```sh
ctest --test-dir build      # C++ unit tests
cd p2p && npm test          # P2P core, over the real public DHT (about a minute)
tests/watch_party.sh        # two app instances watch together; checks they stay in step (dev build, ffmpeg, ~2 min)
tests/watch_party.sh free   # the same for a free-play room: independent, then synced on request (~1 min)
```

`watch_party.sh` needs a dev build, whose test hooks (`src/DevHooks.h`) are off in normal builds:
`cmake -S . -B build-dev -G Ninja -DOPENRAVE_DEV_OVERRIDES=ON && cmake --build build-dev`.

## Release builds

```sh
make build     # a fully packaged app for this machine, in dist/
make mobile    # coming soon
make clean
```

`make build` packages for the system it runs on: a `.dmg` on macOS, a `.tar.gz` on Linux, a `.zip` on Windows (from
Git Bash/MSYS2 in an MSVC developer shell). Everything the app needs is inside it: Qt, libmpv, ffmpeg and the P2P
core. It is optimised for the machine it's built on (`-O3`, link-time optimisation, and `-mcpu`/`-march=native`), so
it may not start on an older CPU of the same kind: build on the oldest kind of machine you'll run it on. The macOS
build is checked; Linux and Windows packaging isn't yet.

macOS builds are ad-hoc signed by default, so Gatekeeper warns other people who open them. To ship one, sign it with a
Developer ID and notarise it:

```sh
make build CODESIGN_ID='Developer ID Application: Your Name (TEAMID)' NOTARY_PROFILE=openrave
# NOTARY_PROFILE is set up once with: xcrun notarytool store-credentials openrave
```

That signs everything inside, the P2P core's binaries included, with the hardened runtime and only the JIT
permission the two JavaScript engines need (`scripts/macos.entitlements`). To try a hardened app before you have an
ID: `HARDENED=1 scripts/sign-macos-bundle.sh dist/darwin/openrave.app -`.

## Where data is stored

Everything OpenRave saves lives in `~/.openrave` (override with `OPENRAVE_HOME`), readable only by you:
`config.ini` for settings, `node_priv_key.json` for your identity (keep it private; deleting it makes you a new
person to every room), and `library.db` for the upcoming media library. Rooms and chat are kept in memory only.

## Project layout

| Path | What |
|---|---|
| `src/` | Qt app: `main.cpp`, `P2PBridge` (runs the P2P core), `MpvPlayer` (libmpv in QML), `SyncController` + `Drift` (watching in step), `PeerName` (cleans names from peers), `AppHome` (data folder), `NodeKey` (identity file) |
| `src/qml/` | UI: `Main.qml`, `PlayerView.qml`, `RoomPanel.qml`, `SettingsPage.qml`, theme and components |
| `p2p/` | P2P core (Bare): rooms, invite codes, authentication, join approval, signed room ledger (`roomstate.js`) |
| `tests/` | C++ unit tests, and `watch_party.sh` (two app instances watching together) |
| `scripts/` | macOS packaging: removing Qt add-ons that can't load, signing |
| `idea.md` | Design, protocol and roadmap |

## Security notes

Invite codes are short so they're easy to share, which means they only help someone *find* a room. Getting in the first
time takes a person in the room clicking **Allow** (only the host, if the room was created that way); join requests show a 12-character key so you can check who is asking.
A stronger code exchange (PAKE) is planned. Details and known limits are in `idea.md` §6.

## License

[GPL-3.0](LICENSE).

Third-party assets: [Phosphor Icons](https://phosphoricons.com) (MIT, `src/qml/icons/LICENSE-phosphor`),
[Be Vietnam Pro](https://github.com/bettergui/BeVietnamPro) (SIL OFL 1.1, `src/fonts/LICENSE-BeVietnamPro.txt`), and the
BIP39 English wordlist from [bitcoin/bips](https://github.com/bitcoin/bips/tree/master/bip-0039).
