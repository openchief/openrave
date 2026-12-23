// OpenRave P2P sidecar. Talks to the Qt app with JSON lines on stdin/stdout.
//
// app -> core: {type:'identity', seed}               master seed (64 hex) from node_priv_key.json; must come first
//              {type:'create', name, invite, media}  host a new room; invite 'all'|'host', media 'host'|'all'|'free'
//              {type:'join', code, name}             ask the members behind an invite code to let us in
//              {type:'approve', id, allow}           our answer to a 'join-request' (first answer wins)
//              {type:'kick', id} | {type:'handover', id} | {type:'end'}   host only (idea.md §6.6)
//              {type:'send', data} | {type:'leave'}
//              {type:'media', playing, position, rate, file, waiting}   host only: the playback state, sent on every
//                                                    change and every ~2 s (idea.md §8); file {name, size, video?,
//                                                    channel?, stream?} where video is a web video's 11-character ID,
//                                                    channel an IPTV channel's iptv-org ID and stream its index there
//              {type:'control', action, position, rate, video, channel, stream}  a member asks the host to
//                                                    play/pause/seek/change speed, to open a web video by its 11-character
//                                                    ID, or an IPTV channel by its ID and stream index (media 'all' only)
//              {type:'ready', state}                 ours: 'none' (no file), 'ready' or 'buffering'
// core -> app: {type:'created', code, topic} | {type:'joined', code, topic}
//              {type:'room', me, host, invite, media}   our key, the host's key and the options; on every change
//              {type:'closed', reason}                  'ended' (by the host) or 'kicked': the app should leave
//              {type:'join-request', id, name} | {type:'join-closed', id}  (answered elsewhere, or the guest gave up)
//              {type:'peer', id, name} | {type:'peer-left', id, name} | {type:'message', from, name, data} | {type:'error', message}
//              {type:'media', playing, position, rate, file, waiting, at}   from the host; at is in our clock (ms)
//              {type:'control', from, action, position | rate | video | channel+stream}   to the host only
//              {type:'ready', id, state}
//
// Wire (first line on every connection): {auth, name, chain} from room members, {invite:1, name} from a guest with a
// code. Then between members: {data} (chat), {chain} (the signed room state, roomstate.js), {rekey} (host, after a kick),
// {media, at} (host), {control} (to the host), {ready}, {ping} / {pong, t} (clock offset).
// Every member listens on the invite topic, so a guest asks all of them at once. With invite 'all' the first member to
// answer sends {secret, chain} or {denied:1}; with 'host' only the host is asked. Known members get back in at once.
// A guest let in by one member proves the secret to the others on the links it already has.

const Hyperswarm = require('hyperswarm')
const crypto = require('hypercore-crypto')
const b4a = require('b4a')
const sodium = require('sodium-universal')
const process = require('process')
const invite = require('./invite.js')
const roomstate = require('./roomstate.js')

