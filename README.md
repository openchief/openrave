# OpenRave

Watch together with friends, peer to peer. No accounts, no servers: rooms are found and joined directly over
[Hyperswarm](https://github.com/holepunchto/hyperswarm), and invites are as simple as reading out
`question-tool-bubble`.

Built with [Pears](https://pears.com) (Bare + Hyperswarm) and Qt 6.

> **Status: early.** Rooms, invite codes, shared join approval and chat work. Synced video playback, torrents and the
> media library are next — see the roadmap in [`idea.md`](idea.md).

## Features

- **Rooms with invite codes.** Create a room and share a 3-word code. Anyone in the room can approve a join request;
  the first answer counts.
- **Encrypted and authenticated.** Every link is Noise-encrypted, and every member proves they know the room secret.
- **Chat** with usernames, shown as `name (a1b2c3)` so lookalikes stay apart.
- **Room dock:** on the right on desktop (resizable), full screen on mobile. Toggle with the door button or
  <kbd>Ctrl</kbd>/<kbd>⌘</kbd>+<kbd>B</kbd>.

## Build and run

Requirements: Qt 6.8+, CMake 3.21+, Ninja, and Node.js/npm (only to install the P2P core's dependencies).

```sh
npm install --prefix p2p
cmake -S . -B build -G Ninja
cmake --build build
./build/openrave.app/Contents/MacOS/openrave   # macOS; on Linux/Windows run build/openrave
```

To try a room on one machine, start two instances with separate data folders:

```sh
OPENRAVE_HOME=/tmp/a ./build/openrave.app/Contents/MacOS/openrave
OPENRAVE_HOME=/tmp/b ./build/openrave.app/Contents/MacOS/openrave
```

Create a room in one, join with its code in the other, and click **Allow**.

## Tests

```sh
ctest --test-dir build      # C++ unit tests
cd p2p && npm test          # P2P core, over the real public DHT (about a minute)
```

## Release builds

```sh
make help      # list targets
make darwin    # macOS .dmg (run on macOS)
make linux     # Linux .tar.gz (run on Linux)
make windows   # Windows .zip (run on Windows, Git Bash/MSYS2 in an MSVC shell)
```

The P2P core is bundled inside the app. Android needs an embedded P2P core first (planned), so `make android` refuses
unless `FORCE=1`.

## Where data is stored

Everything OpenRave saves lives in `~/.openrave` (override with `OPENRAVE_HOME`), readable only by you:
`config.ini` for settings, and `library.db` for the upcoming media library. Rooms, keys and chat are kept in memory
only.

## Project layout

| Path | What |
|---|---|
| `src/` | Qt app: `main.cpp`, `P2PBridge` (runs the P2P core), `PeerName` (cleans names from peers), `AppHome` (data folder) |
| `src/qml/` | UI: `Main.qml`, `RoomPanel.qml`, `SettingsPage.qml`, theme and components |
| `p2p/` | P2P core (Bare): rooms, invite codes, authentication, join approval |
| `tests/` | C++ unit tests |
| `idea.md` | Design, protocol and roadmap |

## Security notes

Invite codes are short so they're easy to share, which means they only help someone *find* a room. Getting in always
takes a person in the room clicking **Allow**; join requests show a 12-character key so you can check who is asking.
A stronger code exchange (PAKE) is planned. Details and known limits are in `idea.md` §6.

## License

[GPL-3.0](LICENSE).

Third-party assets: [Phosphor Icons](https://phosphoricons.com) (MIT, `src/qml/icons/LICENSE-phosphor`),
[Be Vietnam Pro](https://github.com/bettergui/BeVietnamPro) (SIL OFL 1.1, `src/fonts/LICENSE-BeVietnamPro.txt`), and the
BIP39 English wordlist from [bitcoin/bips](https://github.com/bitcoin/bips/tree/master/bip-0039).
