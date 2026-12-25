// OpenRave P2P sidecar. Talks to the Qt app with JSON lines on stdin/stdout.
//
// app -> core: {type:'identity', seed}               master seed (64 hex) from node_priv_key.json; must come first
//              {type:'create', name, invite, media}  host a new room; invite 'all'|'host', media 'host'|'all'|'free'
//              {type:'join', code, name}             ask the members behind an invite code to let us in
//              {type:'approve', id, allow}           our answer to a 'join-request' (first answer wins)
//              {type:'kick', id} | {type:'handover', id} | {type:'end'}   host only (idea.md §6.6)
//              {type:'new-code'} | {type:'close-invites'}   host only: a new invite code (the old one stops working),
//                                                    or none, so nobody new can ask until the next new code
//              {type:'send', data} | {type:'leave'}
//              {type:'media', playing, position, rate, file, waiting, casting}   host only: the playback state, sent on every
//                                                    change and every ~2 s (idea.md §8); file {name, size, video?,
//                                                    channel?, stream?, title?} where video is a web video's 11-character ID,
//                                                    channel an IPTV channel's iptv-org ID and stream its index there,
//                                                    title a linked file's {kind, id, season, episode, hash} (TMDB IDs)
//              {type:'control', action, position, rate, video, channel, stream}  a member asks the host to
//                                                    play/pause/seek/change speed, to open a web video by its 11-character
//                                                    ID, or an IPTV channel by its ID and stream index (media 'all' only)
//              {type:'ready', state, casting}        ours: 'none' (no file), 'ready' or 'buffering'; casting: we play on
//                                                    a TV (a flag only, never which)
// core -> app: {type:'created', code, topic} | {type:'joined', code, topic}
//              {type:'code', code}                    the invite code changed; '' when closed or not known to us yet
//              {type:'room', me, host, invite, media, open}   our key, the host's key, the options and whether
//                                                    invitations are open; on every change
//              {type:'closed', reason}                  'ended' (by the host) or 'kicked': the app should leave
//              {type:'join-request', id, name} | {type:'join-closed', id}  (answered, here or elsewhere, or the guest gave up)
//              {type:'peer', id, name} | {type:'peer-left', id, name} | {type:'message', from, name, data} | {type:'error', message}
//              {type:'media', playing, position, rate, file, waiting, at}   from the host; at is in our clock (ms)
//              {type:'control', from, action, position | rate | video | channel+stream}   to the host only
//              {type:'ready', id, state, casting}
//              {type:'notice', message}                 guest: something to show while we keep waiting
//
// Wire (first line on every connection): {auth, knock, name, chain, ticket} from room members, {invite:1, knock, name}
// from a guest with a code. knock proves the invite code (keyed by invite.key, bound to the link), both ways: a guest
// drops a link that doesn't, so someone who only saw the topic can't answer as a room. Then between members: {data} (chat), {chain} (the signed room state,
// roomstate.js), {rekey} (host, after a kick), {code} (the current invite code), {roster} (host, passed on: who is
// linked to it), {elect} / {vote} (succession, electionTick), {media, at} (host), {control} (to the host), {ready},
// {ping} / {pong, t} (clock offset).
// Every member listens on the invite topic, so a guest asks all of them at once. With invite 'all' the first member to
// answer sends {secret, chain, ticket} or {denied:1}; with 'host' only the host is asked. Known members get back in at
// once. A guest let in by one member proves the secret to the others on the links it already has; in an 'all' room
// it also shows the ticket that member signed, so the host can count who brought in whom (roomstate.MAX_BROUGHT).

const Hyperswarm = require('hyperswarm')
const crypto = require('hypercore-crypto')
const b4a = require('b4a')
const sodium = require('sodium-universal')
const process = require('process')
const invite = require('./invite.js')
const roomstate = require('./roomstate.js')

const MAX_LINE = 256 * 1024 // a full room chain fits (roomstate.js)
const AUTH_TIMEOUT = 10000 // to send a valid first line
const APPROVAL_TIMEOUT = 60000 // for someone in the room to click Allow; unanswered requests make way after this
const FIND_HOST_TIMEOUT = 60000 // for a guest to reach anyone in the room
const SHUTDOWN_TIMEOUT = 3000 // leave the swarm cleanly if we can, but never hang the app
const FLUSH_TIMEOUT = 1000 // part of the above: for our last lines (e.g. the room's end) to reach peers
const MAX_PENDING = 8 // open join requests at once; a new one pushes out the oldest unanswered
const MAX_PENDING_PER_HOST = 2 // of those, from one address, so one machine can't fill the list
const REQUEST_INTERVAL = 1000 // at most one new join request this often
const MAX_UNPROVEN_BYTES = 2 * 256 * 1024 // what a link may send before it proves anything (a room state fits)
const CLOCK_SKEW = 24 * 60 * 60 * 1000 // a playback state's time further off than this is nonsense: dropped
const FIRST_SAMPLE_WAIT = 3000 // a new link holds the host's first state this long for a clock sample
const ENTER_TIMEOUT = 30000 // for the DHT to confirm our room and invite announcements
const SUCCESSION_STEP = 5000 // the n-th member in line waits n steps longer before asking for votes, or falling back
const VOTE_AFTER = 10000 // without the host this long, a member may ask for votes, and give them
const ELECTION_TIMEOUT = 4000 // a candidate without a majority by then asks again (a new attempt)
const HOSTLESS = 120000 // no majority by then (too few left): the first in line takes over on its own word
const HOSTLESS_ACCEPT = 90000 // others take that word once they've been without the host this long themselves
const ROSTER_INTERVAL = 3000 // the host signs who is linked to it this often (and on every join and leave)
const HERE_INTERVAL = 30000 // the host answers a wrong takeover at most this often (answerTakeover)
const CLAIMS_REPORTED = 3 // wrong takeovers by one member before the host removes it (noteClaim)
const SECRET_SETTLE = 1500 // guest: after the first secret, wait this long for every member's proof (decideJoin)
const CHAT_BURST = 20 // chat messages one member may send per CHAT_WINDOW
const CHAT_WINDOW = 5000 // also the window for the playback limits below
const MEDIA_BURST = 20 // playback states the host may send per window (one per change, plus one every ~2 s)
const CONTROL_BURST = 10 // control requests and ready changes one member may send per window
const PING_INTERVAL = 2000 // clock pings to every member link
const PING_SAMPLES = 8 // the offset comes from the lowest-RTT of the last few pings
const CONTROLS = ['play', 'pause', 'seek', 'rate', 'video', 'channel']
const READY = ['none', 'ready', 'buffering']
const MAX_UNPROVEN = 32 // links that haven't proved anything yet; more are refused, so they can't pile up
const MAX_UNPROVEN_PER_HOST = 4 // of those, from one address
const MAX_PEERS = 128 // the swarm's limit: members, join requests and unproven links all fit (hyperswarm's is 64)
const KNOCK_NS = b4a.from('openrave/invite-knock/v1')
const TICKET_NS = b4a.from('openrave/ticket/v1')
const AUTH_NS = b4a.from('openrave/room-auth/v1')
const ROOM_KEY_NS = b4a.from('openrave/room-key/v1')
const HEX64 = /^[0-9a-f]{64}$/
const VIDEO_ID = /^[A-Za-z0-9_-]{11}$/
const CHANNEL_ID = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,99}$/ // an iptv-org channel ID, e.g. CGTN.cn
const MAX_STREAM = 999 // a channel's stream index; iptv-org lists a handful at most
const HASH40 = /^[0-9a-f]{40}$/ // a linked file's hash (MediaLinksData::fileHash)
const episodeOk = (n) => Number.isInteger(n) && n >= -1 && n <= 9999 // -1: a movie
// A linked title (MediaLinks.h): TMDB IDs, episode and the file's hash, never a path. A clean copy or null.
function cleanTitle (t) {
  if (!t || typeof t !== 'object' || (t.kind !== 'movie' && t.kind !== 'tv')) return null
  if (!Number.isSafeInteger(t.id) || t.id <= 0 || t.id >= 1e12) return null
  if (!episodeOk(t.season) || !episodeOk(t.episode) || typeof t.hash !== 'string' || !HASH40.test(t.hash)) return null
  return { kind: t.kind, id: t.id, season: t.season, episode: t.episode, hash: t.hash }
}
const channelOk = (channel, stream) => typeof channel === 'string' && CHANNEL_ID.test(channel) &&
  Number.isSafeInteger(stream) && stream >= 0 && stream <= MAX_STREAM