const MAX_LINE = 256 * 1024 // a full room chain fits (roomstate.js)
const AUTH_TIMEOUT = 10000 // to send a valid first line
const APPROVAL_TIMEOUT = 120000 // for someone in the room to click Allow
const FIND_HOST_TIMEOUT = 60000 // for a guest to reach anyone in the room
const SHUTDOWN_TIMEOUT = 3000 // leave the swarm cleanly if we can, but never hang the app
const FLUSH_TIMEOUT = 1000 // part of the above: for our last lines (e.g. the room's end) to reach peers
const MAX_PENDING = 8 // open join requests at once; more are refused, so spam can't push a real request out
const REQUEST_INTERVAL = 3000 // at most one new join request this often (spam would bury real ones in dialogs)
const ENTER_TIMEOUT = 30000 // for the DHT to confirm our room and invite announcements
const SUCCESSION_STEP = 5000 // the n-th member in line waits n steps before taking over from a host that left
const HERE_INTERVAL = 30000 // the host answers a wrong takeover at most this often (answerTakeover)
const CLAIMS_REPORTED = 3 // wrong takeovers by one member before the host is told
const ALONE_WINDOW = 10 * 60000 // a host that lost every link this recently accepts a takeover rather than fight it
const SECRET_SETTLE = 1500 // guest: after the first secret, wait this long for every member's proof (decideJoin)
const CHAT_BURST = 20 // chat messages one member may send per CHAT_WINDOW
const CHAT_WINDOW = 5000 // also the window for the playback limits below
const MEDIA_BURST = 20 // playback states the host may send per window (one per change, plus one every ~2 s)
const CONTROL_BURST = 10 // control requests and ready changes one member may send per window
const PING_INTERVAL = 2000 // clock pings to every member link
const PING_SAMPLES = 8 // the offset comes from the lowest-RTT of the last few pings
const CONTROLS = ['play', 'pause', 'seek', 'rate', 'video', 'channel']
const READY = ['none', 'ready', 'buffering']
const DENY_GRACE = 15000 // guest: after a decline, how long the other members still have to let us in
const AUTH_NS = b4a.from('openrave/room-auth/v1')
const ROOM_KEY_NS = b4a.from('openrave/room-key/v1')
const HEX64 = /^[0-9a-f]{64}$/
const VIDEO_ID = /^[A-Za-z0-9_-]{11}$/
const CHANNEL_ID = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,99}$/ // an iptv-org channel ID, e.g. CGTN.cn
const MAX_STREAM = 999 // a channel's stream index; iptv-org lists a handful at most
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
let successionTimer = null
let lastRequestAt = 0 // when we last showed a join request (REQUEST_INTERVAL)
let aloneAt = 0 // when our last member link dropped (adopt: a host that was cut off steps down for a fair takeover)
let myReady = 'none' // what we last told members about our player
let lastMedia = null // host: the last playback state we sent, for members who arrive between states

const emit = (msg) => process.stdout.write(JSON.stringify(msg) + '\n')
const withTimeout = (promise, ms, what) => Promise.race([
  promise,
  new Promise((resolve, reject) => setTimeout(() => reject(new Error(what + ' timed out')), ms))
])
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))
const send = (conn, msg) => conn.write(JSON.stringify(msg) + '\n')
const hex = (buf) => b4a.toString(buf, 'hex')

// Splits a byte stream into JSON objects, one per line. Drops bad or oversized lines.
// Buffers bytes, not text, so a multi-byte character split across chunks decodes intact.
// Nothing a line contains may throw out of here (that would end the process): onThrow decides what happens instead.
function onLines (stream, cb, onOversize = () => {}, onThrow = (err) => emit({ type: 'error', message: err.message })) {
  let buf = b4a.alloc(0)
  let skipping = false // inside an oversized line: drop bytes until its newline, so its tail isn't parsed as a line
  stream.on('data', (chunk) => {
    buf = buf.length ? b4a.concat([buf, chunk]) : chunk
    let i
    while ((i = buf.indexOf(0x0a)) !== -1) {
      if (stream.destroyed) return // dropped mid-chunk: ignore whatever else it sent
      const tooLong = skipping || i > MAX_LINE
      const line = tooLong ? '' : b4a.toString(buf.subarray(0, i))
      buf = buf.subarray(i + 1)
      if (tooLong) {
        skipping = false
        onOversize()
        continue
      }
      if (!line.trim()) continue
      let msg
      try { msg = JSON.parse(line) } catch { continue }
      if (!msg || typeof msg !== 'object') continue
      try { cb(msg) } catch (err) { onThrow(err) }
    }
    if (buf.length > MAX_LINE) {
      buf = b4a.alloc(0)
      skipping = true
    }
  })
}

// Proof that we know the room secret, bound to this Noise session and to our role in it.
// The role byte stops an intruder from passing by echoing our own proof back to us.
function proof (handshakeHash, initiator, key = roomSecret) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([AUTH_NS, handshakeHash, b4a.from([initiator ? 1 : 0])]), key)
  return out
}

function validProof (conn, auth, key = roomSecret) {
  if (typeof auth !== 'string' || !HEX64.test(auth)) return false
  return sodium.sodium_memcmp(b4a.from(auth, 'hex'), proof(conn.handshakeHash, !conn.isInitiator, key))
}

