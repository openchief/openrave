# OpenRave — P2P Watch Party App

> Watch videos in sync with friends anywhere in the world. No accounts, no servers, no cloud uploads. Peers connect directly using the Holepunch P2P stack, torrents and video are handled by best-in-class tools, and invites are as simple as reading out `472-purple-falcon-river`.

---

## 1. Goals

| Priority | Goal | How we meet it |
|---|---|---|
| 1 | **Small app size** | Qt (no bundled Chromium); heavy tools are external or native libraries |
| 2 | **Hole punching / true P2P** | Holepunch stack (HyperDHT + Hyperswarm) running in Bare |
| 3 | **Heavy lifting done right** | qBittorrent (libtorrent) for torrents, mpv for playback |
| 4 | **Works the same on every platform** | Same C++ app, same Bare P2P core, same player engine everywhere |

**Non-goals (for now):** built-in torrent search, cloud accounts, central servers, streaming DRM services (Netflix etc.).

---

## 2. Core Features

- **Rooms:** create a watch party, invite friends, chat, watch together.
- **Synced playback:** play / pause / seek / speed kept in sync across all peers (target: within ~0.15 s).
- **Torrent sharing:** host pastes a magnet link; the torrent info is shared with the room; every peer downloads and streams it independently.
- **Hyperdrive relay fallback:** peers who can't torrent (iOS, blocked networks) stream the file from the host over P2P.
- **Invites, three ways:**
  1. **Short code** (`472-purple-falcon-river`), read aloud or texted, secured with PAKE
  2. **Full link** (`openrave://join/<hex>`), tap to join
  3. **Saved contacts**, reconnect by public key, no code needed
- **Media library (Seerr-style):** search movies and TV shows (TMDB metadata, posters), map each title to a file on disk in a local SQLite database, and pick from **Available** titles when starting a party. See §7b.
- **Ready check and buffering coordination:** start only when everyone has buffered; pause all if anyone stalls.
- **Later:** voice chat, subtitles sync, reactions.

---

## 3. Architecture

```
┌──────────────────────── Qt app (C++) ─────────────────────────┐
│  UI (QML / Widgets): room, chat, controls, embedded mpv view   │
│                                                                │
│  SyncController   QbtClient        MpvController   P2PBridge   │
│  (drift, ready,   (QNetwork-       (QLocalSocket   (JSON msgs) │
│   buffering)       AccessManager)   JSON IPC)                  │
└───────┬──────────────┬─────────────────┬──────────────┬────────┘
        │              │ HTTP            │ IPC          │ stdin/stdout (desktop)
        │       ┌──────┴──────┐   ┌──────┴──────┐       │ or embedded C API (mobile)
        │       │ qBittorrent │──►│ mpv         │       │
        │       │ (libtorrent)│   │ plays file  │  ┌────┴──────────────────────┐
        │       └─────────────┘   │ from disk   │  │ Bare P2P core (JS)        │
        │        writes file      └─────────────┘  │ · Hyperswarm (rooms)      │
        │                                          │ · PAKE invites (CPace)    │
        └──────────────── signals/slots ──────────►│ · Protomux channels       │
                                                   │ · Hyperdrive relay        │
                                                   └───────────────────────────┘
```

### Components

| Component | Tech | Responsibility |
|---|---|---|
| **UI shell** | Qt 6 (C++, QML) | Room, chat, controls; one codebase for 5 platforms |
| **Torrent engine** | qBittorrent via Web API (desktop) | Download with sequential mode, report piece states |
| **Player** | mpv via JSON IPC (desktop), embedded libmpv (mobile) | Playback, precise seek and speed control, every codec |
| **P2P core** | Bare + Hyperswarm/HyperDHT, Protomux, Hyperdrive | Discovery, hole punching, encrypted connections, sync messages, file relay |
| **Media library** | Qt SQL (SQLite) + TMDB API via `QNetworkAccessManager` | Search and metadata, title → file mapping, Available list, poster cache |
| **Bridge** | `P2PBridge` interface | Sidecar backend (QProcess) on desktop; embedded Bare backend (C API) on mobile |

**Key principle:** the room and sync protocol lives in one shared module. UI shell, torrent engine and player can be swapped later without touching it.

---

## 4. Platform Plan

