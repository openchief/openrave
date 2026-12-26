# OpenRave — P2P Watch Party App

> Watch videos in sync with friends anywhere in the world. No accounts, no servers, no cloud uploads. Peers connect directly using the Holepunch P2P stack, torrents and video are handled by best-in-class tools, and invites are as simple as pasting a code.

---

## 1. Goals

| Priority | Goal | How we meet it |
|---|---|---|
| 1 | **Small app size** | Qt (no bundled Chromium); heavy tools are external or native libraries |
| 2 | **Hole punching / true P2P** | Holepunch stack (HyperDHT + Hyperswarm) running in Bare |
| 3 | **Heavy lifting done right** | qBittorrent (libtorrent) for torrents, mpv for playback |
| 4 | **Works the same on every platform** | Same C++ app, same Bare P2P core, same player engine everywhere |

**Non-goals (for now):** bundled or suggested indexers (VOA searches only the user's own, §7e), cloud accounts, central servers, streaming DRM services (Netflix etc.).

---

## 2. Core Features

- **Rooms:** create a watch party, invite friends, chat, watch together.
- **Synced playback:** play / pause / seek / speed kept in sync across all peers (target: within ~0.15 s).
- **Torrent sharing:** host pastes a magnet link; the torrent info is shared with the room; every peer downloads and streams it independently.
- **Hyperdrive relay fallback:** peers who can't torrent (iOS, blocked networks) stream the file from the host over P2P.
- **Invites, three ways:**
  1. **Invite code** (a random UUID), copied and pasted; anyone already in the room can approve the join (§6.1)
  2. **Full link** (`openrave://join/<hex>`), tap to join
  3. **Saved contacts**, reconnect by public key, no code needed
- **Live TV:** free channels from iptv-org's public list on a TV-style screen; in a room everyone tunes in to the host's channel. See §7c.
- **Media library (Seerr-style):** search movies and TV shows (TMDB metadata, posters), map each title to a file on disk in a local SQLite database, and pick from **Available** titles when starting a party. See §7b.
- **Ready check and buffering coordination:** start only when everyone has buffered; pause all if anyone stalls.
- **Later:** voice chat, subtitles sync, reactions.

---

## 3. Architecture

```
┌──────────────────────── Qt app (C++) ─────────────────────────┐
│  UI (QML / Widgets): room, chat, controls, embedded mpv view   │
│                                                                │
│  SyncController   QbtClient        MpvPlayer       P2PBridge   │
│  (drift, ready,   (QNetwork-       (libmpv render  (JSON msgs) │
│   buffering)       AccessManager)   API, in QML)               │
└───────┬──────────────┬─────────────────┬──────────────┬────────┘
        │              │ HTTP            │ IPC          │ stdin/stdout (desktop)
        │       ┌──────┴──────┐   ┌──────┴──────┐       │ or embedded C API (mobile)
        │       │ qBittorrent │──►│ mpv         │       │
        │       │ (libtorrent)│   │ plays file  │  ┌────┴──────────────────────┐
        │       └─────────────┘   │ from disk   │  │ Bare P2P core (JS)        │
        │        writes file      └─────────────┘  │ · Hyperswarm (rooms)      │
        │                                          │ · Invite codes + approval │
        └──────────────── signals/slots ──────────►│ · Protomux channels       │
                                                   │ · Hyperdrive relay        │
                                                   └───────────────────────────┘
```

### Components

| Component | Tech | Responsibility |
|---|---|---|
| **UI shell** | Qt 6 (C++, QML) | Room, chat, controls; one codebase for 5 platforms |
| **Torrent engine** | qBittorrent via Web API (desktop) | Download with sequential mode, report piece states |
| **Player** | libmpv rendered into a QML item (OpenGL render API), all platforms | Playback, precise seek and speed control, every codec |
| **P2P core** | Bare + Hyperswarm/HyperDHT, Protomux, Hyperdrive | Discovery, hole punching, encrypted connections, sync messages, file relay |
| **Media library** | Qt SQL (SQLite) + TMDB API via `QNetworkAccessManager` | Search and metadata, title → file mapping, Available list, poster cache |
| **Bridge** | `P2PBridge` interface | Sidecar backend (QProcess) on desktop; embedded Bare backend (C API) on mobile |

**Key principle:** the room and sync protocol lives in one shared module. UI shell, torrent engine and player can be swapped later without touching it.

**Build features:** every optional part (rooms, web videos, the library and each of its sections, extensions, hooks)
is chosen at build time, and one that's off is left out, not hidden: CMake compiles its C++, QML and icons only when
it's on. What's always there reaches a part only through a seam that a build without it can skip:
- C++: `#ifdef OPENRAVE_<NAME>` where shared code calls into a part (`MpvPlayer` opening a channel, `DevHooks`).
- Playback: `PlayerControl` is play, pause, seek and opening links; `SyncController` (rooms) derives from it and adds
  the room. The player view makes whichever the build has, by name.
- QML: a part's files are loaded by name (a `Loader`, or `Qt.createComponent` for a popup or a holder of pages) and
  only when `Features` says it's built; a one-line reference to a part's singleton is guarded by its `Features` flag.
  The library's sections each bring their own pages (`MoviesPages.qml`, `IptvPages.qml`) to `LibraryView`.
`tests/feature_builds.py` (ctest) builds a few feature sets and checks each holds only its own parts.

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
| Invite topic | `BLAKE2b("openrave/invite/v2:" + code)` (§6.1) | Guest finds the room's members and asks to join | Until the host makes a new code or closes invitations |
| Room topic | `discoveryKey(roomSecret)` | Party members find each other | Duration of party |
| — | Peer public key | Saved contacts dial directly (`dht.connect`) | Permanent |

- Always **hash secrets** before using them as topics (DHT nodes see topics).
- Always **namespace** topics with `openrave/…`.
- **A topic is not a password.** Authenticate after connecting.

---

## 6. Invite System

### 6.1 Secret code + shared approval (built, Phase 0)

The code finds the room and proves you were given it; **anyone already in it decides** who gets in, like gather.town:
everyone gets the request and the first answer counts.

- **Format:** a random UUID v4, e.g. `1b4e28ba-2fa1-41d2-883f-0016d3cca427` (**122 random bits**). Copied and pasted,
  not read out.
- **Generation:** 16 bytes from the CSPRNG with the version and variant bits set.
- **Typing:** case-insensitive, with or without its dashes. Anything that isn't a UUID v4 is rejected before touching
  the network.
- **Sharing:** every member sees the code (room panel), not just the creator.
- **Two keys from one code:** the invite topic, `BLAKE2b("openrave/invite/v2:" ‖ code)`, which DHT nodes see; and the
  code key, `BLAKE2b("openrave/invite-key/v1:" ‖ code)`, which never leaves a member or guest. With 122 bits nobody
  can work the code out from the topic, so the topic finds the room but only the code key proves anything.
- **The knock, both ways:** a guest's first line carries `BLAKE2b(key = code key, "openrave/invite-knock/v1" ‖
  handshakeHash ‖ role)`, and so does every member's. Members ignore a guest whose knock is wrong (it has only the
  topic, or an old code still found in the DHT's records); a guest drops a link whose knock is wrong before reading
  anything else on it, so someone who only saw the topic can't answer as a fake room or send a decline.
- **Code:** `p2p/invite.js`.

```
Members (host and guests alike)                         New guest
every member: join invite topic = BLAKE2b(ns + code)    types code → normalize → same topic → join as client
as a server, once inside the room
          ◄════ DHT lookup + hole punch + Noise ════►   one link to each member it finds
          ───────── {auth, knock, name} ───────────►   each member's first line; the guest drops a link
                                                        whose knock doesn't prove the code
          ◄───────── {invite: 1, knock, name} ──────     same first line to every member; knock proves the
                                                        current code, keyed by the code key over this session