const HEX128 = /^[0-9a-f]{128}$/
const REKEY_NS = b4a.from('openrave/rekey/v1')

let swarm = null // one per room, made once we know the invite code (our room key comes from it)
let keyPair = null
let me = '' // our room public key, hex
let seed = null // master seed from the app
const peers = new Map() // id hex -> member connection
const pending = new Map() // id hex -> guest connection waiting for our answer
const asking = new Set() // guest side: connections to members we asked to let us in
let roomSecret = null
let inviteOpen = false // true once we're in a room: we answer join requests too
let guest = null // { topic, code, timer } while we look for the room
let myName = '' // our display name, sent in every first line
let chain = [] // the signed room state (roomstate.js); view is its replayed result
let view = null
let lastRequestAt = 0 // when we last showed a join request (REQUEST_INTERVAL)
let alone = false // every member link dropped and none has synced since: a takeover now is fair (adopt)
let myReady = 'none' // what we last told members about our player
let myCasting = false // and whether it plays on a TV
let lastMedia = null // host: the last playback state we sent, for members who arrive between states
let myCode = '' // the code we created or joined with: the room's topic while its state says 'first'
let codes = new Map() // invite topic (hex) -> its code, for the codes we know; members who missed one have only its topic
let baseSecret = '' // the room secret we entered with, and the secret each kick we followed moved to (by kick
const secrets = new Map() // entry signature), so we can move back if that kick turns out to be on a losing branch
let shownCode = null // what we last told the app
let announced = null // the invite topic we listen on (a buffer), or null
let announcing = null // resolves once the DHT has that topic: a guest who looks earlier finds nobody, and won't look again for minutes
let myTicket = null // guest let in by a member of an 'all' room: {by, sig}, shown to everyone else in our first line
const unproven = new Set() // links in state 'new' on the member side

const emit = (msg) => process.stdout.write(JSON.stringify(msg) + '\n')
const withTimeout = (promise, ms, what) => Promise.race([
  promise,
  new Promise((resolve, reject) => setTimeout(() => reject(new Error(what + ' timed out')), ms))
])
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))
// For time windows (rate limits, timeouts, the election): a clock set back mustn't keep a window shut. Wall time
// (Date.now) only where peers compare clocks: pings, the playback state's `at`, roster numbers.
const now = () => Number(process.hrtime.bigint() / 1000000n)
const addressOf = (c) => (c.rawStream && c.rawStream.remoteHost) || ''
const send = (conn, msg) => conn.write(JSON.stringify(msg) + '\n')
const hex = (buf) => b4a.toString(buf, 'hex')

// Splits a byte stream into JSON objects, one per line. Drops bad or oversized lines.
// Buffers bytes, not text, so a multi-byte character split across chunks decodes intact.
// Nothing a line contains may throw out of here (that would end the process): onThrow decides what happens instead.
function onLines (stream, cb, onOversize = () => {}, onThrow = (err) => emit({ type: 'error', message: err.message })) {
  let parts = [] // the line so far, chunk by chunk: joined once, when its newline comes (never re-copied per chunk)
  let size = 0
  let skipping = false // inside an oversized line: drop bytes until its newline, so its tail isn't parsed as a line
  stream.on('data', (chunk) => {
    let start = 0
    let i
    while ((i = chunk.indexOf(0x0a, start)) !== -1) {
      if (stream.destroying || stream.destroyed) return // dropped mid-chunk: ignore whatever else it sent
      const piece = chunk.subarray(start, i)
      start = i + 1
      const tooLong = skipping || size + piece.length > MAX_LINE
      const bytes = tooLong ? null : parts.length ? b4a.concat([...parts, piece]) : piece
      parts = []
      size = 0
      if (tooLong) {
        skipping = false
        onOversize()
        continue
      }
      const line = b4a.toString(bytes)
      if (!line.trim()) continue
      let msg
      try { msg = JSON.parse(line) } catch { continue }
      if (!msg || typeof msg !== 'object') continue
      try { cb(msg) } catch (err) { onThrow(err) }
    }
    if (start >= chunk.length || skipping) return
    const rest = chunk.subarray(start)
    if (size + rest.length > MAX_LINE) {
      parts = []
      size = 0
      skipping = true
    } else {
      parts.push(rest)
      size += rest.length
    }
  })
}

// Proof that we know the room secret, bound to this Noise session and to our role in it.
// The role byte stops an intruder from passing by echoing our own proof back to us.
function proof (handshakeHash, initiator, key = roomSecret, ns = AUTH_NS) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([ns, handshakeHash, b4a.from([initiator ? 1 : 0])]), key)
  return out
}

function validProof (conn, auth, key = roomSecret, ns = AUTH_NS) {
  if (typeof auth !== 'string' || !HEX64.test(auth)) return false
  return sodium.sodium_memcmp(b4a.from(auth, 'hex'), proof(conn.handshakeHash, !conn.isInitiator, key, ns))
}

// The invite topic members listen on now, or null when invitations are closed.
function inviteTopic () {
  if (!view || view.invites === 'closed') return null
  return view.invites === 'first' ? invite.topic(myCode) : b4a.from(view.invites, 'hex')
}

// The current invite code if we know it ('' when closed, or when we've only seen its topic so far).
function knownCode () {
  const topic = inviteTopic()
  return (topic && codes.get(hex(topic))) || ''
}

function remember (c) {
  codes.set(hex(invite.topic(c)), c)
  if (codes.size > 16) codes.delete(codes.keys().next().value) // oldest first; only the current one matters
}

// A member's signature letting `key` into this room (invite 'all'), so the host knows whom to count it against.
const ticketBytes = (key) => b4a.concat([TICKET_NS, b4a.from(chain[0].room + key)])
function validTicket (t, key) {
  return t && typeof t === 'object' && typeof t.by === 'string' && HEX64.test(t.by) && typeof t.sig === 'string' &&
    HEX128.test(t.sig) && sodium.crypto_sign_verify_detached(b4a.from(t.sig, 'hex'), ticketBytes(key), b4a.from(t.by, 'hex'))
}

// Members linked to us that the host hasn't listed yet, brought in under root r (or all of them), other than `key`.
const unlisted = (key, r = null) => [...peers.values()].filter((c) => c.peerId !== key && !view.members.includes(c.peerId) &&
  (r === null || (c.via && roomstate.root(view, c.via) === r)))

// Whether root r may bring in `key`: its listed members plus those still waiting to be listed.
const canBring = (r, key) => roomstate.brought(view, r) + unlisted(key, r).length < roomstate.MAX_BROUGHT &&
  view.members.length + unlisted(key).length < roomstate.MAX_MEMBERS