| Platform | Role | Torrent | Player | P2P |
|---|---|---|---|---|
| Windows | Full host | qBittorrent (external) | mpv (external, embedded via `--wid`) | Bare sidecar |
| macOS | Full host | qBittorrent (external) | mpv (external) | Bare sidecar |
| Linux | Full host | qBittorrent (external) | mpv (external) | Bare sidecar |
| Android | Guest (host later, via libtorrent) | — (v1) | embedded libmpv | Embedded Bare |
| iOS | Guest only | ❌ (App Store policy) | embedded libmpv | Embedded Bare |

Mobile guests stream from the host through the **Hyperdrive relay**.

---

## 5. Connecting Peers (how they find each other)

No server address is shipped in the app. Peers meet in the global HyperDHT.

1. **Bootstrap:** on startup, Hyperswarm contacts public bootstrap nodes (`node1–3.hyperdht.org`) only to join the DHT.
2. **Topic:** a 32-byte value that acts as the meeting point. Peers joining the same topic find each other.
3. **Announce / lookup:** host joins as `server` (announces), guest joins as `client` (looks up).
4. **Hole punch:** a DHT node coordinates; both NATs open; a direct UDP connection forms.
5. **Noise handshake:** end-to-end encrypted stream, peer identified by public key.

### Topics used

| Topic | Derived from | Purpose | Lifetime |
|---|---|---|---|
| Invite topic | `hash("openrave/invite/v1:" + nameplate)` (public part of the code only, see §6.1) | Guest finds host to run PAKE | Minutes |
| Room topic | `discoveryKey(roomSecret)` | Party members find each other | Duration of party |
| — | Peer public key | Saved contacts dial directly (`dht.connect`) | Permanent |

- Always **hash secrets** before using them as topics (DHT nodes see topics).
- Always **namespace** topics with `openrave/…`.
- **A topic is not a password.** Authenticate after connecting.

---

## 6. Invite System

### 6.1 Short code + PAKE (primary)

The code has two parts, and each does one job:

```
472-purple  -  falcon-river
└─ nameplate ┘  └─ secret ──┘
```

| Part | Job | Seen by DHT nodes? |
|---|---|---|
| **Nameplate** (`472-purple`) | **Where to meet**: hashed → invite topic | Yes, treat it as public |
| **Secret** (`falcon-river`) | **Who's allowed in**: never leaves the device except as PAKE input | No |

The PAKE password is the **full normalized code** (nameplate + secret), so a PAKE run is tied to that nameplate.

> **Why split it?** DHT nodes see topics. If the topic were `hash(ns + fullCode)`, a human-readable code (a few tens of bits of entropy) could be brute-forced **offline** from an observed announce: an attacker would hash every possible code, find the match, and then run PAKE with the correct password. PAKE's "one guess per attempt" guarantee only holds if the topic reveals nothing about the secret. Same design as magic-wormhole's nameplate + password, minus the server.

```
Host                                                Guest
generate "472-purple-falcon-river"
topic = hash(ns + "472-purple") → join as server    types code → splits it → same topic → join as client
          ◄════ DHT lookup + hole punch + Noise ════►
          sid = conn.handshakeHash
          ◄──── CPace(password = full code, sid) ────►
          ◄──── key-confirmation MACs ────►        (wrong secret = MAC fails)
          ──── {roomSecret, hostPublicKey} ───►    (encrypted under the PAKE key)
both join room topic → watch party
```

- **PAKE:** CPace (or SPAKE2) on `sodium-native` (ristretto255). **Use an audited implementation or get it reviewed. Don't roll your own crypto.**
- **Session binding:** include `conn.handshakeHash` as the CPace session ID, which defeats relay man-in-the-middle attacks.
- **One guess per attempt:** the topic leaks only the nameplate, so an attacker can't test secrets offline; each guess costs a live connection and counts toward `maxFailures`.
- **Code format:** `<3-digit number>-<word>-<word>-<word>` from a 2048-word list (e.g. BIP39).
  - Nameplate = number + first word: 1000 × 2048 ≈ 2M values (~21 bits), so two unrelated hosts rarely share a topic.
  - Secret = last two words: 2048² ≈ 4.2M values (~22 bits). With `maxFailures = 3`, an online attacker's chance per code is about 3 in 4.2M.
  - Generate all parts with a CSPRNG. Normalize (lowercase, trim, unify separators to `-`) before splitting and hashing.
- **Nameplate collisions:** if a guest finds several hosts on one topic, it runs PAKE with each and keeps the first that succeeds (`done` flag, §6.2). A collision costs the unrelated host one failure. That's acceptable because collisions are rare at ~21 bits; if it becomes a problem, add a digit to the nameplate.