// A member's first line: the proof and our name. The room state goes out only once the other side has proved the
// secret too (admit), so whoever finds the room can't read the member list. The exception is a guest just let in:
// its chain shows the other members that the host added it (needed in host-only rooms).
const hello = (conn, withChain = false) => ({ auth: hex(proof(conn.handshakeHash, conn.isInitiator)), name: myName, ...(withChain ? { chain } : {}) })

// Guest side: which secret to believe, once the members we reached have had SECRET_SETTLE to speak. A secret is
// taken only if *every* member that sent a proof proved that same secret: two rooms answering one code means one
// of them is fake (the code is brute-forceable), and we can't tell which, so we refuse rather than guess.
// shortcut: a fake room that is the only one we reached still wins; idea.md §6.1b PAKE replaces this in Phase 3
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
  clearTimeout(guest.denyTimer) // let in after all
  asking.delete(pick)
  pick.admit()
  const code = guest.code
  const entered = enterRoom(pick.offer.secret, code) // sets roomSecret before its first await
  for (const other of [...asking]) other.upgrade()
  entered.then(
    (topic) => emit({ type: 'joined', code, topic }),
    (err) => emit({ type: 'error', message: 'could not enter the room: ' + err.message }))
}

// Our room key: the same seed and code always give the same key, so the room knows us when we come back;
// another room sees an unrelated key (idea.md §6.6).
function startSwarm (code) {
  if (!seed) throw new Error('no identity yet')
  const roomSeed = b4a.alloc(32)
  sodium.crypto_generichash(roomSeed, b4a.concat([ROOM_KEY_NS, b4a.from(code)]), seed)
  keyPair = crypto.keyPair(roomSeed)
  me = hex(keyPair.publicKey)
  if (swarm) swarm.destroy().catch(() => {}) // an earlier attempt that failed
  const s = new Hyperswarm({ keyPair, firewall: (key) => view !== null && view.banned.includes(hex(key)) })
  // The old swarm closes in the background: its late connections must not touch this room's state.
  s.on('connection', (conn, info) => s === swarm ? onConnection(conn, info) : conn.destroy())
  swarm = s
  chain = []
  view = null
}