// A member's first line: the proof and our name. The room state goes out only once the other side has proved the
// secret too (admit), so whoever finds the room can't read the member list. The exception is a guest just let in:
// its chain shows the other members that the host added it (needed in host-only rooms).
// With the knock (proof of the invite code), so a guest can tell real members from someone who only saw the topic.
function hello (conn, withChain = false) {
  const c = knownCode()
  return {
    auth: hex(proof(conn.handshakeHash, conn.isInitiator)),
    name: myName,
    ...(c ? { knock: hex(proof(conn.handshakeHash, conn.isInitiator, invite.key(c), KNOCK_NS)) } : {}),
    ...(withChain ? { chain } : {}),
    ...(myTicket ? { ticket: myTicket } : {})
  }
}

// Guest side: which secret to believe, once the members we reached have had SECRET_SETTLE to speak. Only links that
// proved the code count (the rest were dropped), and a secret is taken only if *every* one of them proved that same
// secret: two rooms that both know the code means the code reached someone it shouldn't have, so we refuse.
function decideJoin () {
  if (!guest || roomSecret) return
  guest.settle = null
  const offers = [...asking].filter((c) => c.offer)
  if (!offers.length) return
  const proven = [...asking].filter((c) => c.theirAuth !== null)
  const agreed = (c) => {
    const s = b4a.from(c.offer.secret, 'hex')
    return validProof(c, c.theirAuth, s) && proven.every((p) => validProof(p, p.theirAuth, s))
  }
  const pick = offers.find(agreed)
  if (!pick) return stopLooking('two different rooms answered this code, so one may be fake; ask for a new code')
  if (!adopt(pick.offer.chain, pick)) return stopLooking('the room sent an invalid room state') // must check out too
  myTicket = validTicket(pick.offer.ticket, me) ? { by: pick.offer.ticket.by, sig: pick.offer.ticket.sig } : null
  asking.delete(pick)
  pick.admit()
  const code = guest.code
  const entered = enterRoom(pick.offer.secret) // sets roomSecret before its first await
  for (const other of [...asking]) other.upgrade()
  entered.then(
    (topic) => emit({ type: 'joined', code, topic }),
    (err) => emit({ type: 'error', message: 'could not enter the room: ' + err.message }))
}

// Our room key: the same seed and code always give the same key, so the room knows us when we come back;
// another room sees an unrelated key (idea.md §6.6).
function startSwarm (code_) {
  if (!seed) throw new Error('no identity yet')
  const roomSeed = b4a.alloc(32)
  sodium.crypto_generichash(roomSeed, b4a.concat([ROOM_KEY_NS, b4a.from(code_)]), seed)
  keyPair = crypto.keyPair(roomSeed)
  me = hex(keyPair.publicKey)
  if (swarm) swarm.destroy().catch(() => {}) // an earlier attempt that failed
  const s = new Hyperswarm({ keyPair, maxPeers: MAX_PEERS, firewall: (key) => view !== null && view.banned.includes(hex(key)) })
  // The old swarm closes in the background: its late connections must not touch this room's state.
  s.on('connection', (conn, info) => s === swarm ? onConnection(conn, info) : conn.destroy())
  swarm = s
  chain = []
  view = null
  myTicket = null
  myCode = code_
  codes = new Map()
  remember(code_)
}

