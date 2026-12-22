# Building OpenRave

OpenRave is published as source only: there are no prebuilt downloads, so this is how you get it. Build it on the
machine you'll use it on.

- [General](#general): what every system needs, and the steps they share
- [Linux](#linux)
- [macOS](#macos)
- [Windows](#windows)

> **What's been checked:** the macOS steps have been tested. The Linux and Windows steps follow the same build and
> should work, but haven't been tested yet: if something's off, please open an issue.

## General

### What you need

| | Version | What for |
|---|---|---|
| **Qt** | 6.8 or newer, with Qt Quick, Qt Quick Controls, Qt SVG and Qt Network | the app and its interface |
| **libmpv** | any recent mpv | playing video inside the window |
| **CMake** | 3.21 or newer | configuring the build |
| **Ninja** | any | building |
| **A C++17 compiler** | Clang, GCC or MSVC | |
| **Node.js and npm** | any current LTS | installing the P2P core's dependencies, including the Bare runtime it runs on (only needed while building) |
| **ffmpeg** and **python3** | any | only for `tests/watch_party.sh` |

Qt must be **6.8 or newer**. If your system's Qt is older, install Qt from the
[Qt online installer](https://www.qt.io/download-qt-installer) and point CMake at it with
`-DCMAKE_PREFIX_PATH=<path to Qt>/6.x.y/<compiler>` (for example `~/Qt/6.8.3/gcc_64`).

### Steps

From the top of the source tree:

```sh
npm ci --prefix p2p                     # the P2P core's dependencies, exactly as in p2p/package-lock.json
cmake -S . -B build -G Ninja            # add -DCMAKE_PREFIX_PATH=... if Qt isn't found
cmake --build build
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
make test      # a dev build with the test hooks (build/test): runs the unit tests, then opens the app
make build     # a self-contained package for this machine, in dist/
make clean
```

`make build` puts everything the app needs inside the package (Qt, libmpv, ffmpeg and the P2P core) and tunes it for
this exact CPU (`-march`/`-mcpu=native` and link-time optimisation), so it may not start on an older CPU of the same
kind. It's meant for your own machines: build it on the oldest one you'll run it on.

### Tests

```sh
ctest --test-dir build                  # C++ unit tests
cd p2p && npx bare test.js --offline    # P2P core, quick checks; `npm test` runs the full one over the real DHT
sh tests/watch_party.sh [host|free|video|request] build/test   # two app copies in one room (needs `make test`)
```

## Linux

Package names differ between distributions and versions; these are the usual ones. Check that your Qt is 6.8 or
newer (`qmake6 --version` or your package manager); if not, use the Qt online installer as above.

**Debian / Ubuntu** (Ubuntu 25.04+ and Debian 13+ ship Qt 6.8):

```sh
sudo apt install build-essential cmake ninja-build nodejs npm libmpv-dev \
    qt6-base-dev qt6-declarative-dev qt6-svg-dev \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
    qml6-module-qtquick-dialogs qml6-module-qtquick-window qml6-module-qtcore qml6-module-qtqml-workerscript
```

**Fedora** (libmpv's headers come from [RPM Fusion](https://rpmfusion.org)):

```sh
sudo dnf install gcc-c++ cmake ninja-build nodejs npm mpv-devel \
    qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel
```

**Arch:**

```sh
sudo pacman -S base-devel cmake ninja nodejs npm mpv qt6-base qt6-declarative qt6-svg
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
brew install qt mpv cmake ninja node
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
the two JavaScript engines need (`scripts/macos.entitlements`). To try a hardened app without an ID:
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

In a **x64 Native Tools Command Prompt for VS 2022**:

```bat
npm ci --prefix p2p
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 ^
      -DMPV_INCLUDE_DIR=C:\mpv-dev\include -DMPV_LIBRARY=C:\mpv-dev\mpv.lib
cmake --build build
```

Copy `libmpv-2.dll` next to `build\openrave.exe`, then make Qt's own files available once with
`C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe --qmldir src\qml build\openrave.exe`, and run `build\openrave.exe`.

`make build` (which makes a `.zip` in `dist\`) needs `make` and a Unix-style shell, so run it from Git Bash or MSYS2
started inside that developer prompt. OpenRave needs OpenGL; on a machine without a working OpenGL driver it says so
and exits.