function onConnection (conn, info) {
  const id = hex(info.publicKey)
  let state = 'new' // -> 'member', 'requesting' (we decide on them) or 'asking' (we asked them)
  let name = '' // the peer's display name from its first line; untrusted, the app cleans it
  conn.on('error', () => {}) // close follows; nothing to recover
  let timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)
  conn.peerId = id
  conn.theirAuth = null // a member's {auth} that arrived while we were still asking; checked once we hold the secret
  conn.theirChain = null // and the room state it came with

  conn.admit = () => {
    state = 'member'
    clearTimeout(timer)
    const old = peers.get(id) // reconnect while the old connection is still open
    peers.set(id, conn)
    if (old) old.destroy() // one link per peer, or its messages would arrive twice
    else emit({ type: 'peer', id, name })
    if (chain.length) send(conn, { chain }) // now that they're in: our copy of the room state
    send(conn, { ready: myReady }) // every member keeps it, so a new host already knows who is ready
    reconcile()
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
    if (validProof(conn, conn.theirAuth) && welcome(conn, conn.theirChain)) conn.admit()
    else conn.destroy()
  }

  if (roomSecret) send(conn, hello(conn))
  else if (guest) {
    send(conn, { invite: 1, name: myName })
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
        if (m) emit({ type: 'media', ...m, at: msg.at - (conn.offset || 0) })
      }
      if ('control' in msg && view && view.host === me && view.opts.media === 'all' && allowed(conn, 'control', CONTROL_BURST)) {
        const c = cleanControl(msg.control)
        if (c) emit({ type: 'control', from: id, ...c })
      }
      if (READY.includes(msg.ready) && allowed(conn, 'ready', CONTROL_BURST)) {
        emit({ type: 'ready', id, state: msg.ready })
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
      }
      if ('rekey' in msg && allowed(conn, 'rekey', 5)) onRekey(msg, conn)
      return
    }
    // Capped so a peer can't push huge strings through; members send theirs on the {auth} line.
    if (typeof msg.name === 'string' && state !== 'requesting') name = msg.name.slice(0, 64)

    if (state === 'asking') {
      if (typeof msg.auth === 'string') {
        conn.theirAuth = msg.auth
        conn.theirChain = msg.chain ?? null
      }
      if (typeof msg.secret === 'string' && HEX64.test(msg.secret)) {
        if (roomSecret || !guest) return conn.destroy() // already let in elsewhere, or we gave up (e.g. declined)
        conn.offer = { secret: msg.secret, chain: msg.chain }
        // Give the other members' proofs a moment to arrive, so a fake room can't win just by answering first.
        if (!guest.settle) guest.settle = setTimeout(decideJoin, SECRET_SETTLE)
        return
      }
      if (msg.denied) {
        // Anyone who knows the code can send this, unproven: it ends only this member's answer. The others still
        // get a short while to let us in before we report the decline.
        state = 'done'
        asking.delete(conn)
        conn.destroy()
        guest.declined = true
        if (asking.size === 0) return stopLooking('your request to join was declined')
        if (!guest.denyTimer) guest.denyTimer = setTimeout(() => stopLooking('your request to join was declined'), DENY_GRACE)
      }
      return
    }

    // A guest we were deciding on got in through another member and now proves the secret to us.
    if (state === 'requesting' && validProof(conn, msg.auth)) {
      pending.delete(id)
      if (!conn.silent) emit({ type: 'join-closed', id })
      return welcome(conn, msg.chain ?? null) ? conn.admit() : conn.destroy()
    }
    if (state === 'new' && roomSecret && validProof(conn, msg.auth)) return welcome(conn, msg.chain ?? null) ? conn.admit() : conn.destroy()
    if (state === 'new' && roomSecret && (msg.secret || msg.denied)) return // a second member answered too late; harmless
    if (state === 'new' && inviteOpen && msg.invite) {
      if (view.banned.includes(id)) return conn.destroy()
      if (view.members.includes(id)) return letIn(conn) // a member coming back: nobody needs to click Allow
      // Refuse rather than evict: anyone with the code can send requests, and evicting the oldest would let them
      // push a real guest's request out. Hyperswarm retries, so an honest guest refused now gets through later.
      if (pending.size >= MAX_PENDING || Date.now() - lastRequestAt < REQUEST_INTERVAL) return conn.destroy()
      lastRequestAt = Date.now()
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
    if (pending.get(id) === conn) {
      pending.delete(id)
      if (!conn.silent) emit({ type: 'join-closed', id })
    }
    if (state === 'asking') {
      asking.delete(conn)
      if (asking.size === 0 && guest) {
        // Others in the room may still be found: only give up once the find window is over.
        const why = guest.declined ? 'your request to join was declined' : 'nobody in the room answered'
        const left = guest.deadline - Date.now()
        if (left <= 0 || guest.declined) stopLooking(why)
        else guest.timer = setTimeout(() => stopLooking(why), left)
      }
      return
    }
    if (state !== 'member' || peers.get(id) !== conn) return // never admitted, or replaced by a newer connection
    peers.delete(id)
    emit({ type: 'peer-left', id, name })
    if (peers.size === 0) aloneAt = Date.now() // nobody could reach us: a takeover from now on is fair (adopt)
    if (view && id === view.host) scheduleSuccession()
  })
}

// At most `burst` messages of one kind per CHAT_WINDOW from one member; the rest are dropped, so a flood can't swamp
// the app.
function allowed (conn, kind, burst) {
  const t = Date.now()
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
  const { playing, position, rate, file, waiting } = m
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
  const w = Array.isArray(waiting) ? waiting.filter((x) => typeof x === 'string' && HEX64.test(x)).slice(0, roomstate.MAX_MEMBERS) : []
  return { playing, position, rate, file: f, waiting: w }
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
}
setInterval(() => {
  const t = Date.now()
  for (const conn of peers.values()) {
    const pings = (conn.pings ||= [])
    pings.push(t)
    if (pings.length > PING_SAMPLES) pings.shift() // unanswered ones expire
    send(conn, { ping: t })
  }
}, PING_INTERVAL).unref()

