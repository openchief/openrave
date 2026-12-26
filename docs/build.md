# Building OpenRave

OpenRave is published as source only: there are no prebuilt downloads, so this is how you get it. Build it on the
machine you'll use it on, with the parts you want: the player is always in, and rooms, the media library, web videos
and extensions are [build features](#build-features) you choose.

- [General](#general): what every system needs, and the steps they share
- [With Docker](#with-docker): a Linux AppImage or Flatpak, or a Windows build, with nothing to install but Docker
- [Linux](#linux)
- [macOS](#macos)
- [Windows](#windows)

## General

### What you need

| | Version | What for |
|---|---|---|
| **Qt** | 6.8 or newer, with Qt Quick, Qt Quick Controls, Qt SVG and Qt Network | the app and its interface |
| **libmpv** | any recent mpv | playing video inside the window |
| **FFmpeg's libraries** (libavformat, libavcodec, libavutil) with headers | the ones libmpv uses | cutting a recording to start at a keyframe (macOS: come with mpv) |
| **CMake** | 3.21 or newer | configuring the build |
| **Ninja** | any | building |
| **A C++17 compiler** | Clang, GCC or MSVC | |
| **Node.js and npm** | any current LTS | only with rooms, web videos or extensions: installing their Bare packages, including the Bare runtime they run on (only needed while building) |
| **python3** | 3.6 or newer | `make build` and `make test`: the feature menu and the checks of everything else here (`scripts/setup.py`); also `tests/watch_party.sh` |
| **libtorrent-rasterbar** | 2.0 or newer | only with `downloads`: the built-in torrent client |
| **ffmpeg** | any | only for `tests/watch_party.sh` |

Qt must be **6.8 or newer**. If your system's Qt is older, install Qt from the
[Qt online installer](https://www.qt.io/download-qt-installer) and point CMake at it with
`-DCMAKE_PREFIX_PATH=<path to Qt>/6.x.y/<compiler>` (for example `~/Qt/6.8.3/gcc_64`).

### Steps

From the top of the source tree, one command:

```sh
make build
```

1. It asks which features to include, with a checkbox menu (`make build FEATURES="rooms library"` skips it).
2. It checks what those features need (`scripts/setup.py`): the compiler, CMake, Ninja, Qt 6.8+ with its QML
   modules, libmpv, and Node.js with npm for rooms, web videos and extensions.
3. What's missing and your package manager (Homebrew, apt, dnf or pacman) can install, it shows as one command and
   runs only if you say yes. What it can't install for you, it explains: the Xcode command line tools on macOS
   (`xcode-select --install`), a Qt older than 6.8 from your distribution (use the Qt online installer and
   `CMAKE_PREFIX_PATH`), Homebrew itself, and on Windows everything (see [Windows](#windows)). Without a terminal it
   only checks.
4. It installs the features' Bare packages itself (`npm ci` in `p2p/` for rooms and extensions, `resolver/` for web
   videos), when they aren't installed or are out of date.
5. It builds and packages the app in `dist/`.

`make test` does the same checks for its dev build. Or with CMake directly, after installing what's above and running
`npm ci --prefix p2p` / `npm ci --prefix resolver` yourself, naming the features as options (see
[Build features](#build-features)):

```sh
cmake -S . -B build -G Ninja -DOPENRAVE_ROOMS=ON -DOPENRAVE_LIBRARY=ON   # add -DCMAKE_PREFIX_PATH=... if Qt isn't found
cmake --build build
```

That build is optimised (Release unless you pass `-DCMAKE_BUILD_TYPE`) and runs `p2p/` and `resolver/` only from inside
the app, so install it (`cmake --install build --prefix <folder>`) before using rooms or web videos. To run it straight
from the build folder instead, add `-DOPENRAVE_RUN_FROM_SOURCE=ON` (on by default in Debug builds, such as `make test`'s).

### Build features

Some parts of OpenRave are optional and **left out unless you name them**, code and all: CMake compiles a feature's
C++, QML and icons only when it's on (the lists in `CMakeLists.txt`), and what's shared reaches a feature's parts only
through `BuildFeatures` in C++ or the `Features` singleton in QML, loading its QML files by name.

| Feature | CMake option | What it adds |
|---|---|---|
| `rooms` | `-DOPENRAVE_ROOMS=ON` | Watching together, peer to peer: rooms, invites, chat, synced playback |
| `web-video` | `-DOPENRAVE_WEB_VIDEO=ON` | Video links and trailers (still off in Settings until you turn them on) |
| `cast` | `-DOPENRAVE_CAST=ON` | **Experimental.** Play on a TV over your home network: Cast devices and DLNA renderers (idea.md §7d). Converted video uses the first H.264 encoder FFmpeg has: VideoToolbox, NVENC, Quick Sync, VA-API, AMF, Media Foundation, then libx264 or OpenH264; Fedora's default `ffmpeg-free` has none of the software ones, so take FFmpeg from RPM Fusion there to convert video. A firewall must let the TVs' answers and their requests for the file in (Windows asks the first time). Links FFmpeg's libswresample and libswscale too (on Debian/Ubuntu `libswresample-dev libswscale-dev`). In progress |
| `library` | `-DOPENRAVE_LIBRARY=ON` | The library screen: its header (tabs, search, Favourites) for the sections below. Without it the app opens to the player. Keeps favourites in `library.db` through Qt SQL and its SQLite driver (on Debian and Ubuntu the package `libqt6sql6-sqlite`) |
| `movies` | `-DOPENRAVE_MOVIES=ON` | The library's movies and series from TMDB: Discover, Movies, Series, title pages and trailers (needs `library`). Without it the app never contacts TMDB |
| `iptv` | `-DOPENRAVE_IPTV=ON` | The library's live TV section: free channels from [iptv-org](https://github.com/iptv-org/iptv), on a TV-style screen (needs `library`; no TMDB key, Node.js or Bare) |
| `available` | `-DOPENRAVE_AVAILABLE=ON` | The library's Available section: recordings, and (with `movies`) movies and series linked to files, which rooms match by hash (needs `library`) |
| `requests` | `-DOPENRAVE_REQUESTS=ON` | The library's Requests section (needs `library`) |
| `downloads` | `-DOPENRAVE_DOWNLOADS=ON` | **Experimental.** The library's download client: torrents, built in or through your qBittorrent (needs `library`). Needs libtorrent-rasterbar 2.0 or newer (Homebrew `libtorrent-rasterbar`, Debian/Ubuntu `libtorrent-rasterbar-dev`, Fedora `rb_libtorrent-devel`, Arch `libtorrent-rasterbar`) |
| `voa` | `-DOPENRAVE_VOA=ON` | **Experimental.** VOA: search your own Prowlarr's indexers for movies and series, download them and import them into your library (needs `movies`, `downloads` and `available`; no extra libraries) |
| `extensions` | `-DOPENRAVE_EXTENSIONS=ON` | Extensions from `~/.openrave/extensions`, each turned on in Settings: mpv scripts, video sources, UI ([README](../README.md#extensions)) |
| `hooks` | `-DOPENRAVE_HOOKS=ON` | **Experimental**, things can break. Testing and automation: tests and agents control the running app over a local socket ([below](#controlling-the-app-hooks)). Never in a build for everyday use. `make test` always has it |

`rooms`, `web-video` and `extensions` run on the Bare runtime. Rooms and web videos each have their own package
(`p2p/` and `resolver/`, each with its own `npm ci`); extensions take the runtime from whichever of the two is
installed. A build ships only the packages of its features, and the runtime once; with none of the three, the app has
no Bare inside and you can skip `npm ci`.

A plain `make build` asks: a checkbox menu opens in the terminal (↑/↓ to move, Space to select, `a` all, `n` none,
Enter to build, `q` to cancel), and the build goes on with what you picked. Picking a library section picks the library
too (with plain CMake, a section without `-DOPENRAVE_LIBRARY=ON` stops the configure). To skip the menu (scripts, CI), list features in `FEATURES` yourself; an unknown name stops the build, and with no
terminal the build includes none. `make test` includes all of them unless you name some:

```sh
make build                                      # asks which features to include
make build FEATURES="rooms web-video library movies"   # watch together, with movies and series and web videos
make build FEATURES="rooms library iptv"        # watch live TV together: the library has just its IPTV section
make build FEATURES=rooms                       # a player with rooms
make test FEATURES="library movies"             # dev build with only movies and series
```

Then run it (the path differs by system, see below). Settings, your identity and the library cache live in
`~/.openrave`; to keep a second copy apart, start it with `OPENRAVE_HOME=/some/other/folder`.

To try a room on one machine, start two copies with separate folders, create a room in one, join with its code in the
other and click **Allow**:

```sh
OPENRAVE_HOME=/tmp/a <path to openrave>
OPENRAVE_HOME=/tmp/b <path to openrave>
```

### Other ways to build

```sh
make test      # a dev build with the test hooks (build/test): runs the unit tests, then opens the app (takes FEATURES too)
make build     # a self-contained package for this machine, in dist/ (asks which features to include)
make clean
```

`make build` puts everything the app needs inside the package (Qt, libmpv, ffmpeg, and the Bare runtime and packages
of the features you chose) and tunes it for
this exact CPU (`-march`/`-mcpu=native` and link-time optimisation), so it may not start on an older CPU of the same
kind. It's meant for your own machines: build it on the oldest one you'll run it on.

### Tests

```sh
ctest --test-dir build                  # unit tests: C++ (including IPTV's list, stream pick and tile colours, VOA's release names and Torznab), extension manifests, and the feature menu (with Python)
cd p2p && npx bare test.js --offline    # P2P core, quick checks; `npm test` runs the full one over the real DHT
cd resolver && npm test                 # web-video stream pick, offline
sh tests/watch_party.sh [host|free|video|request|channel|linked] build/test   # two app copies in one room (needs `make test`)
python3 tests/fake_cast_tv.py [--show] [--mkv]   # a pretend Cast TV on this computer, for casting without a TV (needs openssl, ffprobe; mpv for --show)
python3 tests/fake_dlna_tv.py [--show] [--mkv]   # a pretend DLNA TV (needs ffprobe; mpv for --show)
python3 tests/cast_fake_tv.py build/test/openrave.app/Contents/MacOS/openrave   # casting end to end against both (make test runs it)
python3 tests/cast_room.py build/test/openrave.app/Contents/MacOS/openrave   # casting in a room: two copies, two pretend TVs, over the DHT
python3 tests/voa_auto_local.py build/test/openrave.app/Contents/MacOS/openrave   # VOA's automation: grab on add, RSS upgrades, the cutoff, dead downloads
python3 tests/voa_local.py build/test/openrave.app/Contents/MacOS/openrave   # VOA search, grab and import, with a pretend Prowlarr (make test runs it)
python3 tests/downloads_local.py build/test/openrave.app/Contents/MacOS/openrave   # the torrent client, seeded on this computer only (make test runs it; needs libtorrent's Python bindings)
```

`ctest` also runs `tests/feature_builds.py`, which builds a few feature sets beside the test build (in
`build/test/feature-builds/`) and checks that each holds only its own parts and starts without QML errors. The first run
builds them all, so it takes a few minutes; later runs only rebuild what changed.

### Controlling the app (hooks)

A build with the `hooks` feature (every `make test` build) can be driven by tests and agents while it runs. It
listens on a local socket that only your user can open, and writes the socket's name and a random token to
`~/.openrave/hooks.json` (or `$OPENRAVE_HOME/hooks.json`), readable only by you, removed when the app quits. A client
sends the token as its first line, then one command per line, and gets one answer per command (`ok ...` or
`error ...`). For example, with `nc` and `jq`:

```sh
build/test/openrave.app/Contents/MacOS/openrave &          # or build/test/openrave on Linux and Windows
H=~/.openrave/hooks.json
{ printf '%s\nstate\nsection=iptv\n' "$(jq -r .token $H)"; sleep 1; } | nc -U "$(jq -r .socket $H)"   # nc stops when its input ends: give the answers a moment
```

Agents use the `openrave:hooks` skill (`skills/hooks/SKILL.md`), which describes the protocol, every command and how
to work with them. This repository is a Claude Code plugin that provides it:
`/plugin install openrave --marketplace openchief/openrave`.

Commands (`name` or `name=value`), everything the app does except Settings:

| Kind | Commands |
|---|---|
| Reading | `state` (section, focus, player with its video size, e.g. `704x396`, room, IPTV), `tracks`, `favorites`, `links` (linked titles), `channels=<text>`, `peers`, `live`, `shot=<file.png>` |
| Input | `key=` (Left Right Up Down Enter Space Tab I F M Escape), `click=<objectName>`, `drag=<objectName>`, `type=<text>` |
| Playing | `open=<link>`, `file=<path>`, `channel=<iptv-org id>`, `stream=<n>`, `play`, `pause`, `toggle`, `seek=<s>`, `skip=<±s>` (not on live TV), `golive`, `rate=`, `volume=<0-100>`, `mute[=on\|off]`, `audio=<id>`, `sub=<id>`, `subfile=<path>`, `quality=<height>`, `aspect=`, `crop=`, `fill=on\|off`, `fullscreen[=on\|off]`, `size=<w>x<h>`, `player`, `stop` |
| Library | `section=<tab>`, `search=<text>`, `category=<id>`, `title=movie/<id>` or `tv/<id>`, `trailer`, `favorite` (what's showing) or `favorite=movie/<id>`, `tv/<id>`, `channel/<id>`, `link=<path>` (a file, or a series' folder, to the title page showing, as its link button does), `back`, `country=<code>`, `showall=on\|off` |
| Downloads | `torrents` (the queue as JSON, with the client and any problem), `torrent=add:<magnet or .torrent path>`, `torrent=pause:<id>`, `torrent=resume:<id>`, `torrent=remove:<id>[:delete]`; click `torrentPause:<id>`, `torrentRemove:<id>` |
| VOA | `indexers` (Prowlarr's indexers as VOA sees them, and VOA's list of titles), `imports` (what was grabbed and how its import went), `voa=scan:movie\|tv` (the library folder, as the page's scan reads it), `voa=add:<kind>\|<tmdb>\|<title>\|<year>`, `voa=monitor:<kind>\|<tmdb>\|on\|off`, `voa=missing:<kind>\|<tmdb>` (search for what it wants now), `voa=anime:<tmdb>[\|on\|off]` (read or set a series' type), `voa=names:<kind>\|<tmdb>\|<name>;<name>` (other names), `voa=rss` (the 15-minute check, now), `releases` (the last search: pending, failures, results best first), `voa=movie:<tmdb>\|<imdb>\|<title>\|<year>[\|<alias>;…]`, `voa=episode:<tmdb>\|<tvdb>\|<title>\|<season>\|<episode or -1>[\|<alias>;…]`, `voa=grab:<key>`; click `voaTab:movie\|tv`, `voaAddField`, `voaFound:<tmdb id>`, `voaTitle:<tmdb id>`, `voaRemove:<tmdb id>`, `voaSearchMovie`, `voaSeason:<n>`, `voaSearchSeason`, `voaSearchEpisode:<n>`, `grab:<key>`, `showAllReleases`. Prowlarr's address and key are Settings', so not hooks' |
| Cast | `cast` (the TVs found), `cast=to:<id>`, `cast=file:<path>` (with `\|start=<s>`, `\|audio=<stream>`, `\|subs=<file>` or `\|subs=#<stream>`), `cast=play`, `cast=pause`, `cast=seek:<s>`, `cast=volume:<0-100>`, `cast=stop`, `cast=state`; `click=castButton`, `castTo:<TV name>`, `castHere`, `castStop` |
| Rooms | `room=create[:host\|all\|free]`, `room=join:<code>`, `room=leave`, `room=chat:<text>`, `room=approve:<id>`, `room=deny:<id>`, `room=kick:<id>`, `room=host:<id>`, `room=end`, `room=newcode`, `room=close`, `room=sync`, `room=panel:on\|off` |
| App | `close` (as the window's close button: it may ask first, e.g. while casting), `quit` |

Settings stay the user's. While they're open, every command except the reading ones is refused, and **Allow hooks**
there (on by default) closes the socket and removes `hooks.json` the moment it's turned off. The same commands work at
set times from start through `OPENRAVE_STEPS`, `OPENRAVE_SETTINGS_TAB=<tab>` starts with Settings open on a tab (to look at it, not change it), and `src/app/DevHooks.h` lists the other `OPENRAVE_*` variables (rooms,
scripted playback, screenshots). A command for a part the build doesn't have (`room=` without rooms, `channel=`
without IPTV, `title=` without movies) answers `error <name>: not in this build`. The download client's options can be set for a test in the scratch home's `config.ini` (`[downloads]`, as listed in
features.md). `OPENRAVE_VOA_STALL_SECONDS=<s>` shortens how long VOA waits on a download nobody seeds (30 minutes) for tests.
`OPENRAVE_TORRENT_OFFLINE=<port>` keeps the built-in
torrent client off the DHT, trackers and the router, listening on that port of 127.0.0.1 only (tests). Builds without `hooks` have none of
this.

## With Docker

Docker builds the Linux and Windows apps in a container, with every tool and library they need inside, so nothing
else goes on your machine, on any system Docker runs on. Leave out `FEATURES` and each of `make linux`, `make flatpak` and `make windows` shows the same
feature menu as `make build`, before anything starts building. A Mac app can't be built this way (Apple's tools run only on
macOS): see [macOS](#macos).

**Linux** leaves an AppImage in `dist/`: one file with Qt, libmpv, FFmpeg and the Bare packages inside, that runs
without installing anything.

```sh
make linux FEATURES="rooms web-video library movies iptv"
chmod +x dist/OpenRave-*.AppImage && dist/OpenRave-*.AppImage
```

It's built for the machine's own architecture (x86_64 or aarch64); on an Apple Silicon Mac, `ARCH=amd64` builds for
x86_64 PCs, slowly (emulated). The AppImage runs on Linux with glibc 2.41 or newer (Debian 13, Ubuntu 25.04,
Fedora 42 and later) and needs what every desktop has: X11 or Wayland, OpenGL, fonts and sound. The first build
downloads about 1 GB; later ones reuse it. The container files are in `packaging/linux/`.

**Flatpak** leaves a `.flatpak` bundle in `dist/`, small because Qt comes from KDE's Flatpak runtime, which Flatpak
fetches from Flathub when you install it. It runs sandboxed, with your home folder, the network and sound, and keeps
its own `~/.openrave` (in `~/.var/app/io.github.openchief.OpenRave/`).

```sh
make flatpak FEATURES="rooms web-video library movies iptv"
flatpak install --user dist/openrave-*.flatpak && flatpak run io.github.openchief.OpenRave
```

Flatpak builds in a sandbox of its own, so this container runs with `--privileged`. It builds libmpv and what it needs
beyond the runtime (libass, libplacebo) the first time, and keeps them in the Docker volume `openrave-flatpak-cache`
(`docker volume rm openrave-flatpak-cache` frees the space). The manifest is `packaging/linux/openrave.flatpak.yml`.

**Windows** leaves a zip in `dist/`: unzip it anywhere and run `OpenRave\openrave.exe` (Windows 10 or 11, x86_64).

```sh
make windows FEATURES="rooms web-video library movies iptv"
```

It's cross-built: the compiler is [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), and Qt, libmpv and FFmpeg are
[MSYS2](https://www.msys2.org)'s Windows builds, taken at their current versions when the image is first built (Qt's
build tools come from a Linux Qt of the same version). The first build downloads about 3 GB. The container files are
in `packaging/windows/`.

## Linux

Package names differ between distributions and versions; these are the usual ones. Check that your Qt is 6.8 or
newer (`qmake6 --version` or your package manager); if not, use the Qt online installer as above.

**Debian / Ubuntu** (Ubuntu 25.04+ and Debian 13+ ship Qt 6.8):

```sh
sudo apt install build-essential patchelf cmake ninja-build nodejs npm libmpv-dev libavformat-dev \
    libswresample-dev libswscale-dev libtorrent-rasterbar-dev qt6-base-dev qt6-declarative-dev qt6-svg-dev qt6-svg-plugins \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
    qml6-module-qtquick-dialogs qml6-module-qtquick-window qml6-module-qtcore qml6-module-qtqml-workerscript
```

**Fedora** (libmpv's and FFmpeg's headers come from [RPM Fusion](https://rpmfusion.org)):

```sh
sudo dnf install gcc-c++ patchelf cmake ninja-build nodejs npm mpv-devel ffmpeg-devel rb_libtorrent-devel \
    qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel
```

**Arch:**

```sh
sudo pacman -S base-devel patchelf cmake ninja nodejs npm mpv qt6-base qt6-declarative qt6-svg libtorrent-rasterbar
```

Then follow the [steps](#steps) and run:

```sh
./build/openrave
```

OpenRave draws with OpenGL, so it needs working OpenGL drivers (Mesa is fine). `make build` makes a `.tar.gz` in
`dist/`.

## macOS

With [Homebrew](https://brew.sh):

```sh
xcode-select --install                  # the compiler, if you don't have it yet
brew install qt mpv cmake ninja node libtorrent-rasterbar   # libtorrent only for downloads
```

Then follow the [steps](#steps) and run:

```sh
./build/openrave.app/Contents/MacOS/openrave
```

Running it from a terminal like this shows its log; you can also open `build/openrave.app` from Finder.

`make build` makes a `.dmg` in `dist/` with everything inside, ad-hoc signed. That's fine on the Mac that built it;
another Mac's Gatekeeper warns about it. If you have an Apple Developer ID, you can sign and notarise your own build:

```sh
make build CODESIGN_ID='Developer ID Application: Your Name (TEAMID)' NOTARY_PROFILE=openrave
# NOTARY_PROFILE is set up once with: xcrun notarytool store-credentials openrave
```

That signs everything inside, the P2P core's binaries included, with the hardened runtime and only the JIT permission
the two JavaScript engines need (`scripts/macos.entitlements`). The hardened runtime stops LuaJIT, so in such a
build extensions' Lua scripts don't run (their JavaScript ones do), and native add-ons inside an extension's folder
aren't signed. To try a hardened app without an ID:
`HARDENED=1 scripts/sign-macos-bundle.sh dist/darwin/openrave.app -`.

## Windows

You'll need:

- **Visual Studio 2022** (or its Build Tools) with the *Desktop development with C++* workload, which includes CMake
  and Ninja.
- **Qt 6.8+** for MSVC 2022 64-bit, from the [Qt online installer](https://www.qt.io/download-qt-installer).
- **Node.js** LTS from [nodejs.org](https://nodejs.org).
- **libmpv** for Windows: a `mpv-dev` build (for example from the
  [mpv-winbuild](https://github.com/shinchiro/mpv-winbuild-cmake/releases) project) gives you `include/mpv/`,
  `libmpv-2.dll` and either `mpv.lib` or a `mpv.def`. With only the `.def`, make the import library in the developer
  shell: `lib /def:mpv.def /machine:x64 /out:mpv.lib`.
- **libtorrent** (only for `downloads`): `vcpkg install libtorrent:x64-windows`, and add vcpkg's
  `installed\x64-windows` to `CMAKE_PREFIX_PATH`.
- **FFmpeg** for Windows: a *shared* build with headers (for example `ffmpeg-...-win64-gpl-shared` from
  [FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds/releases)), for `include\libavformat\` and the import
  libraries `avformat.lib`, `avcodec.lib` and `avutil.lib`. libmpv-2.dll has its own FFmpeg inside, with no headers.

In a **x64 Native Tools Command Prompt for VS 2022**:

```bat
npm ci --prefix p2p
npm ci --prefix resolver
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 ^
      -DMPV_INCLUDE_DIR=C:\mpv-dev\include -DMPV_LIBRARY=C:\mpv-dev\mpv.lib ^
      -DCMAKE_LIBRARY_PATH=C:\ffmpeg\lib -DCMAKE_INCLUDE_PATH=C:\ffmpeg\include ^
      -DOPENRAVE_ROOMS=ON -DOPENRAVE_WEB_VIDEO=ON -DOPENRAVE_LIBRARY=ON
cmake --build build
```

Copy `libmpv-2.dll` and the FFmpeg build's `bin\*.dll` next to `build\openrave.exe`, then make Qt's own files available once with
`C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --qmldir src\qml build\openrave.exe`, and run `build\openrave.exe`.

`make build` (which makes a `.zip` in `dist\`) needs `make` and a Unix-style shell, so run it from Git Bash or MSYS2
started inside that developer prompt. OpenRave needs OpenGL; on a machine without a working OpenGL driver it says so
and exits.