each member's app: the request joins the room panel's list (Allow / Decline)
first member to answer:
          ──── {secret, ticket} or {denied: 1} ─────►   over the Noise session, to the approved key; the ticket
                                                        (invite "all", not from the host) is the member's signature
allowed:  guest proves the secret to the other members on the links it already has ({auth, ticket});
          their requests close (join-closed) and those links become member links
denied:   guest closes every link; the request leaves every member's list
```

- **Why the guest reuses its links:** Hyperswarm keeps one link per peer, so the link a guest used to ask a member must become its member link; a second connection would not open.
- **Any member can decline.** A decline ends only that member's answer: the guest is told ("Someone in the room
  declined. Others can still let you in.") and keeps waiting until every member it asked has declined or the request
  times out, so one member who declines everyone can't keep everyone out.
- **Two rooms answering one code:** after the first secret arrives, the guest waits 1.5 s for every member's proof, and
  joins only if all of them proved that same secret. Links that didn't prove the code were already dropped, so two
  rooms both proving it means the code reached someone it shouldn't have; the guest refuses, saying so.

> **Why approval, not just the code?** A code can be forwarded or leaked. The code proves someone was given it, not
> who they are, so the first time in still takes someone in the room clicking Allow.

**Known limits:**
- No one can tell a stranger with a leaked code from the friend who was invited; the dialog shows the requester's self-chosen name and the first 12 hex characters of their key. Approve only when you expect someone.
- With invite `"all"` (the default), the most trusting member decides; a room can require the host's approval instead (invite `"host"`, §6.6).
- Each app shows one request at a time; a second simultaneous request replaces the first, which another member can still answer or which then expires (§6.2).

### 6.1b PAKE upgrade (planned, Phase 3)

Make the code itself prove the guest is the invited friend, so approval becomes optional.

- **Split the code:** a public **nameplate** picks the invite topic; the rest is a **secret** that never reaches the DHT. The PAKE password is the full normalized code, so a run is tied to its nameplate (magic-wormhole's design, minus the server).
- **PAKE:** CPace (or SPAKE2) on `sodium-native` (ristretto255), session ID = `conn.handshakeHash` to defeat relay man-in-the-middle. **Use an audited implementation or get it reviewed. Don't roll your own crypto.**
- **One guess per attempt:** an attacker can't test secrets offline; each guess costs a live connection and counts toward `maxFailures`.
- **Mostly done by the UUID code (§6.1):** the code is already too long to guess and never reaches the DHT; the
  knock already proves it both ways without sending it. PAKE would matter again only for a short code meant to be
  read aloud.
- **Collisions:** a guest that finds several hosts runs PAKE with each and keeps the first that succeeds (`done` flag, §6.2); each collision costs the unrelated host one failure.

### 6.2 Invite policy

| Setting | Value | Status |
|---|---|---|
| `approve` | always on, shared | **Built.** Every member gets the request in the room panel's list, never a dialog that takes over the window; the first answer counts and it leaves everyone's list. Host-only option and auto-admit of known members: built (§6.6). |
| Approval timeout | 60 s | **Built.** An unanswered request is dropped. At most 8 wait at once, 2 from one address; a new one pushes out the oldest unanswered, so a stranger with the code can't lock real guests out from one machine. |
| Find-room timeout | 60 s | **Built.** Guest gives up with "no room found for that code" and can retry. |
| `done` flag | — | **Built.** Guest takes a secret that every member's proof agrees with (see above) and upgrades its other links to member links. |
| `maxGuests` | 8 | Planned. Multi-use code for group parties (today the code stays open while anyone is in the room). |
| `maxFailures` | 3 | Planned with PAKE. Too many wrong attempts → code closed, room warned. |
| Request limits | 8 open, 1 new / 3 s | **Built.** Per member: when full, *new* requests are refused (never the oldest evicted), and at most one new request is shown every 3 s, so spam can't push a real request out. Someone with the code and many keys can still keep these full: the host's answer is a new code or closing invitations. |
| Unproven links | 32, 4 per address | **Built.** Links that haven't proved the secret or the code yet; more are refused at once (Hyperswarm retries), so they can't pile up for the 10 s an unproven link may wait. The swarm's own limit is raised to 128, so they can't keep members from dialling each other. |
| New code / close | host | **Built.** The host makes a new code (the old one stops working: members leave its topic, drop its open requests, and refuse knocks for it, even from peers still finding them through old DHT records) or closes invitations until the next new code. |
| `ttl` | 15 min | Planned. Code expires; members stop announcing. |

### 6.3 Full link (fallback, no server, no PAKE)
`openrave://join/<roomSecret-hex>`: register the URL scheme so the link opens the app directly.

### 6.4 Saved contacts
After the first party, store each other's public key. Each app listens on its own key pair; reconnect with `dht.connect(publicKey)`. Room keys differ per room (§6.6), so contacts need their own key derived from the master seed.

### 6.5 Alternatives considered
- **croc / magic-wormhole:** same PAKE idea, but they depend on a rendezvous/relay server and add 5–20 MB (croc is Go). Rejected in favour of PAKE over Hyperswarm: zero extra size, no server, same code everywhere.

### 6.6 Identity and host control (built, Phase 0b; media option enforced from Phase 1)

Goal: nobody can act as another member, and the room creator decides who may approve joins and control playback.
Like a blockchain validator (Cosmos `priv_validator_key.json`), each install has a private key on disk; unlike a
blockchain, the room needs **no voting**: the host signs the room's rules and every member checks the signature.