function onConnection (conn, info) {
  const id = hex(info.publicKey)
  let state = 'new' // -> 'member', 'requesting' (we decide on them) or 'asking' (we asked them)
  let name = '' // the peer's display name from its first line; untrusted, the app cleans it
  conn.on('error', () => {}) // close follows; nothing to recover
  let timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)
  conn.peerId = id
  let unprovenBytes = 0
  conn.on('data', (chunk) => {
    if (state !== 'member' && (unprovenBytes += chunk.length) > MAX_UNPROVEN_BYTES) conn.destroy()
  })
  conn.via = null // the member whose ticket let this link in, while the host hasn't listed it
  conn.theirAuth = null // a member's {auth} that arrived while we were still asking; checked once we hold the secret
  conn.theirChain = null // and the room state it came with

  conn.admit = (chainSent = false) => {
    state = 'member'
    unproven.delete(conn)
    clearTimeout(timer)
    conn.admittedAt = now()
    const old = peers.get(id) // reconnect while the old connection is still open
    peers.set(id, conn)
    if (old) old.destroy() // one link per peer, or its messages would arrive twice
    else emit({ type: 'peer', id, name })
    ping(conn) // a clock sample at once, so the host's first state is placed right (see 'media' below)
    if (chain.length && !chainSent) send(conn, { chain }) // now that they're in: our copy of the room state
    if (knownCode()) send(conn, { code: knownCode() })
    send(conn, { ready: myReady, casting: myCasting }) // every member keeps it, so a new host already knows who is ready
    if (roster && view && view.host !== me) send(conn, { roster }) // a member who joined after the host left
    reconcile()
    sendRoster()
  }

  // Another member just let us in: prove the secret here too and check the proof this member sent us.
  // Hyperswarm keeps one link per peer, so this link has to become the member link.
  conn.upgrade = () => {
    asking.delete(conn)
    send(conn, hello(conn, true))
    if (conn.theirAuth === null) { // their proof hasn't arrived yet: wait for it like any new link
      state = 'new'
      clearTimeout(timer)
      timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)
      return
    }
    if (validProof(conn, conn.theirAuth) && welcome(conn, conn.theirChain, conn.theirTicket)) conn.admit()
    else conn.destroy()
  }

  if (roomSecret) {
    // Refused rather than queued: hyperswarm retries, and an honest peer proves itself in its first line anyway.
    if (unproven.size >= MAX_UNPROVEN || [...unproven].filter((c) => addressOf(c) === addressOf(conn)).length >= MAX_UNPROVEN_PER_HOST) return conn.destroy()
    unproven.add(conn)
    send(conn, hello(conn))
  } else if (guest) {
    send(conn, { invite: 1, knock: hex(proof(conn.handshakeHash, conn.isInitiator, invite.key(guest.code), KNOCK_NS)), name: myName })
    state = 'asking'
    asking.add(conn)
    clearTimeout(guest.timer) // found the room; now we wait for someone to answer
    clearTimeout(timer) // a human decides now: wait as long as members keep our request open
    timer = setTimeout(() => conn.destroy(), APPROVAL_TIMEOUT + AUTH_TIMEOUT)
  } else return conn.destroy()

  onLines(conn, (msg) => {
    if (state === 'member') {
      // The name comes from this link's first line, not the message, so a member can't post as someone else.
      if ('data' in msg && allowed(conn, 'chat', CHAT_BURST)) {
        const d = msg.data // the app shows only chat text (P2PBridge, MaxChatLength): pass on just that, capped
        if (d && d.type === 'chat' && typeof d.text === 'string') emit({ type: 'message', from: id, name, data: { type: 'chat', text: d.text.slice(0, 4000) } })
      }
      if ('ping' in msg && Number.isFinite(msg.ping) && allowed(conn, 'ping', 2 * CHAT_WINDOW / PING_INTERVAL + 2)) send(conn, { pong: msg.ping, t: Date.now() })
      if ('pong' in msg) onPong(conn, msg)
      // Playback state counts only from the host's own link; nobody else can speak on it (Noise).
      if ('media' in msg && view && id === view.host && Number.isFinite(msg.at) && allowed(conn, 'media', MEDIA_BURST)) {
        const m = cleanMedia(msg.media)
        const at = msg.at - (conn.offset || 0)
        if (m && Math.abs(at - Date.now()) < CLOCK_SKEW) {
          // Before the first clock sample its time can't be placed: hold it for that (onPong), briefly.
          if (!conn.samples && now() - conn.admittedAt < FIRST_SAMPLE_WAIT) conn.held = { m, at: msg.at }
          else emit({ type: 'media', ...m, at })
        }
      }
      if ('control' in msg && view && view.host === me && view.opts.media === 'all' && allowed(conn, 'control', CONTROL_BURST)) {
        const c = cleanControl(msg.control)
        if (c) emit({ type: 'control', from: id, ...c })
      }
      if (READY.includes(msg.ready) && allowed(conn, 'ready', CONTROL_BURST)) {
        emit({ type: 'ready', id, state: msg.ready, casting: msg.casting === true })
        // Its first {ready} means it has taken this link as a member (a guest only does once its join settles, and
        // drops lines before that), so a late joiner starts following now, not at the next state up to 2 s later.
        // The state's own `at` still holds: the member works out where the film is now from it.
        if (!conn.sentMedia && lastMedia && view && view.host === me) {
          conn.sentMedia = true
          conn.write(lastMedia)
        }
      }
      // Signatures are checked in adopt (roomstate.replay); a chain that fails can't come from an honest member.
      if ('chain' in msg && allowed(conn, 'chain', CHAT_BURST)) { // each costs up to 256 signature checks
        const ok = adopt(msg.chain, conn)
        conn.synced = true // from now on, anything this member signs was signed while linked to us
        if (!ok) return misbehaved(conn, 'sent a forged room state')
        alone = false // linked and in step with a member again (a takeover of us, if any, was settled in adopt)
      }
      if ('rekey' in msg && allowed(conn, 'rekey', 5)) onRekey(msg, conn)
      if ('code' in msg && allowed(conn, 'code', 5)) onCode(msg, conn)
      if ('roster' in msg && allowed(conn, 'roster', 10)) onRoster(msg.roster, conn) // each costs a signature check
      if ('elect' in msg && allowed(conn, 'elect', 5)) onElect(msg.elect, conn)
      if ('vote' in msg && allowed(conn, 'vote', 5)) onVote(msg.vote, conn)
      return
    }
    // Capped so a peer can't push huge strings through; members send theirs on the {auth} line.
    if (typeof msg.name === 'string' && state !== 'requesting') name = msg.name.slice(0, 64)

    if (state === 'asking') {
      // Its first line must prove the code: someone who only saw the topic could otherwise answer with a fake room
      // or a decline. Nothing it sends counts until then.
      if (!conn.knew) {
        if (!guest || !validProof(conn, msg.knock, invite.key(guest.code), KNOCK_NS)) return conn.destroy()
        conn.knew = true
      }
      if (typeof msg.auth === 'string') {
        conn.theirAuth = msg.auth
        conn.theirChain = msg.chain ?? null
        conn.theirTicket = msg.ticket ?? null
      }
      if (typeof msg.secret === 'string' && HEX64.test(msg.secret)) {
        if (roomSecret || !guest) return conn.destroy() // already let in elsewhere, or we gave up (e.g. declined)
        conn.offer = { secret: msg.secret, chain: msg.chain, ticket: msg.ticket }
        // Give the other members' proofs a moment to arrive, so a fake room can't win just by answering first.
        if (!guest.settle) guest.settle = setTimeout(decideJoin, SECRET_SETTLE)
        return
      }
      if (msg.denied) {
        // One member's answer, not the room's: the others can still let us in until they answer or time out, so one
        // member who declines everyone can't keep everyone out.
        state = 'done'
        asking.delete(conn)
        conn.destroy()
        if (asking.size === 0) return stopLooking('your request to join was declined')
        if (!guest.declined) emit({ type: 'notice', message: 'Someone in the room declined. Others can still let you in.' })
        guest.declined = true
      }
      return
    }

    // A guest we were deciding on got in through another member and now proves the secret to us.
    if (state === 'requesting' && validProof(conn, msg.auth)) {
      pending.delete(id)
      if (!conn.silent) emit({ type: 'join-closed', id })
      return welcome(conn, msg.chain ?? null, msg.ticket ?? null) ? conn.admit() : conn.destroy()
    }
    if (state === 'new' && roomSecret && validProof(conn, msg.auth)) return welcome(conn, msg.chain ?? null, msg.ticket ?? null) ? conn.admit() : conn.destroy()
    // A listed member proving another secret: one of us missed a kick's new secret while its link was down. Each side
    // sends its room state and the newest kick's signed secret (both checked on arrival, onRekey), and whoever is
    // behind moves to the right secret, rather than the link just closing and leaving it in an empty room.
    if (state === 'new' && roomSecret && !msg.invite && view && view.members.includes(id) && !view.banned.includes(id)) {
      if (typeof msg.auth === 'string' && !conn.caughtUp) {
        conn.caughtUp = true
        send(conn, { chain, ...(lastRekey ? { rekey: lastRekey } : {}) })
      }
      if (Array.isArray(msg.chain) && !('auth' in msg)) {
        if (adopt(msg.chain, conn) && msg.rekey) onRekey(msg.rekey, conn)
        conn.end()
      }
      return
    }
    if (state === 'new' && roomSecret && (msg.secret || msg.denied)) return // a second member answered too late; harmless
    if (state === 'new' && inviteOpen && msg.invite) {
      // The knock proves the guest has the current code: not just its topic, and not an old code still found in the
      // DHT's records. A member that hasn't got the current code yet can't check it, so refuses.
      const c = knownCode()
      if (!c || !validProof(conn, msg.knock, invite.key(c), KNOCK_NS) || view.banned.includes(id)) return conn.destroy()
      unproven.delete(conn)
      if (view.members.includes(id)) return letIn(conn) // a member coming back: nobody needs to click Allow
      // Refuse rather than evict: anyone with the code can send requests, and evicting the oldest would let them
      // push a real guest's request out. Hyperswarm retries, so an honest guest refused now gets through later.
      if (now() - lastRequestAt < REQUEST_INTERVAL) return conn.destroy()
      if ([...pending.values()].filter((c) => addressOf(c) === addressOf(conn)).length >= MAX_PENDING_PER_HOST) return conn.destroy()
      if (pending.size >= MAX_PENDING) pending.values().next().value.destroy() // the oldest unanswered (Map order)
      lastRequestAt = now()
      state = 'requesting'
      clearTimeout(timer)
      timer = setTimeout(() => conn.destroy(), APPROVAL_TIMEOUT)
      pending.set(id, conn)
      // With invite 'host' only the host is asked; we keep the link so the guest can prove the secret on it later.
      conn.silent = view.opts.invite === 'host' && view.host !== me
      if (!conn.silent) emit({ type: 'join-request', id, name })
      return
    }
    conn.destroy()
  }, undefined, () => conn.destroy()) // a line that makes us throw ends that peer's link, never the process

  conn.on('close', () => {
    clearTimeout(timer)
    unproven.delete(conn)
    if (pending.get(id) === conn) {
      pending.delete(id)
      if (!conn.silent) emit({ type: 'join-closed', id })
    }
    if (state === 'asking') {
      asking.delete(conn)
      if (asking.size === 0 && guest) {
        // Others in the room may still be found: only give up once the find window is over.
        const why = guest.declined ? 'your request to join was declined' : 'nobody in the room answered'
        const left = guest.deadline - now()
        if (left <= 0 || guest.declined) stopLooking(why)
        else guest.timer = setTimeout(() => stopLooking(why), left)
      }
      return
    }
    if (state !== 'member' || peers.get(id) !== conn) return // never admitted, or replaced by a newer connection
    peers.delete(id)
    emit({ type: 'peer-left', id, name })
    if (peers.size === 0) alone = true // nobody could reach us: a takeover from now on is fair (adopt)
    if (view && id === view.host) lastSawHost = now() // the election counts from here (electionTick)
    sendRoster()
  })
}

