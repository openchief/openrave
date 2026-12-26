# OpenRave's features

Everything OpenRave does, part by part. The player is always in; the rest are [build features](build.md#build-features)
you choose when you build it, and a part you leave out isn't in the app at all.

- [The player](#the-player-always-in), including playing on a TV (`cast`)
- [Media library](#media-library-library-with-movies-iptv-available-requests-downloads): movies, series, Favourites
- [Live TV](#live-tv-iptv-a-library-section)
- [Downloads](#downloads-downloads-experimental): the torrent client
- [VOA](#voa-voa-experimental): finding movies and series on your indexers
- [Rooms](#rooms-rooms): watching together
- [Web videos](#web-videos-web-video)
- [Extensions](#extensions-extensions)
- [Hooks](#hooks-hooks-experimental): for tests and AI agents
- [Where data is stored](#where-data-is-stored)
- [Security notes](#security-notes)

## The player (always in)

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

## Media library (`library`, with `movies`, `iptv`, `available`, `requests`, `downloads`)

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

## Live TV (`iptv`, a library section)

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

## Downloads (`downloads`, experimental)

- A torrent client in the library (the ⇅ button behind the header's **<** arrow): paste a magnet link or pick a
  .torrent file, and it downloads with its progress, speed, time left, seeds and peers; pause, resume, show it in its
  folder, or remove it (keeping or deleting its files). Torrents carry on where they were after a restart.
- **Built in** by default (libtorrent), saving to `Downloads/OpenRave` in your home folder, or a folder you pick in
  **Settings → Downloads**. Or use **your own qBittorrent**: turn on its Web UI, then give its address, username and
  password in Settings. OpenRave then lists and controls only the torrents in its `openrave` category, never your
  others.
- **Seeding** stops at a ratio of 1.0 or after 7 days, whichever comes first, and the torrent shows as Done; change
  either, turn both off, or turn seeding off altogether (a torrent then stops as soon as it's downloaded).
- **Settings → Downloads** has every option, also in `config.ini`'s `[downloads]` to edit by hand (read at start;
  a value that doesn't check out falls back to its default):

  | Option | `config.ini` | Default |
  |---|---|---|
  | Download / upload at most (KB/s; empty or 0: no limit) | `downloadLimit`, `uploadLimit` | no limit |
  | The limits for peers on your local network too | `limitLocal` | off |
  | Seed after downloading; stop at a ratio, or after days | `seeding`, `ratioLimit`, `seedDays` | on, 1.0, 7 |
  | Torrents downloading / seeding at once (the rest queue), connections at most | `maxActiveDownloads`, `maxActiveSeeds`, `maxConnections` | 3, 5, 200 |
  | Listening port (0: any), opening it on the router (UPnP, NAT-PMP) | `listenPort`, `portForwarding` | 6881, on |
  | Finding peers through the DHT, and on your local network | `dht`, `localPeers` | on, on |
  | Encryption: `prefer`, `require` or `off` | `encryption` | prefer |
  | Download in order, to play while downloading | `sequential` | off |
  | Write a log of the download client | `debugLog` | off |

  With qBittorrent, speed, seeding and download order apply to OpenRave's torrents only (per torrent); the queue
  and network are qBittorrent's own settings.
- **Debug log** (for now an option for finding out what went wrong): `~/.openrave/downloads/client.log`, which
  becomes `client.log.1` at 10 MB. It has libtorrent's messages (errors, trackers, connections, the router, the DHT)
  and what OpenRave asked of the client; never passwords, keys or session cookies.
- OpenRave comes with no torrents, search or indexers; you bring the links. What you download, and sharing it while
  seeding, is up to you and the law where you live. Torrenting shows your IP address to the other peers.

## VOA (`voa`, experimental)

Video Organizer Automation: what Radarr does for movies and Sonarr for series, in one section of the library (the
film-strip button behind the header's **<** arrow). It's being built in stages (idea.md §7e); this is the first.

- **Your own indexers.** In **Settings → VOA**, give your [Prowlarr](https://prowlarr.com)'s address and its API key
  (Prowlarr's Settings → General). OpenRave reads Prowlarr's indexers and searches each through its Torznab (torrents)
  or Newznab (Usenet) feed, with what that indexer supports: a movie by its TMDB or IMDb ID where it can, else by name
  and year. OpenRave comes with no indexers and suggests none.
- **Your list.** Add movies and series from TMDB on the VOA page (Movies or Series, then the add field). Pick one to
  search: a movie in one go; a series by season (**Whole season** for season packs) or by episode.
- **Results** come in as each indexer answers, best first: those that match what you asked for (by title, including
  TMDB's other names for it, year, season and episode), torrents with seeds before those without, then quality (2160p
  before 1080p, then Remux, Bluray, WEB-DL, WEBRip, HDTV), PROPER and REPACK, and seeds. Each shows its quality, size,
  seeds, indexer, age and group; those that don't match are hidden, with why, until you show them. Release names are
  read with rules from Radarr and Sonarr.
- **Grab** sends a torrent to the download client (`downloads`): its magnet, or the .torrent fetched through Prowlarr.
  Usenet results show, but downloading them comes later.
- **Import.** Set a Movies and a Series folder in **Settings → VOA**. When something VOA grabbed has downloaded, it
  goes there, named as Radarr and Sonarr name things: `Movies/Title (Year)/Title (Year) WEBDL-1080p.mkv`,
  `Series/Title (Year)/Season 01/Title (Year) - S01E02 - Episode Name WEBDL-1080p.mkv`. A season pack is split into
  its episodes; samples stay behind; subtitles come along, renamed the same. Each file is a hardlink of the download
  where the disk allows, so it keeps seeding with no extra space, and a copy where it doesn't. It's linked to its
  title, so Play on its page plays it. **Activity**, on the VOA page, shows what was grabbed and how its import went.
  Without the folder set, a finished download waits and is imported once it is.
- **An existing library.** **Find movies in my folder** (or series) reads the folder, matches each entry to TMDB by
  name and year, and lists them: sure matches can be added together, the rest one by one after a look. Added ones
  join VOA's list and are linked where they are; nothing moves.
- **Quality profiles and custom formats**, as in Radarr: a profile is the qualities wanted (worst to best), the one
  that's good enough (the cutoff), whether to upgrade, and how custom formats score with a minimum score; a custom
  format is a named set of conditions on a release (its name or group matching a pattern, its resolution, source,
  codec or HDR; each can be required or turned around). Any, HD and Ultra-HD come built in. Edit them in
  **Settings → VOA** or in `~/.openrave/voa-profiles.json`. Each title has its profile, picked on its VOA page;
  search results show each release's score and, when turned down, why.
- **Monitored titles** (on when added; a switch on their page) are looked after by VOA itself: a title is searched as
  soon as it's added (a series season by season), and every 15 minutes the indexers' newest releases are read for
  anything a monitored title still wants: a movie without a good enough file, each aired episode of a series without
  one, or a whole season's pack when none of it is there. The best release its profile takes is grabbed, and upgrades
  follow until the cutoff; an upgrade's import replaces the file VOA put there before (never one you put there).
  **Search now** looks again at once. A download with nobody to download from for 30 minutes is dropped, its release
  never grabbed again, and the next best taken. All of this runs while OpenRave is open.
- **Anime and daily shows.** Releases numbered straight through (`[Group] Show - 12`, batches `01 ~ 12`) are placed
  by TMDB's "Absolute" episode group or, without one, by counting aired episodes; releases named by air date
  (`Show.2026.12.26`) by TMDB's air dates. A series is taken for anime when TMDB has it as Animation from Japan; the
  **Anime** switch on its page changes that. Anime is also searched as its indexers name it ("Title 12"). **Other
  names** on a title's page are names releases use that TMDB doesn't know (a fansub group's romanization, say
  "Sousou no Frieren"): they count like its title in searches, RSS and imports. A name carrying two titles
  ("Romaji (English)", "A | B") matches either.
- Not yet: Usenet downloads
  (those results are shown as not matching, with why). With qBittorrent on another computer, imports need its
  download folder to be reachable here under the same path.
- What you search for and download is up to you and the law where you live. Prowlarr's links carry its API key, so
  OpenRave never shows, logs or shares them; the key is kept in `config.ini`, like the TMDB key.

## Rooms (`rooms`)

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

## Web videos (`web-video`)

- Off in Settings until you turn them on. Then the player also takes a video link, title pages get a **Watch
  trailer** button and can play the trailer behind their backdrop, and the control bar offers each viewer their own
  video quality. In a room, a link from whoever controls playback opens for everyone.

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

## Extensions (`extensions`)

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

## Hooks (`hooks`, experimental)

For developers, not everyday use: tests and AI agents (through the `openrave:hooks` skill in `skills/hooks/`) control
the running app over a local socket. They open files and links, press keys, click, read the app's state and take
screenshots, so a change can be checked the way a person would see it. The socket is on this computer only and needs
a token, and hooks never change your settings; still, anything running as you can drive the app while it's on, so
build it only for testing. The commands are in [build.md](build.md#controlling-the-app-hooks).

## Where data is stored

Everything OpenRave saves lives in `~/.openrave` (override with `OPENRAVE_HOME`), readable only by you:
`config.ini` for settings (and which extensions are on), `library.db` for your favourites, linked files, and VOA's list and its grabs (only with
`library`; an older `favorites.json` is read into it once), `downloads/` for the built-in torrent client's state (each torrent's resume data, and the session; only with
`downloads`; the files themselves go to the download folder), `node_priv_key.json` for your identity (keep it private;
deleting it makes you a new person to every room; only with rooms), `metadata/` for TMDB artwork, `video/` for recent
web-video lookups and their session (only once web videos are on), `iptv/` for the channel list and recent stream
checks (only with `iptv`), `extensions/` for your extensions and
`extension-data/` for what they keep. Rooms and chat are kept in memory only.

## Security notes

Invite codes are random and long, so nobody can guess one or work it out from what the network sees, and guests and
members prove the code to each other without sending it: someone without the code can't pose as the room or turn
guests away. A code can still be forwarded, so getting in the first time takes a person in the room clicking
**Allow** (only the host, if the room was created that way); join requests show a 12-character key so you can check
who is asking. If a code gets around, the host makes a new one. Details and known limits are in [`idea.md`](../idea.md) §6.