#### Identity

- **Master key file:** `<OpenRave home>/node_priv_key.json` (see `src/app/AppHome.h`), created on first launch, mode `0600`,
  plain JSON: `{"version": 1, "seed": "<64 hex>"}` (32 bytes from the CSPRNG). Never overwritten: a file that exists
  but can't be read or parsed is an error the app shows, not a reason to make a new key. The Qt app owns the file
  (`src/room/NodeKey.h`, so the sidecar needs no file access) and hands the seed to the sidecar as its first stdin line.
- **Per-room key:** `roomSeed = BLAKE2b(key = seed, "openrave/room-key/v1" ‖ inviteCode)`, then
  `crypto_sign_seed_keypair(roomSeed)`. Hyperswarm gets this key pair, so the Noise handshake proves it on every link.
  - Derived from the **invite code** because a guest only knows the code before joining. A kick rotates the room
    secret, not the code. The host can make a new code (§6.2): members keep their key while they stay, but someone
    who leaves and comes back with the new code has a new key, so is let in like a newcomer once more.
  - Same room → same key, so a member who crashes and comes back is recognised. Different rooms → unrelated keys, so
    DHT observers and other rooms can't link them.
  - The sidecar creates one swarm per room (it already restarts on every leave), built once the code is known.
  - Not a guarantee of identity across rooms: a peer's key means "the same install as before in this room", nothing more.
- **Lost or deleted file:** a new identity. Rooms you were in no longer recognise you; you ask to join like anyone else.

#### Room state: a signed ledger (`p2p/roomstate.js`)

The room state is a short hash chain of ops, like a tiny blockchain with one block producer (the host). Replaying the
chain from its first op gives the state.

```
entry = { room, i, prev, by, op, key, via, opts, sig }
sig   = Ed25519(by's room key, "openrave/room-state/v2" ‖ JSON in fixed field order)
prev  = BLAKE2b(previous entry ‖ its sig)
```