// At most `burst` messages of one kind per CHAT_WINDOW from one member; the rest are dropped, so a flood can't swamp
// the app.
function allowed (conn, kind, burst) {
  const t = now()
  const r = (conn.rates ||= {})[kind] ||= { since: 0, count: 0 }
  if (t - r.since > CHAT_WINDOW) {
    r.since = t
    r.count = 0
  }
  return ++r.count <= burst
}

// Playback state as the host sends it; anything malformed is dropped whole. Returns a clean copy or null.
function cleanMedia (m) {
  if (!m || typeof m !== 'object') return null
  const { playing, position, rate, file, waiting, casting } = m
  if (typeof playing !== 'boolean' || !Number.isFinite(position) || position < 0) return null
  if (!Number.isFinite(rate) || rate < 0.25 || rate > 4) return null
  const f = file && typeof file === 'object' && typeof file.name === 'string' && Number.isSafeInteger(file.size) && file.size >= 0
    ? { name: file.name.slice(0, 255), size: file.size }
    : null
  // A web video's ID (MpvPlayer::loadVideo): exactly the 11-character form, or the whole file entry goes.
  if (f && file.video !== undefined) {
    if (typeof file.video !== 'string' || !VIDEO_ID.test(file.video)) return null
    f.video = file.video
  }
  // An IPTV channel (MpvPlayer::loadChannel): its ID and stream index, never a link; both right, or the file entry goes.
  if (f && (file.channel !== undefined || file.stream !== undefined)) {
    if (!channelOk(file.channel, file.stream)) return null
    f.channel = file.channel
    f.stream = file.stream
  }
  // A file linked to a title: all of it right, or the file entry goes.
  if (f && file.title !== undefined) {
    if (!(f.title = cleanTitle(file.title))) return null
  }
  const ids = (list) => Array.isArray(list) ? list.filter((x) => typeof x === 'string' && HEX64.test(x)).slice(0, roomstate.MAX_MEMBERS) : []
  // waiting: who the room waits for; casting: who plays on a TV (members' keys only)
  return { playing, position, rate, file: f, waiting: ids(waiting), casting: ids(casting) }
}

function cleanControl (c) {
  if (!c || !CONTROLS.includes(c.action)) return null
  if (c.action === 'rate') return Number.isFinite(c.rate) && c.rate >= 0.25 && c.rate <= 4 ? { action: 'rate', rate: c.rate } : null
  if (c.action === 'video') return typeof c.video === 'string' && VIDEO_ID.test(c.video) ? { action: 'video', video: c.video } : null
  if (c.action === 'channel') return channelOk(c.channel, c.stream) ? { action: 'channel', channel: c.channel, stream: c.stream } : null
  if (c.action !== 'seek') return { action: c.action }
  return Number.isFinite(c.position) && c.position >= 0 ? { action: 'seek', position: c.position } : null
}

// Clock offset to each member (theirs minus ours), from the ping with the lowest round trip (idea.md §8).
// Only answers to pings we sent on this link count, each once: a made-up {pong} can't pick its own round trip.
function onPong (conn, msg) {
  const now = Date.now()
  const asked = (conn.pings || []).indexOf(msg.pong)
  if (asked < 0 || !Number.isFinite(msg.t)) return
  conn.pings.splice(asked, 1)
  const rtt = now - msg.pong
  if (rtt < 0 || rtt > 10000) return
  const samples = (conn.samples ||= [])
  samples.push({ rtt, offset: msg.t - (msg.pong + rtt / 2) })
  if (samples.length > PING_SAMPLES) samples.shift()
  conn.offset = samples.reduce((a, b) => (b.rtt < a.rtt ? b : a)).offset
  if (conn.held) { // the host's state that arrived before this sample (see 'media')
    const { m, at } = conn.held
    conn.held = null
    emit({ type: 'media', ...m, at: at - conn.offset })
  }
}
function ping (conn) {
  const t = Date.now()
  const pings = (conn.pings ||= [])
  if (pings.includes(t)) return // two in the same millisecond: one answer would count for both
  pings.push(t)
  if (pings.length > PING_SAMPLES) pings.shift() // unanswered ones expire
  send(conn, { ping: t })
}
setInterval(() => { for (const conn of peers.values()) ping(conn) }, PING_INTERVAL).unref()
setInterval(sendRoster, ROSTER_INTERVAL).unref()

// A link that proved the room secret: take its room state if it's newer, then check it's allowed in.
function welcome (conn, theirChain, ticket) {
  if (theirChain !== null && !adopt(theirChain, conn)) {
    misbehaved(conn, 'sent a forged room state') // it proved the secret, so this is a member, not a stranger
    return false
  }
  if (view.banned.includes(conn.peerId)) return false
  if (view.members.includes(conn.peerId)) return true
  // Not listed yet: in an 'all' room it needs a listed member's ticket, within that member's share. The secret alone
  // isn't enough, or one member could hand it to keys of their own without end.
  if (view.opts.invite !== 'all' || !validTicket(ticket, conn.peerId)) return false
  if (!view.members.includes(ticket.by) || view.banned.includes(ticket.by)) return false
  if (!canBring(roomstate.root(view, ticket.by), conn.peerId)) return false
  conn.via = ticket.by
  return true
}

// Over the Noise session, to the key we just approved. Not the host: with a ticket, so the host counts it against us.
function letIn (conn) {
  const listed = view.members.includes(conn.peerId)
  const ticket = !listed && view.host !== me ? { by: me, sig: hex(signTicket(conn.peerId)) } : undefined
  if (ticket) conn.via = me
  send(conn, { secret: hex(roomSecret), chain, ...(ticket ? { ticket } : {}) })
  conn.admit(true)
}

function signTicket (key) {
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, ticketBytes(key), keyPair.secretKey)
  return sig
}

// Our own change to the room state: keep it, tell everyone, act on it.
function commit ({ chain: next, state }) {
  const before = view
  chain = next
  view = state
  // Someone kicked earlier gets no later state: it would show them the new invite topic.
  const line = JSON.stringify({ chain }) + '\n' // encoded once, however many members
  for (const [id, conn] of peers) if (!before.banned.includes(id)) conn.write(line)
  changed(before)
}

// A peer's copy of the room state: take it if it's valid and wins (roomstate.choose), or send ours back if theirs
// is behind. Returns false if it isn't a valid state for this room.
function adopt (theirs, from) {
  const r = roomstate.choose(chain, theirs)
  if (!r) return false
  if (r.equivocation) { // a host signed two versions of the room; whoever relayed it may be innocent
    const x = r.equivocation
    emit({ type: 'error', message: 'member ' + x.slice(0, 12) + ' signed two different versions of the room' })
    if (view && x !== view.host && peers.has(x)) misbehaved(peers.get(x), 'signed two different versions of the room')
    return true
  }
  if (!r.wins) {
    // A takeover of us that loses to our own later entries still counts against its author (answerTakeover).
    const e = r.chain[r.d]
    if (e && e.op === 'succeed' && r.d > 0 && r.states[r.d - 1].host === me && view.host === me) noteClaim(e)
    if (r.d < chain.length) send(from, { chain })
    return true
  }
  for (let i = Math.max(r.d, 1); i < r.chain.length; i++) {
    // An elected takeover proves a majority of the host's roster lost it: taken as is, even by the old host.
    if (r.chain[i].op !== 'succeed' || !roomstate.fallback(r.chain[i])) continue
    const old = r.states[i - 1].host
    const claimant = r.chain[i].by
    // A takeover of us: only a question while our own chain still says we're host (a rejoining ex-host has none).
    if (old === me && view && view.host === me) {
      // We lost every link and no member has synced with us since, and this claim comes on a fresh link (signed out
      // of our sight): fair, step down, however long we were gone. A link that has synced could see us.
      if (alone && !(from && from.synced)) break
      if (from && from.peerId === claimant && from.synced) { // signed while linked to us: it could see we're here
        misbehaved(from, 'claimed to be host while the host was there')
        return true
      }
      answerTakeover(r.chain[i])
      return true
    }
    // Another host we can still see: not our call to replace it, so let it answer. If the host itself sends the
    // chain, though, it has stepped down.
    if (old !== me && peers.has(old) && !(from && from.peerId === old)) {
      send(peers.get(old), { chain: r.chain })
      return true
    }
    // A fallback is one member's word that the host is gone: believed only once we've been without it that long too
    // (a little less, for clocks and links that dropped at slightly different times).
    if (old !== me && !(from && from.peerId === old) && now() - lastSawHost < HOSTLESS_ACCEPT) return true
  }
  const before = view
  chain = r.chain
  view = r.states[r.states.length - 1]
  const line = JSON.stringify({ chain }) + '\n'
  for (const conn of peers.values()) if (conn !== from) conn.write(line) // pass it on: not everyone links to everyone
  changed(before)
  return true
}