### 6.2 Invite policy

| Setting | Default | Notes |
|---|---|---|
| `maxGuests` | 8 | Multi-use code for group parties |
| `maxFailures` | 3 | Too many wrong PAKE attempts → code closed, host warned |
| `ttl` | 15 min | Code expires; host stops announcing |
| `approve` | on | Host prompt: "Someone wants to join. Allow?" |

- Each connection runs its **own PAKE state**, so simultaneous guests are safe.
- Guest uses a `done` flag: accepts exactly **one** host, drops others (handles code collisions).

### 6.3 Full link (fallback, no server, no PAKE)
`openrave://join/<roomSecret-hex>`: register the URL scheme so the link opens the app directly.

### 6.4 Saved contacts
After the first party, store each other's public key. Each app listens on its own key pair; reconnect with `dht.connect(publicKey)`.

### 6.5 Alternatives considered
- **croc / magic-wormhole:** same PAKE idea, but they depend on a rendezvous/relay server and add 5–20 MB (croc is Go). Rejected in favour of PAKE over Hyperswarm: zero extra size, no server, same code everywhere.

---

## 7. Torrent Flow

1. Host pastes a magnet → `QbtClient` adds it with `sequentialDownload=true`, `firstLastPiecePrio=true`.
2. Host picks the file; all other files set to priority `0` (skip).
3. Host broadcasts `{ infoHash, magnet, fileIndex, name, size }` to the room.
4. Each desktop peer adds the same torrent to its own qBittorrent.
5. **Ready check:** poll `/api/v2/torrents/pieceStates`; ready when ~2–3 min from the start is downloaded.
6. Launch mpv on the partially downloaded file with an IPC socket.
7. **Download-edge guard:** if playback position approaches the edge of contiguous downloaded pieces, host pauses everyone ("buffering…"). Block seeks into missing regions.
8. **Format check:** warn on formats a peer can't handle; mpv covers almost everything on desktop.

> qBittorrent v5 renamed some Web API endpoints (e.g. pause → stop). Target and test a specific API version.

### Hyperdrive relay (for guests who can't torrent)
- Host adds the downloaded file to a Hyperdrive and shares the drive key.
- Guest's Bare core serves Hyperdrive byte ranges to its player (localhost HTTP or custom stream); sparse download makes seeking work.
- Host upload bandwidth is the limit (~5–8 Mbps for smooth 1080p).

---

## 7b. Media Library (Seerr-style)

A Seerr-like browser for **your own files**: search a movie or show, see its details, point it at the file on disk, and it shows up under **Available**. Metadata only: the library never searches for or downloads content.

### Flow
1. **Search:** type a name → TMDB results with poster, year and overview.
2. **Title page:** details, cast, and for TV the seasons and episodes.
3. **Map file:** pick the file with a file dialog (movie), or one file per episode (TV). The mapping is saved in SQLite.
4. **Available:** every title with at least one mapped file that still exists on disk. Files that went missing (drive unplugged, file moved) are shown as **Missing** with a "re-map" action.
5. **Watch:** in a room, the host picks an Available title → playback starts from the mapped file (§8 `title` message).