// A link that proved the room secret: take its room state if it's newer, then check it's allowed in.
function welcome (conn, theirChain) {
  if (theirChain !== null && !adopt(theirChain, conn)) {
    misbehaved(conn, 'sent a forged room state') // it proved the secret, so this is a member, not a stranger
    return false
  }
  if (view.banned.includes(conn.peerId)) return false
  if (view.members.includes(conn.peerId)) return true
  // Proving the secret is enough in an invite-'all' room, but not once the member list is full: otherwise someone
  // holding the secret could bring in keys without end.
  return view.opts.invite === 'all' && view.members.length < roomstate.MAX_MEMBERS
}

function letIn (conn) {
  send(conn, { secret: hex(roomSecret), chain }) // over the Noise session, to the key we just approved
  conn.admit()
}

// Our own change to the room state: keep it, tell everyone, act on it.
function commit ({ chain: next, state }) {
  const before = view
  chain = next
  view = state
  for (const conn of peers.values()) send(conn, { chain })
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
    if (r.d < chain.length) send(from, { chain })
    return true
  }
  for (let i = Math.max(r.d, 1); i < r.chain.length; i++) {
    if (r.chain[i].op !== 'succeed') continue
    const old = r.states[i - 1].host
    const claimant = r.chain[i].by
    // A takeover of us: only a question while our own chain still says we're host (a rejoining ex-host has none).
    if (old === me && view && view.host === me) {
      // We lost every link a moment ago and this claim comes on a fresh link (not one that has synced with us, so it
      // was signed out of our sight): fair, step down. A link that has synced could see us; that falls through.
      if (Date.now() - aloneAt < ALONE_WINDOW && !(from && from.synced)) break
      if (from && from.peerId === claimant && from.synced) { // signed while linked to us: it could see we're here
        misbehaved(from, 'claimed to be host while the host was there')
        return true
      }
      answerTakeover(claimant)
      return true
    }
    // Another host we can still see: not our call to replace it, so let it answer. If the host itself sends the
    // chain, though, it has stepped down.
    if (old !== me && peers.has(old) && !(from && from.peerId === old)) {
      send(peers.get(old), { chain: r.chain })
      return true
    }
  }
  const before = view
  chain = r.chain
  view = r.states[r.states.length - 1]
  for (const conn of peers.values()) if (conn !== from) send(conn, { chain }) // pass it on: not everyone links to everyone
  changed(before)
  return true
}

// Someone claimed our host role while we were still around for others (we never lost every link). Our 'here' entry
// wins the fork while the takeover is still its chain's tip, but every answer is a permanent entry, so a rogue
// member claiming over and over could fill the room state: at most one answer per HERE_INTERVAL, and repeat
// claimers are reported to the host. (A claimant that was linked to us the whole time is handled in adopt.)
let lastHere = 0
const claims = new Map() // member key -> claims we answered
function answerTakeover (claimant) {
  if (Date.now() - lastHere < HERE_INTERVAL) return
  lastHere = Date.now()
  try { commit(roomstate.append(chain, keyPair, 'here')) } catch { return }
  const n = (claims.get(claimant) || 0) + 1
  claims.set(claimant, n)
  if (n === CLAIMS_REPORTED) emit({ type: 'error', message: 'member ' + claimant.slice(0, 12) + ' keeps claiming to be host; consider removing them' })
}

function changed (before) {
  if (view.host !== me) lastMedia = null // not ours to send any more; a later term as host starts with its own
  emit({ type: 'room', me, host: view.host, invite: view.opts.invite, media: view.opts.media })
  if (view.banned.includes(me)) return emit({ type: 'closed', reason: 'kicked' })
  if (view.closed) return emit({ type: 'closed', reason: 'ended' })
  for (const [id, conn] of peers) {
    if (view.banned.includes(id)) { // they got the state saying so; let it arrive, then go
      conn.end()
      setTimeout(() => conn.destroy(), FLUSH_TIMEOUT)
    }
  }
  if (before && before.host !== view.host) clearTimeout(successionTimer)
  reconcile()
}