// Someone claimed our host role while we were still around for others (we never lost every link). Any entry of ours
// at that point beats a takeover (roomstate.choose), so we answer with 'here'. Every answer is a permanent entry,
// so at most one per HERE_INTERVAL. (A claimant that was linked to us the whole time is handled in adopt.)
let lastHere = 0
let hereTimer = null
function answerTakeover (entry) {
  noteClaim(entry)
  if (view.host !== me || view.banned.includes(entry.by)) return // the kick already answers
  const wait = lastHere + HERE_INTERVAL - now()
  if (wait > 0) { // answered recently: answer this one when we may, or members who can't see us keep the claim
    if (!hereTimer) hereTimer = setTimeout(() => { hereTimer = null; lastHere = 0; if (view && view.host === me) answerTakeover(entry) }, wait)
    return
  }
  lastHere = now()
  try { commit(roomstate.append(chain, keyPair, 'here')) } catch {}
}

// A member that claims our role CLAIMS_REPORTED times while we're here is removed: an honest member cut off from us
// claims at most once per time it loses us. Counted by takeover entry, since one claim reaches us on many links.
const claims = new Map() // member key -> signatures of its takeover entries
function noteClaim (entry) {
  const seen = claims.get(entry.by) || new Set()
  seen.add(entry.sig)
  claims.set(entry.by, seen)
  if (seen.size !== CLAIMS_REPORTED || !view.members.includes(entry.by)) return
  emit({ type: 'error', message: 'removed ' + entry.by.slice(0, 12) + ': kept claiming to be host while the host was there' })
  try { kick(entry.by) } catch {} // e.g. a full room state
}

function changed (before) {
  if (view.host !== me) lastMedia = null // not ours to send any more; a later term as host starts with its own
  emit({ type: 'room', me, host: view.host, invite: view.opts.invite, media: view.opts.media, open: view.invites !== 'closed' })
  if (view.banned.includes(me)) return emit({ type: 'closed', reason: 'kicked' })
  if (view.closed) return emit({ type: 'closed', reason: 'ended' })
  for (const [id, conn] of peers) {
    if (view.banned.includes(id)) { // they got the state saying so; let it arrive, then go
      conn.end()
      setTimeout(() => conn.destroy(), FLUSH_TIMEOUT)
    }
  }
  if (before && before.host !== view.host) { // a new host: a new election state, and its own rosters from now
    roster = null
    candidacy = null
    lastAttempt = -1
    votedFor.clear()
    lastSawHost = now()
    sendRoster()
  }
  followSecret()
  // Let in under a share the host has since filled (two members let people in at once): they can never be listed.
  for (const conn of unlisted(null)) if (conn.via && roomstate.brought(view, roomstate.root(view, conn.via)) >= roomstate.MAX_BROUGHT) conn.destroy()
  if (inviteOpen) listenForGuests()
  reconcile()
}

// Listen on the invite topic the room state names, and tell the app the code once guests can find us with it.
function listenForGuests () {
  const topic = inviteTopic()
  if (topic === null ? announced !== null : !(announced && b4a.equals(topic, announced))) {
    if (announced) swarm.leave(announced).catch(() => {})
    announced = topic
    const flushed = topic ? swarm.join(topic, { server: true, client: false }).flushed() : null
    const done = () => { if (announced === topic) { announcing = null; listenForGuests() } }
    announcing = flushed && flushed.then(done, done) // a failed announcement still shows the code: the DHT may catch up
    // Requests that came in on the old code: the code they knew is gone.
    for (const conn of [...pending.values()]) conn.destroy()
  }
  const shown = announcing ? '' : knownCode()
  if (shown !== shownCode) {
    shownCode = shown
    emit({ type: 'code', code: shown })
  }
}

// A member passes on the new invite code: believed only if it is the code of the topic the host signed.
function onCode (msg, from) {
  const c = invite.normalize(msg.code)
  const topic = inviteTopic()
  if (!c || !topic || hex(invite.topic(c)) !== hex(topic) || codes.has(hex(topic))) return
  remember(c)
  listenForGuests()
  for (const [pid, conn] of peers) if (conn !== from && !view.banned.includes(pid)) send(conn, { code: c })
}

// Host: a new invite code. The old one stops working; members switch to the new topic when the room state reaches them.
function newCode () {
  if (!view || view.host !== me) throw new Error('only the host can change the invite code')
  const c = invite.generate()
  const topic = hex(invite.topic(c))
  remember(c) // before the state names it, so the app never sees the code go blank
  try { act('invite', topic) } catch (err) { codes.delete(topic); throw err } // e.g. a full room state
  for (const [pid, conn] of peers) if (!view.banned.includes(pid)) send(conn, { code: c })
}

// Host: members let in by someone else (invite 'all') join the signed list, so the room knows them if they come back.
// Never throws: it runs while handling a peer's line, and a full room must not take the host down.
function reconcile () {
  if (!view || view.host !== me || view.closed) return
  for (const [id, conn] of [...peers]) {
    if (view.members.includes(id) || view.banned.includes(id)) continue
    if (!conn.via) { conn.destroy(); continue } // only a ticket lets in someone the host didn't add itself
    // Over the share of whoever let them in (two members let people in at once), or a full room: they go.
    try { commit(roomstate.append(chain, keyPair, 'add', id, conn.via)) } catch { conn.destroy() }
  }
}

// Succession, like a Raft election (idea.md §6.6). The host signs a roster of the members linked to it every few
// seconds. When a member has lost the host for VOTE_AFTER, it asks for votes in turn (members in roster order, a
// step apart); a member votes only if it lost the host too, once per attempt, and not for an older roster than its
// own. A majority of the roster (one vote per member the host let in) makes the takeover; nothing less does, so a
// member can't jump the queue or take over from a host most of the room can see. With no majority for HOSTLESS (too
// few left), the first member in line takes over on its own word, which others accept only on their own clock.
let roster = null // the newest roster the current host signed
let rosterSeq = 0 // host: the last one we signed
let lastSawHost = 0 // when we last had a link to the host
let candidacy = null // ours: { d, attempt, roster, votes: Map(voter -> sig), at }
let lastAttempt = -1 // the highest attempt seen for the current state, ours or another candidate's
const votedFor = new Map() // `${d}:${attempt}` -> candidate we voted for

function sendRoster () {
  if (!view || view.host !== me || view.closed) return
  const members = view.members.filter((k) => k !== me && peers.has(k))
  rosterSeq = Math.max(Date.now(), rosterSeq + 1)
  roster = roomstate.signRoster(view, keyPair, rosterSeq, members)
  for (const conn of peers.values()) send(conn, { roster })
}