### Metadata source
- **TMDB API v3** (`api.themoviedb.org/3`), the same main source Seerr uses. Movies and TV both come from TMDB in v1.
- **API key:** the user enters their own free TMDB key in settings for v1. Don't reuse Seerr's built-in key; it belongs to their app. Whether OpenRave registers and ships its own key is an open question (§13).
- **Attribution:** TMDB's terms require their logo and the notice "This product uses the TMDB API but is not endorsed or certified by TMDB" (About screen).
- **Cache:** TMDB responses are stored in SQLite with a `fetched_at` time; posters are cached on disk under the app cache dir. Refresh after ~7 days. The library works offline.
- **Later:** TheTVDB as an optional TV/anime source (Seerr's pattern), not in v1.

### Storage
SQLite through Qt SQL (`QSQLITE` ships with Qt, so no new dependency), at `QStandardPaths::AppDataLocation/library.db`.

```sql
CREATE TABLE titles (
  tmdb_id     INTEGER NOT NULL,
  media_type  TEXT    NOT NULL CHECK (media_type IN ('movie', 'tv')),
  name        TEXT    NOT NULL,
  year        INTEGER,
  poster_path TEXT,                    -- TMDB path; image cached locally
  metadata    TEXT    NOT NULL,        -- raw TMDB JSON
  fetched_at  INTEGER NOT NULL,
  PRIMARY KEY (tmdb_id, media_type)    -- TMDB movie and TV ids overlap
);

CREATE TABLE files (
  id          INTEGER PRIMARY KEY,
  tmdb_id     INTEGER NOT NULL,
  media_type  TEXT    NOT NULL,
  season      INTEGER,                 -- NULL for movies
  episode     INTEGER,                 -- NULL for movies
  path        TEXT    NOT NULL UNIQUE,
  size        INTEGER NOT NULL,
  hash        TEXT    NOT NULL,        -- size + first/last 64 KB (OpenSubtitles-style)
  added_at    INTEGER NOT NULL,
  FOREIGN KEY (tmdb_id, media_type) REFERENCES titles (tmdb_id, media_type) ON DELETE CASCADE
);
```

- Store paths as absolute, native paths. Check `exists()` when the Available list is shown, not on every query.
- The hash is cheap (two 64 KB reads), so mapping a 20 GB file is instant.

### In a room
- Host picks a title → sends `title` (§8): `tmdbId`, `mediaType`, `season`, `episode`, `name`, `year`, `size`, `hash`.
- Each guest checks their **own** library for the same `tmdbId` (and episode) **with the same `size` + `hash`**:
  - **Match:** play the local copy. No download, no relay.
  - **No match:** fall back to the torrent (§7) or Hyperdrive relay.
- Same title is not enough: different cuts or encodes of one movie differ in length, and sync would drift scene by scene. The hash proves it's the same file.
- Guests without a TMDB key still see `name` and `year` from the message.

### Later
- Folder scan with filename parsing (`Movie.Name.2019.1080p.mkv` → TMDB search) and a confirm step.
- Watch history and "continue watching".
- TVDB as an optional source.

---

## 8. Sync Protocol

**Model:** host-authoritative, star topology (guests connect to host).

### Messages (over a Protomux channel `openrave/room/v1`)

| Message | Direction | Payload |
|---|---|---|
| `ping` / `pong` | guest ↔ host | `t0`, `t1`: clock-offset estimation |
| `state` | host → all | `playing`, `position`, `at` (host clock), `rate` |
| `ready` | guest → host | `bufferedUntil` |
| `buffering` | any → host | `position` |
| `torrent` | host → all | `infoHash`, `magnet`, `fileIndex`, `name`, `size` |
| `relay` | host → guest | `driveKey`, `path` |
| `title` | host → all | `tmdbId`, `mediaType`, `season`, `episode`, `name`, `year`, `size`, `hash` (§7b) |
| `chat` | any → all | `text`, `from`, `ts` |
| `request` | guest → host | `play` / `pause` / `seek` (host decides) |

### Clock offset
```
rtt    = now - t0
offset = t1 - (t0 + rtt/2)          // hostClock - myClock
```
Repeat several pings; keep the sample with the lowest RTT.

### Drift correction (guest)
```
target = playing ? position + (hostNow - at) : position
drift  = target - currentTime

|drift| > 1.0 s   → seek(target, exact)
|drift| > 0.15 s  → speed 1.05 / 0.95
else              → speed 1.0
```
- Host broadcasts `state` on every change **and** every ~2 s.
- Mark remotely applied seeks to avoid echo loops.
- mpv: observe `time-pos`, set `speed`, `seek <t> absolute+exact`, set `pause`.

### Multi-guest rules
- Start only when **all** guests are ready.
- If **anyone** buffers, pause everyone.
- Late joiners get current `state` immediately and seek to it.
- Disconnected guests are removed from the ready list.

---

## 9. Security & Privacy

- **Encryption:** all P2P traffic is Noise-encrypted end to end (Hyperswarm).
- **Authorization:** PAKE for short codes; room-secret check (HMAC over handshake hash) for room joins; host keeps an allowlist of guest public keys.
- **IP exposure:** peers in a swarm see each other's IP; torrent swarms see your IP. Disclose this in the app.
- **qBittorrent Web UI:** keep it bound to `127.0.0.1`; store credentials securely (OS keychain).
- **Local IPC:** authenticate local sockets with a random token passed at launch (especially TCP on Windows).
- **Crypto code:** PAKE must be audited or use a vetted library.
- **Media library:** stays local; only the title being watched is shared with the room. Searches and title lookups go to TMDB (with your IP), so disclose that. Store the TMDB key in the OS keychain.
- **SQL:** use prepared statements with bound values (`QSqlQuery::prepare`/`bindValue`) everywhere; TMDB JSON and file paths are untrusted input.

---

## 10. NAT Traversal Edge Cases

- Hole punching works on most networks but can fail (e.g. both peers on strict carrier-grade NAT / corporate firewalls).
- **Fallback:** relay through a third peer (`blind-relay`) or an optional self-hosted relay node. Relays only see encrypted bytes.
- **Optional:** run our own HyperDHT bootstrap nodes (`hyperdht --bootstrap`) for independence.

---

## 11. Project Layout

```
openrave/
├─ CMakeLists.txt
├─ src/
│  ├─ main.cpp
│  ├─ MpvController.{h,cpp}     # mpv JSON IPC (desktop) / libmpv (mobile)
│  ├─ QbtClient.{h,cpp}         # qBittorrent Web API
│  ├─ P2PBridge.{h,cpp}         # interface + SidecarBridge / EmbeddedBridge
│  ├─ SyncController.{h,cpp}    # offset, drift, ready, buffering, download-edge
│  ├─ TmdbClient.{h,cpp}        # TMDB search/details, poster cache
│  ├─ LibraryDb.{h,cpp}         # SQLite: titles, file mappings, Available list
│  └─ qml/                      # UI
├─ p2p/                         # Bare P2P core (JS)
│  ├─ index.js                  # bridge protocol (JSON lines)
│  ├─ room.js                   # Hyperswarm room, Protomux channels
│  ├─ invite.js                 # short codes, PAKE (CPace), policy
│  ├─ relay.js                  # Hyperdrive relay + range server
│  ├─ wordlist.js
│  └─ package.json
└─ docs/
   └─ idea.md
```

---

## 12. Roadmap

| Phase | Deliverable |
|---|---|
| **0. Spike** | Bare sidecar + Qt `P2PBridge`: two machines join a topic and exchange messages (proves hole punching in our setup) |
| **1. Sync MVP** | Desktop: room via full link, mpv control, synced playback of local files, chat |
| **1b. Media library** | TMDB search and title pages, map files to titles in SQLite, Available list, `title` message with local-copy match |
| **2. Torrents** | qBittorrent integration, torrent sharing, ready check, download-edge guard |
| **3. Short codes** | CPace PAKE over Hyperswarm, invite policy, host approval |
| **4. Relay** | Hyperdrive relay for guests without torrents |
| **5. Mobile guest** | Qt Android/iOS build, embedded Bare + libmpv, guest via relay |
| **6. Polish** | Saved contacts, setup wizard (detect qBittorrent/mpv), voice chat (Opus over Hyperswarm), subtitles |
| **7. Optional** | Android host via libtorrent; embed libtorrent/libmpv on desktop to remove external dependencies |

---

## 13. Risks & Open Questions

| Risk | Mitigation |
|---|---|
| Embedding Bare via C API on mobile is less documented than Electron/React Native paths | Spike early; keep the sidecar path for desktop |
| Cross-compiling Bare/libmpv for 5 platforms | CMake + vcpkg, CI from day one |
| User setup friction (install qBittorrent + mpv, enable Web UI) | Setup wizard; detect installs; consider bundling later (GPL obligations) |
| Parsing/behaviour differences across qBittorrent versions | Pin a supported API version; feature-detect |
| Hole punching failures | Relay fallback; clear error messaging |
| Qt licensing on iOS (static linking under LGPL) | Review LGPL terms or use a commercial licence for iOS |
| Battery/data use on mobile | Foreground-only; warn on mobile data |
| TMDB terms, rate limits or key revocation | Cache everything locally; user-supplied key in v1; attribution on About screen |
| Legal exposure from torrent use | No built-in search or piracy indexes; position the app for content users have rights to |

**Open questions**
- Star vs. mesh for chat resilience when the host drops?
- Max party size target (mesh limits for voice ~4–6)?
- Bundle mpv/qBittorrent, or require users to install them?
- Ship our own bootstrap/relay nodes from day one, or rely on the public DHT?
- TMDB key: user-supplied (v1) or register an OpenRave key and ship it like Seerr does?

---

## 14. Legal Note

The app is a sync and P2P tool. It should be positioned and designed for content users have the rights to share (personal files, public-domain and Creative Commons films). No integrated torrent search or links to infringing sources. The media library (§7b) only fetches metadata (titles, posters, descriptions) and maps files the user already has.
