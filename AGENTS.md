# Developing OpenRave

Rules for anyone, person or agent, changing this repository. OpenRave is a Qt 6 / QML video player built on libmpv,
with optional parts chosen at build time: P2P rooms (a Bare package in `p2p/`), web videos (`resolver/`), a TMDB
library with IPTV and favourites, extensions, and hooks. `docs/development.md` has the project layout; `docs/build.md` has the
build; `idea.md` has the design notes.

## Workflow

- Work on a branch named for the change, never on `main` directly. When it's done and checked, fast-forward `main`
  to it locally, then delete the branch.
- Commit and push only when asked. Commit with `TZ=UTC` and the repository's configured no-reply identity: no
  personal email, and no local time zone or machine details in commits.
- Commit messages: a plain subject saying what changed for the user, then a body saying why, in full sentences.
  Separate unrelated work into separate commits.
- Never install software on someone's machine yourself (brew, apt, npm -g, pip...). Say what to run. `make build`
  installs only after asking the user (`scripts/setup.py`).
- Never touch the user's own data (`~/.openrave`) or their running app unless asked. Test in a scratch
  `OPENRAVE_HOME`.

## Build features

Every optional part is a build feature, off unless asked for (`make build` builds just the player with none; `make
test` turns on all). A new optional part, torrents included, gets a feature from its first commit:

1. `src/app/Features.h`: a `BuildFeatures` constant and a property on the QML `Features` singleton.
2. `CMakeLists.txt`: an `OPENRAVE_<NAME>` option, the name in `OPENRAVE_FEATURES`, and its C++, QML and icons in its
   own `if(OPENRAVE_<NAME>)` lists; `tests/feature_builds.py`: its types in `OWNER`.
3. `Makefile`: the name in `KNOWN_FEATURES`.
4. `scripts/choose_features.py`: its description (and `EXPERIMENTAL` if it is); `scripts/setup.py`: what it needs.
5. The feature tables in `README.md` and `docs/build.md`, and its section in `docs/features.md`.

Code for a feature is left out of builds without it, not just hidden: shared C++ reaches it behind
`#ifdef OPENRAVE_<NAME>`, and shared QML never names its types, only loads its files by name when `Features.*` says so
(a guarded one-line use of its singleton is fine). Keep Bare packages out of the app when no feature needs them.

## Names and wording

- Never write the name of the web-video site in code, comments, UI strings, docs or commit messages. Say "web video"
  or "the video site". The one exception is the npm package name in imports and `package.json`/lock files.
- Never name other streaming services, even as a design reference.
- OpenRave is published as source only, under GPL-3.0: no prebuilt binaries or store releases.
- UI text is short, plain and specific: say what happened and what to do next.

## Security

- Room peers are untrusted. They send IDs (a web video's ID, an iptv-org channel ID and stream index), never URLs or
  file paths, and every ID is validated on both sides (`p2p/index.js` and `src/room/P2PBridge.cpp`). Members open
  things from their own copies of the data.
- Data from the network (TMDB, iptv-org, logos, streams) is untrusted: validate IDs before using them in paths, strip
  line breaks from anything that becomes a header, and cap sizes.
- Everything OpenRave saves lives under `AppHome` (`~/.openrave`), owner-only. Write files with `QSaveFile`, so a crash
  never leaves half a file.
- Hooks (`src/app/DevHooks.h`) exist only in builds with that feature, listen only on a local socket with a token, and
  never change Settings.

## Code

- Fix the root cause in the shared code, once, not in each caller and not in the hooks. Before changing a function,
  find all its callers.
- Make the smallest change that does the whole job, and reuse what's here before adding anything. No new dependency
  for a few lines.
- Comments say why, in one line, where the code can't. Keep them true when the code changes.
- Each way of opening something in `MpvPlayer` starts with `stopResolving()`, which drops whatever the last open left
  pending. Check that something can be opened before stopping what plays.

QML lessons from this codebase:

- A binding that calls an invokable (`IptvClient.logoColor(id)`, `Favorites.has(...)`) needs a dependency on a
  property with a change signal. Write `IptvClient.revision >= 0 ? IptvClient.logoColor(id) : ""` or
  `Favorites.items.length >= 0 && Favorites.has(...)`. A comma expression loses the dependency when compiled ahead of
  time.
- Don't take keyboard focus while someone is typing, and don't take it when the small player comes or goes.
- A `DragHandler` grabs presses and starves the buttons on top of it; use one `MouseArea` for drag and tap.
- A dialog must close when its owner hides, and must tell the user's own dismissal apart from a programmatic close.
- An item centred with `anchors.centerIn` needs a width, or its text lays out at zero width.
- Don't rebuild a model that a `ListView`, `Repeater` or carousel shows on every change of an unrelated value.

## Testing

Check every change the way a user would see it, not just that it compiles:

- `make test` builds a dev build with every feature and hooks, and runs `ctest`: the C++ unit tests, extension
  manifests, the feature menu and the build checks.
- `cd p2p && npx bare test.js --offline` for the P2P core; `cd resolver && npm test` for the resolver.
- `sh tests/watch_party.sh host|free|video|request|channel|linked build/test` runs two app copies in one room and checks
  that they stay in step.
- `python3 tests/fake_cast_tv.py [--show]` and `tests/fake_dlna_tv.py` are pretend TVs on this computer: test casting
  against them (`tests/cast_fake_tv.py` does, in `make test`; `tests/cast_room.py` in a room, over the DHT), and only
  cast to someone's real TV after asking (it takes over their screen).
- Drive the running app with the `openrave:hooks` skill (`skills/hooks/SKILL.md`): open things, press keys, click,
  read `state`, take screenshots and look at them. Wait on `state` rather than fixed sleeps.
- When a test fails, find out why before changing it. A fix you didn't see work isn't done: say what wasn't checked.

## Docs

When behaviour changes, update the README (what users get, in a line), `docs/features.md` (what each part does, in
detail), `docs/build.md` (building and the hooks commands), `idea.md` (design notes), and `skills/hooks/SKILL.md` if
hooks change.