function onRoster (r, from) {
  if (!view || view.host === me || !roomstate.validRoster(view, r) || (roster && r.seq <= roster.seq)) return
  roster = { seq: r.seq, members: r.members.slice(), sig: r.sig }
  for (const conn of peers.values()) if (conn !== from) send(conn, { roster }) // members not linked to the host need it too
}

const rank = (list) => view.members.filter((k) => list.includes(k)).indexOf(me)

function electionTick () {
  if (!view || view.closed || view.host === me) return
  if (peers.has(view.host)) { lastSawHost = now(); candidacy = null; return }
  const lost = now() - lastSawHost
  const inLine = roster ? rank(roster.members) : -1
  if (inLine >= 0 && lost >= VOTE_AFTER + inLine * SUCCESSION_STEP &&
      (!candidacy || candidacy.d !== chain.length || now() - candidacy.at >= ELECTION_TIMEOUT)) {
    lastAttempt += 1
    candidacy = { d: chain.length, attempt: lastAttempt, roster, votes: new Map(), at: now() }
    vote(me, candidacy.d, candidacy.attempt, roster, (sig) => candidacy.votes.set(me, sig))
    for (const conn of peers.values()) send(conn, { elect: { d: candidacy.d, attempt: candidacy.attempt, roster } })
    tally()
  }
  // Too few left for a majority: after HOSTLESS, the first member in line (of everyone listed) takes over alone.
  const fallbackRank = view.members.filter((k) => k !== view.host).indexOf(me)
  if (fallbackRank >= 0 && lost >= HOSTLESS + fallbackRank * SUCCESSION_STEP) {
    try { commit(roomstate.append(chain, keyPair, 'succeed', null, null, { fallback: true })) } catch {}
  }
}
setInterval(electionTick, 1000).unref()

// Our vote for `candidate`, if we may give it: we lost the host too, it's on the same state, it's our first vote in
// this attempt, and its roster isn't older than ours.
function vote (candidate, d, attempt, r, give) {
  if (!view || view.host === me || d !== chain.length || peers.has(view.host)) return
  if (now() - lastSawHost < VOTE_AFTER || !Number.isSafeInteger(attempt) || attempt < 0) return
  if (!roomstate.validRoster(view, r) || !r.members.includes(me) || !r.members.includes(candidate)) return
  if (roster && r.seq < roster.seq) return
  const key = d + ':' + attempt
  if (votedFor.has(key) && votedFor.get(key) !== candidate) return
  votedFor.set(key, candidate)
  lastAttempt = Math.max(lastAttempt, attempt)
  give(roomstate.signVote(view, keyPair, d, attempt, candidate))
}

function onElect (msg, from) {
  const e = msg && typeof msg === 'object' ? msg : {}
  vote(from.peerId, e.d, e.attempt, e.roster, (sig) => send(from, { vote: { d: e.d, attempt: e.attempt, sig } }))
}

function onVote (msg, from) {
  const c = candidacy
  if (!c || !msg || msg.d !== c.d || msg.attempt !== c.attempt || c.d !== chain.length || !c.roster.members.includes(from.peerId)) return
  if (typeof msg.sig !== 'string' || !HEX128.test(msg.sig)) return
  if (!sodium.crypto_sign_verify_detached(b4a.from(msg.sig, 'hex'), roomstate.voteBytes(view.room, view.host, c.d, c.attempt, me), b4a.from(from.peerId, 'hex'))) return
  c.votes.set(from.peerId, msg.sig)
  tally()
}

// Enough votes: take over, with them as the proof.
function tally () {
  const c = candidacy
  if (!c || c.d !== chain.length || roomstate.groups(view, [...c.votes.keys()]).size < roomstate.needed(view, c.roster)) return
  const proof = { attempt: c.attempt, roster: c.roster, votes: [...c.votes].map(([by, sig]) => ({ by, sig })) }
  candidacy = null
  try { commit(roomstate.append(chain, keyPair, 'succeed', null, null, proof)) } catch {}
}

// Host: remove a member for good. The new secret and topic keep them from finding or proving their way back.
// A member sent something it can't honestly have sent: a room state whose signatures fail or that belongs to another
// room, or a host command while it isn't host. Links are Noise-authenticated, so we know exactly who sent it.
// The host removes them for good; anyone else can't sign a removal, so drops the link and tells the app.
function misbehaved (conn, why) {
  const id = conn.peerId
  emit({ type: 'error', message: 'disconnected ' + id.slice(0, 12) + ': ' + why })
  if (view && view.host === me && view.members.includes(id)) {
    try { return kick(id) } catch {} // e.g. the room state is full: still drop the link below
  }
  conn.destroy()
}

let lastRekey = null // the newest kick's new secret as signed by its author, for a member who missed it (onConnection)

function kick (id) {
  act('kick', String(id))
  const fresh = hex(crypto.randomBytes(32))
  // The kick entry this new secret follows: not just the last entry, which may be an 'add' that act's reconcile made.
  const at = chain.findLastIndex((e) => e.op === 'kick' && e.key === String(id))
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, rekeyBytes(at, fresh), keyPair.secretKey)
  secrets.set(chain[at].sig, fresh)
  moveRoom(fresh)
  lastRekey = { rekey: fresh, at, sig: hex(sig) }
  passRekey(lastRekey, null)
}

// The new secret after a kick is signed by the kick's author and tied to that kick entry, so members can pass it on
// to members who aren't linked to the host (finding 7), and nobody else can make one up.
const rekeyBytes = (at, secretHex) => b4a.concat([REKEY_NS, b4a.from(JSON.stringify({ room: chain[0].room, at, secret: secretHex }))])

function passRekey (msg, from) {
  for (const [pid, conn] of peers) if (conn !== from && !view.banned.includes(pid)) send(conn, msg)
}

function onRekey (msg, from) {
  const { rekey, at, sig } = msg
  if (!view || typeof rekey !== 'string' || !HEX64.test(rekey) || typeof sig !== 'string' || !HEX128.test(sig)) return
  if (!Number.isInteger(at) || at < 1 || at >= chain.length || chain[at].op !== 'kick') return
  // Only the newest kick's secret counts: an older one would move us back to a topic the kicked peer knows.
  if (chain.slice(at + 1).some((e) => e.op === 'kick')) return
  if (rekey === hex(roomSecret)) return // already moved (it reaches us on several links)
  if (!sodium.crypto_sign_verify_detached(b4a.from(sig, 'hex'), rekeyBytes(at, rekey), b4a.from(chain[at].by, 'hex'))) return
  secrets.set(chain[at].sig, rekey)
  moveRoom(rekey)
  lastRekey = { rekey, at, sig }
  passRekey(lastRekey, from)
}

// After the room state changes: if the kick whose secret we hold is no longer in it (it was on a branch that lost,
// e.g. a member's takeover), move back to the newest secret the winning state still has. Otherwise we'd stay on a
// topic only the losing side knows, cut off from the real room.
function followSecret () {
  if (!roomSecret) return
  const current = hex(roomSecret)
  const kicks = chain.filter((e) => e.op === 'kick')
  if (current === baseSecret || kicks.some((e) => secrets.get(e.sig) === current)) return
  const known = kicks.reverse().find((e) => secrets.has(e.sig))
  moveRoom(known ? secrets.get(known.sig) : baseSecret)
}

function moveRoom (secretHex) {
  if (secretHex === hex(roomSecret)) return
  const old = crypto.discoveryKey(roomSecret)
  roomSecret = b4a.from(secretHex, 'hex')
  swarm.leave(old).catch(() => {})
  swarm.join(crypto.discoveryKey(roomSecret), { server: true, client: true })
}