// Host: members let in by someone else (invite 'all') join the signed list, so the room knows them if they come back.
// Never throws: it runs while handling a peer's line, and a full room must not take the host down.
function reconcile () {
  if (!view || view.host !== me || view.closed) return
  for (const id of peers.keys()) {
    if (view.members.includes(id) || view.banned.includes(id)) continue
    if (view.members.length >= roomstate.MAX_MEMBERS) return // welcome stops new ones; these stay unlisted guests
    try { commit(roomstate.append(chain, keyPair, 'add', id)) } catch { return }
  }
}

// The host's link dropped: members take over in list order, each waiting its turn (idea.md §6.6).
function scheduleSuccession () {
  clearTimeout(successionTimer)
  if (!view || view.closed || view.host === me) return
  const host = view.host
  const rank = view.members.filter((k) => k !== host).indexOf(me)
  if (rank < 0) return
  successionTimer = setTimeout(() => {
    if (!view || view.host !== host || peers.has(host)) return // someone took over, or the host is back
    try { commit(roomstate.append(chain, keyPair, 'succeed')) } catch {}
  }, (rank + 1) * SUCCESSION_STEP)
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

function kick (id) {
  act('kick', String(id))
  const fresh = hex(crypto.randomBytes(32))
  const at = chain.length - 1 // the kick entry this new secret follows
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, rekeyBytes(at, fresh), keyPair.secretKey)
  moveRoom(fresh)
  passRekey({ rekey: fresh, at, sig: hex(sig) }, null)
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
  moveRoom(rekey)
  passRekey(msg, from)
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
async function enterRoom (secretHex, code) {
  roomSecret = b4a.from(secretHex, 'hex')
  const topic = crypto.discoveryKey(roomSecret) // hashed, so DHT nodes never see the secret
  const inviteTopic = invite.topic(code)
  const wasGuest = guest
  guest = null
  try {
    if (wasGuest) {
      clearTimeout(wasGuest.timer)
      await swarm.leave(wasGuest.topic).catch(() => {}) // rejoined below as a server
    }
    await withTimeout(swarm.join(topic, { server: true, client: true }).flushed(), ENTER_TIMEOUT, 'joining the room')
    inviteOpen = true
    // Announced before we report the room, so a code shared right away already finds us.
    await withTimeout(swarm.join(inviteTopic, { server: true, client: false }).flushed(), ENTER_TIMEOUT, 'announcing the invite code')
  } catch (err) {
    // Leave no half-joined room behind, so the app can create or join again.
    roomSecret = null
    inviteOpen = false
    chain = []
    view = null
    for (const conn of [...peers.values(), ...asking, ...pending.values()]) conn.destroy()
    swarm.leave(topic).catch(() => {})
    swarm.leave(inviteTopic).catch(() => {})
    throw err
  }
  return hex(topic)
}

async function create (name, opts) {
  if (roomSecret || guest) throw new Error('already in a room')
  setName(name)
  const code = invite.generate()
  startSwarm(code)
  chain = roomstate.create(keyPair, { invite: opts.invite === 'host' ? 'host' : 'all', media: ['all', 'free'].includes(opts.media) ? opts.media : 'host' })
  view = roomstate.replay(chain)[0]
  changed(null)
  const topic = await enterRoom(hex(crypto.randomBytes(32)), code)
  emit({ type: 'created', code, topic })
}

// Guest gives up on an invite code: stop looking, drop every open request, and let the app try again.
function stopLooking (message) {
  if (!guest) return
  const { topic, timer, settle, denyTimer } = guest
  guest = null
  clearTimeout(timer)
  clearTimeout(settle)
  clearTimeout(denyTimer)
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
  const code = invite.normalize(input)
  if (!code) throw new Error('an invite code is 3 words, like purple-falcon-river')
  const topic = invite.topic(code)
  setName(name)
  startSwarm(code)
  guest = { topic, code, deadline: Date.now() + FIND_HOST_TIMEOUT, timer: setTimeout(() => stopLooking('no room found for that code'), FIND_HOST_TIMEOUT) }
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
  }
  pending.delete(String(id))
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
      for (const conn of peers.values()) send(conn, { ready: myReady })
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