| Op | Signed by | Effect |
|---|---|---|
| `create` | creator | First entry. `room` = 32 random bytes (stays when the secret rotates), `opts` = `{invite, media}`, host = creator |
| `add` key, via | host | Appends a member (join order). `via`: the member whose ticket let it in (invite `"all"`), or null when the host let it in |
| `kick` key | host | Removes and bans the member and everyone it brought in (through `via`, at any depth; never the host) |
| `invite` key | host | Moves invitations to a new code's topic (`key`), or closes them (null) |
| `handover` key | host | Makes that member the host |
| `succeed` proof | a member | Takes over from a host that is gone; the old host moves to the end of the list. `proof`: an election (the old host's signed roster and votes from a majority of it) or a fallback (below) |
| `here` | host | No change: the host answers a takeover while it's still around, and wins the fork |
| `close` | host | Ends the room; nothing can follow it |

| State | Meaning |
|---|---|
| `opts.invite` | `"all"` (any member approves joins) or `"host"` (only the host) |
| `opts.media` | `"host"` (only the host controls playback) or `"all"` |
| `members` | Member keys in join order, host first. Doubles as the auto-admit list and the succession order. At most 64 (`MAX_MEMBERS`): adds alone can never use up the entries removal and closing need, and a full room admits no new unlisted members |
| `via` | Who brought in whom. Each member the host let in brings in at most 8 (`MAX_BROUGHT`), counting everyone those bring in, so one member holding the secret can't fill the room with keys of their own, and one kick undoes all of it |
| `invites` | `"first"` (the code the room was created with), a later code's topic, or `"closed"` |
| `banned` | Kicked keys: refused even with a valid proof or an approval, and firewalled by Hyperswarm |

- **Options are fixed at creation** (only `create` carries `opts`). Create form defaults: invite `"all"`, media `"host"`.
- **Only the host signs**, except `succeed`. A member that approves a guest (invite `"all"`) sends the secret and a
  **ticket**: its signature over `"openrave/ticket/v1" ‖ room ‖ guest key`. The guest shows the ticket with its proof
  to every member; the host appends the guest with `via` = that member when it proves the secret on its link. The
  secret alone lets no unlisted key in: whoever holds it could otherwise hand it to keys without end. Members count a
  share's unlisted keys too, so it can't overflow before the host's adds reach them, and drop any that turn out over it.
- **Spread:** the whole chain goes to a member once it has proved the secret (never to an unproven peer), with
  `{secret}`, and in a `{chain}` line after every change; members pass a newer chain on. At most 256 entries, so it
  fits one 256 KiB line; the last 16 are kept for kick, hand-over, succession and end, so a room that filled up with
  joins and answered takeovers can still be run. Every field is type-checked before any crypto runs, and a line that still makes the sidecar
  throw only closes that peer's link.
- **Choosing between two chains:** a valid chain that extends ours wins. If they fork, at the first difference:
  - two entries by the host of that moment: the host equivocated. The one seen first stays (so a key that once held
    the role can't rewrite the room from there) and the equivocating key is reported;
  - the host's entry against a takeover: the host wins, however much was built on the takeover. A takeover stands
    only while the host never answers, i.e. it is really gone; otherwise any member could sign a takeover and one
    more entry and take the role from a host that is still there;
  - two takeovers: the member earlier in the list, then the lower signature.

#### Host powers

| Action | How |
|---|---|
| Approve joins | With invite `"host"`, other members don't list the request and ignore `{invite}` requests; only the host answers |
| Control playback | With media `"host"`, members accept `play`/`pause`/`seek` only from the host; with `"all"`, the host applies any member's `request` and broadcasts `state` (§8). Enforced from Phase 1 |
| Kick | New state removes and bans the key; the host makes a new room secret and sends `{rekey, at, sig}`: signed by the kick's author over room, kick index and secret, so members pass it on to members not linked to the host, and only the newest kick's secret is taken. Everyone moves to the new room topic. The kicked peer's links are closed. A listed member whose link was down through the kick comes back proving the old secret: instead of closing the link, the other side sends its chain and that `{rekey}` (both checked on arrival), and it moves over |
| End room | State with `closed: true`; members disconnect and show "the host ended the room" |
| New code, close invitations | An `invite` entry. With a new code the host also sends `{code}`; members check it against the signed topic and pass it on, and the app shows it only once the topic is announced (a guest who looks earlier finds nobody, and Hyperswarm won't look again for minutes). States after a kick never go to the kicked peer, so it can't learn the new topic |
| Hand over | State signed by the current host with `host` set to the chosen member |

#### Host leaves (automatic succession)

An election, after Raft's: a takeover needs proof that most of the room lost the host, not one member's word.

- **Roster:** every 3 s, and on every join and leave, the host signs `{seq, members}`: the members linked to it now
  (`seq` is its clock). Members keep the newest one and pass it on.
- **Asking:** a member that has been without the host for 10 s asks for votes, in roster order, 5 s apart: `{elect: {d,
  attempt, roster}}`, where `d` is the entry the takeover would be. Without a majority after 4 s it asks again with
  the next `attempt`.
- **Voting:** a member signs `{room, host, i: d, attempt, candidate}` only if it has been without the host for 10 s
  too, is on the same state, hasn't voted for someone else in that attempt, and the candidate's roster isn't older
  than its own.
- **Majority:** of the roster, counted once per member the host let in (a member and everyone it brought in share one
  vote, so a member's own keys can't make a majority). The `succeed` entry carries the roster and the votes; every
  member checks the host's signature on the roster and each vote's signature. Two majorities of one roster share a
  voter, who votes once per attempt, so an attempt elects at most one member.
- **What this stops:** a member jumping the queue, and a takeover while most of the room can still see the host (they
  won't vote). An elected takeover is accepted even by members who still see the host, and beats the host's own later
  entries: a majority lost it, like a new term in Raft.
- **No majority (too few left):** after 2 minutes without a host, the first member in line (of everyone listed) takes
  over on its own word, a *fallback*. Others accept it only once they've been without the host for 90 s themselves,
  and the host's own entry beats it, as an election does. Room sizes: host + 1 member elects that member; host + 2
  elects only if both are there, otherwise the fallback after 2 minutes.
- **The old host's answer** (to a fallback): if it lost every link and no member has synced with it since, the claim is fair: it steps
  down, however long it was gone. If the claimant signed it over a link to the host that was already up, the claimant
  could see the host: misbehaviour, removed. Otherwise the host answers with `here`, at most once per 30 s; a claim
  inside that window is answered when it ends, so members who can't see the host don't keep it. A member that makes
  3 different claims while the host is there is removed (an honest member cut off from the host claims at most once
  each time it loses the host).
- **Forks** (e.g. the room split in two): resolved by the rule above; the losing side adopts the winner's chain.
- **Moves made on a losing branch are undone:** a member remembers the secret it entered with and the one each kick
  it followed moved to. When the winning chain no longer has the kick whose secret it holds (a claimant kicked and
  rekeyed on its own branch), it moves back to the newest secret the winning chain still has, instead of staying on
  a topic only the losing side knows. The invite topic follows the chain the same way.
- **A returning ex-host** (rejoining with an empty chain) simply adopts the room's chain and is a normal member.

#### Rejoin

- A guest whose key is in the signed `members` (and not `banned`) gets the secret from any member automatically: no
  dialog. They still type the invite code, since the room secret lives only in memory.

#### Verifying who sent what

- **Every link** is a Noise session: the handshake proves the peer holds the private key of its public key, and the
  peer's id *is* that key. Everything on a link is therefore authenticated; no peer can speak on another's link.
- **Room-state entries** are Ed25519-signed by their author's room key and checked against the host the previous entry
  allows, so they stay verifiable when relayed by other members.
- **Host commands sent directly** (`{rekey}` today; playback commands in Phase 1) are accepted only on the host's own
  link. Phase 1 commands that must travel through other members get signed envelopes like room-state entries.
- **Misbehaviour:** a member that sends a room state whose signatures or field types fail (or for another room),
  claims the host role over a link to the host that was already up, or signs two versions of the room as host, can't
  be honest. The host removes and bans it; other members (who can't sign a removal) drop the link. Either way the app
  is told which member it was. Not treated this way: a wrong proof of the secret (an honest peer can hold the old
  secret right after a kick) and a `{rekey}` from a non-host (two sides can briefly disagree on who is host); both are
  just ignored.

#### Limits

- A modified app can ignore the rules on its own machine; it can't make honest members accept its actions.
- A kicked user still knows the code and can ask to join with a new key file; someone must click Allow (with invite
  `"host"`, only the host), or the host makes a new code.
- Anyone with the code and many keys can keep the join queue full (§6.2); nothing can tell those keys from a real guest
  before someone looks at the request. A new code ends it until the code leaks again.
- Rooms on the v1 ledger and v2 apps can't share a room: the chain doesn't verify, so a guest on the other version
  can't get in.
- Splits during succession resolve to one host when the groups meet again; changes made by the losing side are lost.
- Saved contacts (§6.4) need a separate contact key, since room keys differ per room by design.

---

## 7. Torrent Flow

**Built so far (build feature `downloads`, experimental):** a download client, built in (`TorrentEngine`, libtorrent,
polled once a second on the GUI thread; resume data in `<home>/downloads/`) or the user's qBittorrent (`QbtClient`, Web
API v2, only its `openrave` category), behind one `DownloadBackend`. Magnets and .torrent files; seeding stops at a
ratio or a number of days (1.0 / 7 by default). Rooms don't share torrents yet; the steps below are the plan for that.
Next: VOA (§7e), which finds releases through the user's own indexers and hands them to this client.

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

A Seerr-like browser over TMDB: discover and search movies and series, open a title's page, link it to your own
files, and keep a watchlist and room requests. It shows what exists and what you have; downloading comes with torrents
(Phase 2), and only when you approve a request.

### Layout
- **Sections are build features:** `movies` brings Discover, Movies, Series and title pages; `iptv`, `available`,
  `requests` and `downloads` their own; the `library` feature is the screen they share (header, search, Favourites).
  A build shows the sections it has and opens on the first of them (Discover, else IPTV, else Available).
- **Header drawer:** Favourites, the other sections, the player and (outside a room) the room's door wait behind a
  **<** arrow left of Settings. Open, they slide out leftwards and search and the category hide; picking one folds
  it unless Settings → Interface keeps it open; Esc folds it. It starts closed. In a room the door shows beside
  Settings instead, at the far right.
- **Narrow header** (the room open, a small screen): it gives way step by step rather than running under the room.
  Closed: the tabs become one menu, then the category goes into that menu, then search becomes a button. Open: the
  tabs become one menu, then hide, leaving the drawer. The stage keeps 480 px (the room narrows first), and below 780 px the room
  takes the whole window.
- **Top bar:** the sections as tabs; a search field that searches everything; the drawer's arrow, Settings (and the
  room, while in one). It's see-through over a page's hero and turns solid as the page scrolls.
- **Discover:** a full-width hero that cycles through this week's trending titles (backdrop, the title's logo, "#N in
  trending this week", facts, overview, More info), then rows of wide backdrop cards: trending today, popular movies
  and series, coming soon, top rated, on the air.
- **Movies / Series:** the same layout: a hero of the most popular, then rows (in cinemas, coming soon, top rated, and
  one per genre; Series also has Anime).
- **Title page:** backdrop, poster, year, runtime, genres, rating, overview, cast (people photos), and for series the
  seasons and episodes. Actions: round icons (the trailer once a file is linked, ☆ Favourite, 🔗 Link media) over one
  wide button: **Play** (a linked file; a series' last played episode; a movie with several copies asks which), else
  **Watch trailer**, else **Link media**; **Find file** when every linked file is gone. Episode cards each have a link
  button, and a linked one plays on a click. Later: **Add to watchlist**, **Request** (in a room).
- **Available:** every title you've linked to a file (missing files show as Missing): the hero, then rows of Movies
  and Series; then the player's recordings.
- **Requests:** your **watchlist** (on this machine only) and the room's **requests** (see below).
- **Pause screen:** the full player, paused and left alone for a while (7 s by default; Settings → Playback), hides
  its controls and shows what's playing on a left-side fade, like a hero card: title logo, facts and description
  from TMDB for a linked title (an episode's own), a channel's logo and country, else the title. The first move,
  click or key only dismisses it. Each viewer's own, in a room too; library builds only (PauseScreen.qml).
- **Player:** playing a title opens the full player. Browsing while it plays shrinks it to a small floating window inside
  the app; one click goes back. Closing that window keeps playback going, and a **theatre** button at the top right
  returns to the player.

### Metadata source
- **TMDB API v3** only, as Seerr does: movies, series and anime alike. TVDB or AniList could be added later.
- **Key:** OpenRave ships a TMDB key so the library works with no setup; Settings takes the user's own key instead (if
  ours is rate-limited or revoked). The key is given to the build (`OPENRAVE_TMDB_KEY`), not committed to the repo,
  though anyone can still read it out of a binary.
- **Attribution:** TMDB's terms require their logo and "This product uses the TMDB API but is not endorsed or certified
  by TMDB" (Settings → About).

### Cache: nothing fetched twice
Everything lives under `~/.openrave/metadata/`, readable only by the user:

| Folder | What | Kept |
|---|---|---|
| `api/` | TMDB responses, one file per request (hash of the URL) | refreshed after 24 h for lists, 7 days for title pages; used offline |
| `titles/<movie\|tv>-<id>/` | that title's poster and backdrop | until the title is removed |
| `people/` | actor and crew photos, one per person, shared by every title they're in | always |
| `stills/` | episode stills, by TMDB image path | always |

- Images are named by TMDB's own image path (unique per picture), so a photo used by 50 films is downloaded once.
- QML asks for images through one image provider (`image://art/...`), which serves from disk or downloads and saves.

### Requests
- **Watchlist:** titles you want to watch, in `library.db`, only on your machine.
- **Room requests:** a member requests a title; everyone in the room sees the list (who asked, poster, title). The host
  (or anyone, in an invite-`all` room) can:
  - **Link a source:** if they have the file, link it and play it for the room (members open their own copies by match).
  - **Approve:** marks it to be downloaded; the download itself arrives with torrents (Phase 2).
  - **Dismiss.**
- Room requests live with the room (in memory, like chat), signed by nobody: a request is just a suggestion.

### Storage
Everything OpenRave saves lives in one folder, **`~/.openrave`** (override with `OPENRAVE_HOME`), created readable only by the user: `config.ini` (settings, e.g. username) and `library.db`. Paths come from `src/app/AppHome.h`.

SQLite through Qt SQL (`QSQLITE` ships with Qt, so no new dependency), at `~/.openrave/library.db` (`LibraryDb.h`),
with the `library` feature. Favourites live there too (`favorites`: kind, id, added, the shown fields as JSON); an
older `favorites.json` is read in once (`PRAGMA user_version` 1). Linking (`MediaLinks.h`, feature `available`) adds:

```sql
CREATE TABLE titles (
  media_type   TEXT    NOT NULL CHECK (media_type IN ('movie', 'tv')),
  tmdb_id      INTEGER NOT NULL,        -- TMDB movie and TV ids overlap
  info         TEXT    NOT NULL,        -- what the title page showed (FavoritesData::entry), as JSON
  added        INTEGER NOT NULL,
  last_season  INTEGER,                 -- a series' episode last played, for Play
  last_episode INTEGER,
  PRIMARY KEY (media_type, tmdb_id)
);

CREATE TABLE files (
  id          INTEGER PRIMARY KEY,
  media_type  TEXT    NOT NULL,
  tmdb_id     INTEGER NOT NULL,
  season      INTEGER,                 -- NULL for movies
  episode     INTEGER,                 -- NULL for movies
  path        TEXT    NOT NULL UNIQUE, -- canonical; a file linked again moves to the new title
  size        INTEGER NOT NULL,
  hash        TEXT    NOT NULL,        -- SHA-1 of the size and the first and last 64 KB (MediaLinksData::fileHash)
  added       INTEGER NOT NULL,
  FOREIGN KEY (media_type, tmdb_id) REFERENCES titles ON DELETE CASCADE
);
```

- Store paths as absolute, native paths. Check `exists()` when the Available list is shown, not on every query.
- The hash is cheap (two 64 KB reads), so mapping a 20 GB file is instant.

### In a room
- The host plays a linked file → its playback state's `file` entry carries `title`: `{kind, id, season, episode, hash}`
  (TMDB IDs; season and episode -1 for a movie) beside the file's `name` and `size`. Never a path. Both the sidecar
  (`cleanTitle`) and `P2PBridge` check every field.
- Each guest checks their **own** library for the same `tmdbId` (and episode) **with the same `size` + `hash`**:
  - **Match:** play the local copy. No download, no relay.
  - **No match:** the open dialog says the host's file isn't linked here; open your copy by hand. Later: fall back to
    the torrent (§7) or Hyperdrive relay.
- Same title is not enough: different cuts or encodes of one movie differ in length, and sync would drift scene by scene. The hash proves it's the same file.
- Guests without a TMDB key still see `name` and `year` from the message.

### Later
- Folder scan with filename parsing (`Movie.Name.2019.1080p.mkv` → TMDB search) and a confirm step, so Available fills
  itself.
- Watch history and "continue watching".
- TVDB as an optional source.

---

## 7c. Live TV (IPTV, built; build feature `iptv`)

A library section of free-to-air channels, played by libmpv like anything else. OpenRave hosts and relays nothing.

### Source
- [iptv-org](https://github.com/iptv-org/api) (CC0): `channels`, `streams`, `logos`, `countries`, `categories` and
  `blocklist` JSON. Downloaded at most once a day into `~/.openrave/iptv/` (If-Modified-Since), read from there, also
  offline. Closed, NSFW and blocklisted channels are dropped.
- No guide data yet (XMLTV is the option, later).

### Screen (`src/qml/iptv/`)
- One country (the system's region at first, then the last picked) in rows by category, biggest first, "Other" last.
  The header's search covers every country; its category pill narrows the rows.
- Tiles show the logo on its own colour: the tint is kept only if the worst-contrast tenth of the logo's pixels still
  reaches 2.5:1, else near-white or near-black (`IptvCatalog::tileColor`).
- Arrow keys and Enter, or the mouse; <kbd>I</kbd> or right-click lists a channel's streams.

### Stream checks and choice
- Tiles on screen ask for their streams to be checked: 4 at a time, 5 s timeout, the first 4 KB read (an HLS playlist
  or video counts as working). Results are kept 3 h in `checks.json`. Channels with no working stream are hidden
  unless **Show all channels** is on.
- Default stream: the highest quality among working ones, else among unchecked ones, never a dead one
  (`IptvCatalog::bestStream`). The player's **Stream** menu switches between the rest.

### Live playback
- A 10 s cushion, opt-in (Settings → Playback, `liveCushion` in config.ini; `MpvPlayer.liveCushion`): live opens with
  `cache-pause-initial` and `cache-pause-wait=10`, so play starts, and restarts after a stall, with 10 s read ahead. It
  runs that far behind the edge, and a slow host is ridden out instead of freezing. Off, it plays at the edge.
- A minute's rewind: what has played stays in a seekable cache (`demuxer-max-back-bytes` 192 MiB, `force-seekable` for
  plain TS). `MpvPlayer.liveBack` is how far back the cache reaches (at most 60 s), `liveAhead` what's read ahead.
  ← and the skip buttons move 10 s within it, a bar shows the last minute, and in all playback never falls more than a
  minute behind live by rewinding. Rewinding is local: a room shares only live TV's play and pause.
- A LIVE mark. How far behind live is counted by a clock (time paused, plus what was rewound), not the stream's own
  length, which moves in whole segments. Clicking it seeks forward by that within what's read ahead (the cache keeps
  reading while paused), or reopens a stream with no length when that isn't enough.

### In a room
- The host's `file` (§8) carries `channel` (the iptv-org ID) and `stream` (its index), never a URL; each member opens
  it from their own copy of the list. A member with control asks with a `channel` control (media `all` rooms).
  The p2p core checks both fields' shape. Only play and pause are shared for live TV; each viewer catches up alone.

### Later
- Programme guide (XMLTV), favourites, channel numbers.

---

## 7d. Cast (built; build feature `cast`)

Play what OpenRave plays on a TV: Cast devices (Chromecast, Google TV, Android TV, TVs with Cast built in) and DLNA
renderers (most other smart TVs). Its own feature, not part of the library: a player-only build can cast too.

### What casts
- **Files on this computer:** served by OpenRave over the home network (`MediaServer`: one file, random port, random
  token in the link, byte ranges for seeking, only to the TV's address, only while casting). Sent as they are when
  the TV plays them; else repackaged (MKV → MP4, no quality loss); else converted: only what the TV can't decode
  (usually the sound; video as H.264 at the source's size, at most 1080p, with the hardware encoder where there is
  one). A seek in a converted stream restarts the conversion there.
- **IPTV channels and stream links:** straight to the TV; relayed through OpenRave when they need headers (referrer,
  user agent) the TV won't send, or when the TV turns the link down (then probed and converted as needed). Probing a
  link reads the network, so it runs off the UI thread. Copied AAC from TS/HLS goes through `aac_adtstoasc`.
- **Web videos:** always relayed, picture and sound merged into one stream (the site's links work only from here).
- **Subtitles:** the chosen one, converted to WebVTT and sent to the TV (DLNA only where the TV takes a subtitle link);
  ASS styling is lost. **Audio:** the chosen track; changing it restarts the stream on the TV at the same spot.
- **On the TV:** the title, and artwork for linked titles and channels (the TV fetches it from TMDB or the logo host).

### Using it
- A cast button in the player's control bar, between volume and full screen, opens **Play on**: This computer, then
  each TV found as "Name · Cast" or "Name · DLNA", the last used first; "No TVs found. Make sure your TV and this
  computer are on the same Wi-Fi." when there are none.
- A **session**: once a TV is picked, everything played goes to it until This computer is picked again.
- While casting, the player shows a card like the pause screen (artwork, title, details) and "Playing on <TV>", with
  the control bar up as the remote. Volume and mute are the TV's own.
- Back to This computer: it carries on here from the TV's position, and the TV stops. Quitting while casting asks
  first. A TV that disappears: it carries on here, paused, with a note.

### In a room
- Allowed and in step. When the host casts, the room follows the host's TV (its position is the room's clock).
  A member who casts has their TV steered to the host by seeks only (TVs rarely change speed), within about a second.
- Others see a small TV mark beside a member who casts: a `casting` flag in the room protocol, checked on both sides,
  never the TV's name.

### How it's built (`src/cast/`)
- **CastDevices:** finds TVs on Qt's own sockets: mDNS (`_googlecast._tcp`) and SSDP (DLNA MediaRenderer). Names
  and device descriptions from the network are untrusted and capped; a DLNA description is only fetched from the
  same local network, so a fake device can't point OpenRave elsewhere.
- **CastV2Client:** TLS to port 8009 and the protocol's few protobuf messages, encoded by hand (no protobuf library);
  launches Google's free Default Media Receiver (no registration); LOAD, play, pause, seek, volume, status. Cast TVs
  use self-signed certificates: accepted, since everything stays on the local network.
- **DlnaClient:** AVTransport (set link, play, pause, seek, position by polling), RenderingControl (volume),
  DIDL-Lite metadata (title, type, length when known); what a TV plays from its `GetProtocolInfo`. Streams always go
  through OpenRave for DLNA TVs. Subtitles aren't sent to them yet: makers each do them differently (CaptionInfo...).
  `CastTarget` is what both clients share, so CastSession and everything above it doesn't care which a TV speaks. Cast TVs don't say which codecs they take: a guess
  from the model, and conversion when a TV refuses a file.
- **CastPipeline:** FFmpeg (libavformat/libavcodec, plus libswresample and libswscale): probe, then straight /
  repackage / convert; relays links and merges web video's picture and sound.
- **CastSession:** the QML singleton (devices, the TV in use, state, position, volume, play, stop). While casting,
  OpenRave's own player keeps the video open, paused and silent: it still knows the title, tracks, subtitles and
  stream links. `PlayerControl` sends play, pause and seek to whichever is active, so rooms switch in one place.
- macOS: the app's Info.plist says why it uses the local network and declares `_googlecast._tcp`, or the system never
  asks and finds nothing.
- No new packages beyond FFmpeg's libswresample and libswscale (part of FFmpeg; on Debian/Ubuntu their -dev packages).

### Stages
1. Cast and files on this computer: discovery, the Cast client, the file server, repackaging and conversion,
   subtitles, audio track, the button, list and card, the session rules; a fake Cast receiver and `cast` hooks for
   tests.
2. IPTV channels, stream links (straight or relayed) and web videos (relayed).
3. DLNA: discovery, control, formats from the TV, a fake renderer for tests.
4. Rooms: the host's TV as the room's clock, members' TVs steered, the TV mark.

### Risks
- Cast TVs don't report codecs: a real TV may refuse a file the guess allowed (then it's converted).
- DLNA TVs vary: some ignore seek or subtitles, or report position badly.
- Converting 4K HEVC without a hardware encoder is heavy on a laptop.
- A TV's position comes about once a second, so room sync with one is looser than OpenRave's own player.

## 7e. VOA: Video Organizer Automation (planned; build feature `voa`)

One part doing what Radarr (movies) and Sonarr (series) do, inside the library, in its own section; music later.
Built in stages, each checked before the next:

1. ✅ **Download client** (`downloads`, §7): built in (libtorrent) or the user's qBittorrent.
2. ✅ **Indexers and search:** the user's own Prowlarr, as Torznab feeds (Jackett speaks the same, later), and Newznab
   for Usenet. A parser reads release names (title, year, season and episode, quality, source, codec, group, anime
   absolute numbers, air dates). Manual search on a movie or episode, ranked, then grab.
3. ✅ **Import:** rename into Movies/ and Series/ folders (hardlink, else copy, so seeding goes on), link to the title
   (MediaLinks), split season packs; scan and match an existing library.
4. ✅ **Automation:** monitored titles, RSS checks, quality profiles and custom formats, upgrades to a cutoff, new seasons.
   Runs while the app is open (tray), not as a service. Anime numbering from TMDB's episode groups.
5. **Usenet:** releases go to the user's SABnzbd or NZBGet.

Built so far for stage 2 (`src/voa/`): `Indexers` reads Prowlarr's `/api/v1/indexer` and each indexer's Torznab caps,
searches each with the best params its caps allow (tmdbid/imdbid/tvdbid, else `q` with title and year or SxxEyy),
parses and matches results (`ReleaseParser`, aliases from TMDB's alternative titles), ranks them (match, seeded,
quality, PROPER, seeders) and grabs: a magnet (Torznab attr, guid, or built from the info hash) or the .torrent from
Prowlarr's download link, which is rebuilt on the configured Prowlarr and read with redirects off (Prowlarr answers
magnets with a 301). Prowlarr's links carry its API key: never logged, shown or sent anywhere.

Stage 3 (`VoaImport.h`, `Indexers`): a grab is remembered in `library.db` (`voa_grabs`) with every ID its torrent may
be listed under (from the magnet's btih/btmh, or the .torrent's info SHA-1 and truncated SHA-256), so it's found in the
client's list whichever ID the client uses. When it's complete, its files are read on a worker thread, placed with
`link()` / `CreateHardLinkW` or copied, and linked through `MediaLinks` back on the GUI thread. Names are made safe
(`VoaImport::safeName`): nothing from a release or TMDB can climb out of the library folder. The scan reads folder
names with `ReleaseParser`; matching to TMDB is the page's, and only "sure" matches (same normalized title, year
within one) can be added together.

OpenRave ships no indexers and suggests none: like Radarr and Sonarr, it searches only what the user connects, and
what they download is on them. Rooms aren't part of it in v1 (they already match linked files by hash).

## 8. Sync Protocol

**Model:** host-authoritative, star topology (guests connect to host). Who the host is, and whether members may
control playback, comes from the signed room state (§6.6); the host role can move by hand-over or succession.

### Connection handshake (built)

Every connection starts with one JSON line before any room traffic. Today the whole channel is newline-delimited JSON over the Noise stream; Protomux replaces it later.

| First line | Sent by | Meaning |
|---|---|---|
| `{auth, knock, name, chain, ticket}` | room member | `BLAKE2b(key = roomSecret, "openrave/room-auth/v1" ‖ handshakeHash ‖ role)`. The receiver checks it in constant time against the other role, so echoing a proof back fails. Wrong or missing within 10 s → dropped. `knock` proves the current invite code to a guest (§6.1). `ticket` only from a member the host hasn't listed yet (§6.6). |
| `{invite: 1, knock, name}` | guest with a code | Asks to join; becomes a join request on every member it reaches (§6.1). `knock` = the same keyed hash with the code key and `"openrave/invite-knock/v1"`: proof of the current code. |
| `{secret, chain, ticket}` / `{denied: 1}` | member → guest | The first member's answer to an invite. |

`name` is a self-chosen display name (≤ 24 characters). It is untrusted: the app strips control and invisible formatting characters before showing it as `name (a1b2c3)` (`src/room/PeerName.h`, unit-tested). A label that matches one already seen in this room for a different key (a 6-character prefix takes seconds to grind) is shown with 12 characters instead. Chat text gets the same cleaning (capped at 4,000 characters); each member may send 20 messages per 5 s and the app keeps the last 500 lines.

### Playback (built, Phase 1)

Today these are JSON lines on the member links (Protomux later). The sidecar checks types and ranges and enforces
who may send what; `SyncController` does the rest.

| Wire line | From → to | Meaning |
|---|---|---|
| `{media: {playing, position, rate, file: {name, size}, waiting: [ids]}, at}` | host → members | The room's playback, on every change and every 2 s. Accepted only on the host's own link. The sidecar turns `at` into the member's clock before the app sees it |
| `{control: {action, position, rate}}` | member → host | `play` / `pause` / `seek` / `rate` (0.25–4); the host's sidecar passes it on only in a media-`all` room, and the host applies it like its own click |
| `{ready: "none" \| "ready" \| "buffering"}` | everyone → everyone | Whether our player has a file and is playing smoothly. Sent to all, so a new host already knows |
| `{ping: t0}` / `{pong: t0, t}` | every link, every 2 s | Clock offset: the lowest-RTT of the last 8 samples |

- **Media option** (signed at creation, §6.6): `host` (only the host controls the room's playback; members may still
  pause their own player, and play catches them up), `all` (members' requests go to the host), or `free` (free play:
  everyone controls their own player and nobody waits; the host still sends its state, and **Sync to host** jumps a
  member once to the host's position, play/pause and speed, then plays off the remaining gap for 6 s).
- **Ready rule:** the room plays only while nobody with a file is buffering (`waiting` lists who it waits for).
  Members who haven't opened a file don't hold the room up, so someone only chatting doesn't block everyone.
- **Late joiners** get the host's last state as soon as they've taken the link as a member (their first `{ready}`),
  and work out where the film is now from its `at`.
- **Files:** everyone opens their own copy; the host's file name and size are shown to members, with a warning when
  their file's size differs. Torrents (Phase 2) make this automatic.
- **Limits:** the host sends at most 20 states per 5 s and each member 10 requests and ready changes; more are dropped.
- **Shortcut:** states reach only members linked to the host. In the mesh almost everyone is; if not, sign and relay.

### Messages (planned, over a Protomux channel `openrave/room/v1`)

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
|drift| > 0.1 s   → speed 1.05 / 0.95, until within 0.03 s
else              → speed 1.0
paused: |drift| > 0.04 s → seek (no speed can fix a still frame)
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
- **Authorization:** room members must prove the room secret on every connection (keyed BLAKE2b over the handshake hash, bound to the connection role; built, §8). Short codes: shared approval by any member (built), PAKE planned (§6.1b). Built (§6.6): a per-room key derived from `node_priv_key.json`, and a host-signed room state with the member list, bans and host-control options.
- **IP exposure:** peers in a swarm see each other's IP; torrent swarms see your IP. Disclose this in the app.
- **qBittorrent Web UI:** keep it bound to `127.0.0.1`; store credentials securely (OS keychain).
- **Local IPC:** authenticate local sockets with a random token passed at launch (especially TCP on Windows).
- **Crypto code:** PAKE must be audited or use a vetted library.
- **Live TV:** fetching the list and checking streams contacts iptv-org (via GitHub) and each broadcaster's server (with your IP). Rooms share channel IDs, never stream URLs, so a member can't send another to an arbitrary address. Requests nobody clicked (stream checks, logos) go only to public hosts: names and addresses on a local network are refused, also after a redirect (`PublicHost.h`; a host that resolves differently on the second lookup still gets through). Remote logos decode as PNG, JPEG or WebP only.
- **HTTPS streams:** certificates are checked (`tls-verify`, which libmpv before 0.42 left off). A stream that fails says so and offers **Open anyway** for that one stream.
- **Media library:** stays local; only the title being watched is shared with the room. Searches and title lookups go to TMDB (with your IP), so disclose that. Known limit: the TMDB key is kept in `config.ini` under `~/.openrave` (owner-only), not the OS keychain; that would need a new dependency (QtKeychain) or per-platform code, for a read-only key.
- **Sidecars:** the P2P core and the web-video lookup run with the user's own rights, unsandboxed. Peers and the network only ever reach them through validated IDs. Options if that changes: bubblewrap on Linux (not always installed), a sandbox-exec profile on macOS (deprecated by Apple), nothing simple on Windows.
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
│  ├─ MpvPlayer.{h,cpp}         # libmpv drawn into a QML item (OpenGL)
│  ├─ Drift.h                   # how members follow the host: seek or nudge speed
│  ├─ QbtClient.{h,cpp}         # qBittorrent Web API
│  ├─ P2PBridge.{h,cpp}         # interface + SidecarBridge / EmbeddedBridge
│  ├─ SyncController.{h,cpp}    # offset, drift, ready, buffering, download-edge
│  ├─ TmdbClient.{h,cpp}        # TMDB search/details, poster cache
│  ├─ LibraryDb.{h,cpp}         # SQLite: favourites; MediaLinks: titles, file mappings, Available list
│  └─ qml/                      # UI
├─ p2p/                         # Bare P2P core (JS)
│  ├─ index.js                  # bridge protocol (JSON lines), room join + auth, invite flow
│  ├─ room.js                   # (later) room logic split out of index.js, Protomux channels
│  ├─ invite.js                 # invite codes (UUID v4): generate, normalize, invite topic, code key
│  ├─ roomstate.js              # signed room ledger: make, verify, choose between forks (§6.6)
│  ├─ relay.js                  # Hyperdrive relay + range server
│  ├─ test.js                   # sidecars over the real DHT: invite, approve, deny, intruder, chat
│  └─ package.json
├─ Makefile                     # release builds: darwin, linux, windows, android
└─ idea.md
```

---

## 12. Roadmap

| Phase | Deliverable |
|---|---|
| **0. Spike** ✅ | Bare sidecar + Qt `P2PBridge`, room dock (Ctrl/⌘+B), invite codes with shared approval, room-secret auth, usernames, chat. Tested with several instances on one machine; **still to prove:** two different networks |
| **0b. Identity & host control** ✅ | `node_priv_key.json` + per-room keys, host-signed room state, invite/media options in the Create form, auto-admit on rejoin, kick, end room, hand-over and automatic succession (§6.6). Media option enforced in Phase 1 |
| **1. Sync MVP** (in progress) | ✅ libmpv player in the window, synced play/pause/seek of local files, clock offset, drift correction, media option enforced, buffering holds the room. Player controls over the video: ±10 s, speed (room-wide, a `rate` request in media-`all` rooms), audio/subtitle tracks and volume (per viewer), full screen. **Still to do:** test across two networks |
| **1b. Media library** | Seerr-style sidebar (Discover, Movies, Series, Available, Requests), TMDB search and title pages, artwork cache, link files to titles, watchlist and room requests, floating player; `title` message with local-copy match |
| **1c. Live TV** ✅ | iptv-org list with daily cache, TV-style screen, stream checks, best-stream default and Stream menu, live catch-up, rooms tune in by channel ID (§7c) |
| **2. Torrents** | ✅ download client (built in or qBittorrent). **Still to do:** torrent sharing in rooms, ready check, download-edge guard |
| **3. Invite limits** | `maxGuests` / `ttl`; PAKE (§6.1b) only if a short, read-aloud code comes back |
| **4. Relay** | Hyperdrive relay for guests without torrents |
| **5. Mobile guest** | Qt Android/iOS build, embedded Bare + libmpv, guest via relay |
| **6. Polish** | Saved contacts, setup wizard (detect qBittorrent/mpv), voice chat (Opus over Hyperswarm), subtitles |
| **7. Optional** | Android host via libtorrent; embed libtorrent on desktop to remove the qBittorrent dependency |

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

The app is a sync and P2P tool. It should be positioned and designed for content users have the rights to share (personal files, public-domain and Creative Commons films). No bundled indexers or links to infringing sources: VOA (§7e), like Radarr and Sonarr, searches only the indexers the user connects through their own Prowlarr, and what they download is on them. Live TV (§7c) only plays links from iptv-org's public list of free channels and hosts or relays none of them. The media library (§7b) only fetches metadata (titles, posters, descriptions) and maps files the user already has.