function act (op, key = null) {
  if (!view || !roomSecret) throw new Error('not in a room')
  commit(roomstate.append(chain, keyPair, op, key))
}

// Joins the room topic once we hold the secret, then opens the invite code so we can answer join requests too.
// shortcut: mesh (server+client), not the host star from idea.md §8; switch in Phase 1
async function enterRoom (secretHex) {
  roomSecret = b4a.from(secretHex, 'hex')
  baseSecret = secretHex
  lastSawHost = now() // a newcomer not linked to the host waits like everyone else before an election
  secrets.clear()
  lastRekey = null
  const topic = crypto.discoveryKey(roomSecret) // hashed, so DHT nodes never see the secret
  const wasGuest = guest
  guest = null
  try {
    if (wasGuest) {
      clearTimeout(wasGuest.timer)
      await swarm.leave(wasGuest.topic).catch(() => {}) // rejoined below as a server
    }
    await withTimeout(swarm.join(topic, { server: true, client: true }).flushed(), ENTER_TIMEOUT, 'joining the room')
    inviteOpen = true
    listenForGuests()
    // Announced before we report the room, so a code shared right away already finds us.
    if (announcing) await withTimeout(announcing, ENTER_TIMEOUT, 'announcing the invite code')
  } catch (err) {
    // Leave no half-joined room behind, so the app can create or join again.
    roomSecret = null
    inviteOpen = false
    chain = []
    view = null
    for (const conn of [...peers.values(), ...asking, ...pending.values()]) conn.destroy()
    swarm.leave(topic).catch(() => {})
    if (announced) swarm.leave(announced).catch(() => {})
    announced = null
    announcing = null
    shownCode = null
    throw err
  }
  return hex(topic)
}

async function create (name, opts) {
  if (roomSecret || guest) throw new Error('already in a room')
  setName(name)
  startSwarm(invite.generate())
  chain = roomstate.create(keyPair, { invite: opts.invite === 'host' ? 'host' : 'all', media: ['all', 'free'].includes(opts.media) ? opts.media : 'host' })
  view = roomstate.replay(chain)[0]
  changed(null)
  const made = myCode
  const topic = await enterRoom(hex(crypto.randomBytes(32)))
  emit({ type: 'created', code: made, topic })
}

// Guest gives up on an invite code: stop looking, drop every open request, and let the app try again.
function stopLooking (message) {
  if (!guest) return
  const { topic, timer, settle } = guest
  guest = null
  clearTimeout(timer)
  clearTimeout(settle)
  swarm.leave(topic).catch(() => {})
  for (const conn of [...asking]) conn.destroy() // their join dialogs close too
  asking.clear()
  emit({ type: 'error', message })
}

function setName (name) {
  myName = typeof name === 'string' ? name.slice(0, 64) : ''
}

function join (input, name) {
  if (roomSecret || guest) throw new Error('already in a room')
  const c = invite.normalize(input)
  if (!c) throw new Error("that isn't an invite code: paste the whole code from someone in the room")
  const topic = invite.topic(c)
  setName(name)
  startSwarm(c)
  guest = { topic, code: c, deadline: now() + FIND_HOST_TIMEOUT, timer: setTimeout(() => stopLooking('no room found for that code'), FIND_HOST_TIMEOUT) }
  swarm.join(topic, { server: false, client: true })
}

function approve (id, allow) {
  const conn = pending.get(String(id))
  if (!conn) throw new Error('that join request is gone')
  if (allow && !view.members.includes(conn.peerId) && view.members.length >= roomstate.MAX_MEMBERS) {
    throw new Error('the room is full')
  }
  if (allow && view.host === me) {
    if (!view.members.includes(conn.peerId)) commit(roomstate.append(chain, keyPair, 'add', conn.peerId))
  } else if (allow && view.opts.invite === 'host') {
    throw new Error('only the host can let people in')
  } else if (allow && !view.members.includes(conn.peerId)) {
    if (!view.members.includes(me)) throw new Error('you are not on the member list yet; try again in a moment')
    if (!canBring(roomstate.root(view, me), conn.peerId)) throw new Error('you have let in as many people as you can; ask the host to let them in')
  }
  pending.delete(String(id))
  emit({ type: 'join-closed', id: conn.peerId }) // answered: the app drops it from the list (refused above: it stays)
  if (!allow) {
    send(conn, { denied: 1 })
    return conn.end()
  }
  letIn(conn)
}

async function handle (msg) {
  switch (msg.type) {
    case 'identity':
      if (typeof msg.seed !== 'string' || !HEX64.test(msg.seed)) throw new Error('bad identity')
      seed = b4a.from(msg.seed, 'hex')
      return
    case 'create': return create(msg.name, msg)
    case 'join': return join(msg.code, msg.name)
    case 'approve': return approve(msg.id, msg.allow === true)
    case 'kick': return kick(msg.id)
    case 'handover':
      // A host nobody can reach would leave the room without one: no link drops, so nobody takes over.
      if (!peers.has(String(msg.id))) throw new Error('they are not connected right now')
      return act('handover', String(msg.id))
    case 'end': return act('close')
    case 'new-code': return newCode()
    case 'close-invites':
      if (!view || view.host !== me) throw new Error('only the host can close invitations')
      return act('invite', null)
    case 'send': {
      if (!('data' in msg)) throw new Error('send needs data')
      const line = JSON.stringify({ data: msg.data }) + '\n'
      for (const conn of peers.values()) conn.write(line)
      return
    }
    case 'media': {
      if (!view || view.host !== me) throw new Error('only the host sends the playback state')
      const m = cleanMedia(msg)
      if (!m) throw new Error('bad playback state')
      // shortcut: reaches only members linked to the host (mesh, no relay); sign and relay it if that proves too few
      const line = JSON.stringify({ media: m, at: Date.now() }) + '\n'
      lastMedia = line
      for (const conn of peers.values()) conn.write(line)
      return
    }
    case 'control': {
      if (!view) throw new Error('not in a room')
      if (view.opts.media !== 'all') throw new Error('only the host controls playback in this room')
      const c = cleanControl(msg)
      if (!c) throw new Error('bad playback request')
      if (!peers.has(view.host)) throw new Error('the host is not connected right now')
      return send(peers.get(view.host), { control: c })
    }
    case 'ready': {
      if (!READY.includes(msg.state)) throw new Error('bad ready state')
      myReady = msg.state
      myCasting = msg.casting === true
      for (const conn of peers.values()) send(conn, { ready: myReady, casting: myCasting })
      return
    }
    case 'leave': return shutdown()
    default: throw new Error('unknown type: ' + msg.type)
  }
}

let closing = false
async function shutdown () {
  if (closing) return
  closing = true
  try {
    if (swarm) {
      // Let our last lines (a chat message, the room's end) reach peers before the links close.
      const flushed = [...swarm.connections].map((c) => new Promise((resolve) => { c.once('close', resolve); c.end() }))
      await Promise.race([Promise.all(flushed), sleep(FLUSH_TIMEOUT)])
      await Promise.race([swarm.destroy(), sleep(SHUTDOWN_TIMEOUT - FLUSH_TIMEOUT)])
    }
  } finally {
    process.exit(0)
  }
}

onLines(process.stdin,
  (msg) => handle(msg).catch((err) => emit({ type: 'error', message: err.message })),
  () => emit({ type: 'error', message: 'command too large; ignored' }))
process.stdout.on('error', shutdown) // the app closed our stdout: nobody is listening any more
process.stdin.on('end', shutdown) // app went away
