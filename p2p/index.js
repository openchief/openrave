// OpenRave P2P sidecar. Talks to the Qt app with JSON lines on stdin/stdout.
//
// app -> core: {type:'create', name}            host a new room; answers 'created' with an invite code
//              {type:'join', code, name}        ask the host behind an invite code to let us in
//              {type:'approve', id, allow}      our answer to a 'join-request' (any member may answer; first wins)
//              {type:'send', data} | {type:'leave'}
// core -> app: {type:'created', code, topic} | {type:'joined', code, topic}
//              {type:'join-request', id, name} | {type:'join-closed', id}  (answered elsewhere, or the guest gave up)
//              {type:'peer', id, name} | {type:'peer-left', id, name} | {type:'message', from, name, data} | {type:'error', message}
//
// Wire (first line on every connection): {auth, name} from room members, {invite:1, name} from a guest with a code.
// Every member listens on the invite topic, so a guest asks all of them at once. The first member to answer sends
// {secret} or {denied:1}. A guest let in by one member proves the secret to the others on the links it already has.

const Hyperswarm = require('hyperswarm')
const crypto = require('hypercore-crypto')
const b4a = require('b4a')
const sodium = require('sodium-universal')
const process = require('process')
const invite = require('./invite.js')

const MAX_LINE = 64 * 1024
const AUTH_TIMEOUT = 10000 // to send a valid first line
const APPROVAL_TIMEOUT = 120000 // for someone in the room to click Allow
const FIND_HOST_TIMEOUT = 60000 // for a guest to reach anyone in the room
const SHUTDOWN_TIMEOUT = 3000 // leave the swarm cleanly if we can, but never hang the app
const MAX_PENDING = 8 // open join requests at once; the oldest makes room for a new one
const ENTER_TIMEOUT = 30000 // for the DHT to confirm our room and invite announcements
const AUTH_NS = b4a.from('openrave/room-auth/v1')
const HEX64 = /^[0-9a-f]{64}$/

const swarm = new Hyperswarm()
const peers = new Map() // id hex -> member connection
const pending = new Map() // id hex -> guest connection waiting for our answer
const asking = new Set() // guest side: connections to members we asked to let us in
let roomSecret = null
let inviteOpen = false // true once we're in a room: we answer join requests too
let guest = null // { topic, code, timer } while we look for the room
let myName = '' // our display name, sent in every first line

const emit = (msg) => process.stdout.write(JSON.stringify(msg) + '\n')
const withTimeout = (promise, ms, what) => Promise.race([
  promise,
  new Promise((resolve, reject) => setTimeout(() => reject(new Error(what + ' timed out')), ms))
])
const send = (conn, msg) => conn.write(JSON.stringify(msg) + '\n')
const hex = (buf) => b4a.toString(buf, 'hex')

// Splits a byte stream into JSON objects, one per line. Drops bad or oversized lines.
// Buffers bytes, not text, so a multi-byte character split across chunks decodes intact.
function onLines (stream, cb, onOversize = () => {}) {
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
      if (msg && typeof msg === 'object') cb(msg)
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

// Guest side: whether to believe a {secret}. The sender must have proved that same secret on its {auth} line,
// and if other members we asked already sent their proofs, at least one must agree. This stops a fake room
// that only knows the (brute-forceable) code from out-racing the real one once any real member has spoken.
// shortcut: a fake room that is the only one we reached still wins; idea.md §6.1b PAKE replaces this in Phase 3
function trustSecret (sender, secret) {
  const vouches = (c) => validProof(c, c.theirAuth, secret)
  if (!vouches(sender)) return false
  const others = [...asking].filter((c) => c !== sender && c.theirAuth)
  return others.length === 0 || others.some(vouches)
}

swarm.on('connection', (conn, info) => {
  const id = hex(info.publicKey)
  let state = 'new' // -> 'member', 'requesting' (we decide on them) or 'asking' (we asked them)
  let name = '' // the peer's display name from its first line; untrusted, the app cleans it
  conn.on('error', () => {}) // close follows; nothing to recover
  let timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)
  conn.theirAuth = null // a member's {auth} that arrived while we were still asking; checked once we hold the secret

  conn.admit = () => {
    state = 'member'
    clearTimeout(timer)
    const old = peers.get(id) // reconnect while the old connection is still open
    peers.set(id, conn)
    if (old) old.destroy() // one link per peer, or its messages would arrive twice
    else emit({ type: 'peer', id, name })
  }

  // Another member just let us in: prove the secret here too and check the proof this member sent us.
  // Hyperswarm keeps one link per peer, so this link has to become the member link.
  conn.upgrade = () => {
    asking.delete(conn)
    send(conn, { auth: hex(proof(conn.handshakeHash, conn.isInitiator)), name: myName })
    if (conn.theirAuth === null) { // their proof hasn't arrived yet: wait for it like any new link
      state = 'new'
      clearTimeout(timer)
      timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)
      return
    }
    if (validProof(conn, conn.theirAuth)) conn.admit()
    else conn.destroy()
  }

  if (roomSecret) send(conn, { auth: hex(proof(conn.handshakeHash, conn.isInitiator)), name: myName })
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
      if ('data' in msg) emit({ type: 'message', from: id, name, data: msg.data })
      return
    }
    // Capped so a peer can't push huge strings through; members send theirs on the {auth} line.
    if (typeof msg.name === 'string' && state !== 'requesting') name = msg.name.slice(0, 64)

    if (state === 'asking') {
      if (typeof msg.auth === 'string') conn.theirAuth = msg.auth
      if (typeof msg.secret === 'string' && HEX64.test(msg.secret)) {
        if (roomSecret || !guest) return conn.destroy() // already let in elsewhere, or we gave up (e.g. declined)
        if (!trustSecret(conn, b4a.from(msg.secret, 'hex'))) return conn.destroy()
        asking.delete(conn)
        conn.admit()
        const code = guest.code
        const entered = enterRoom(msg.secret, code) // sets roomSecret before its first await
        for (const other of [...asking]) other.upgrade()
        return entered.then(
          (topic) => emit({ type: 'joined', code, topic }),
          (err) => emit({ type: 'error', message: 'could not enter the room: ' + err.message }))
      }
      if (msg.denied) {
        state = 'done'
        conn.destroy()
        return stopLooking('your request to join was declined')
      }
      return
    }

    // A guest we were deciding on got in through another member and now proves the secret to us.
    if (state === 'requesting' && validProof(conn, msg.auth)) {
      pending.delete(id)
      emit({ type: 'join-closed', id })
      return conn.admit()
    }
    if (state === 'new' && roomSecret && validProof(conn, msg.auth)) return conn.admit()
    if (state === 'new' && roomSecret && (msg.secret || msg.denied)) return // a second member answered too late; harmless
    if (state === 'new' && inviteOpen && msg.invite) {
      if (pending.size >= MAX_PENDING) pending.values().next().value.destroy() // its close sends join-closed
      state = 'requesting'
      clearTimeout(timer)
      timer = setTimeout(() => conn.destroy(), APPROVAL_TIMEOUT)
      pending.set(id, conn)
      return emit({ type: 'join-request', id, name })
    }
    conn.destroy()
  })

  conn.on('close', () => {
    clearTimeout(timer)
    if (pending.get(id) === conn) {
      pending.delete(id)
      emit({ type: 'join-closed', id })
    }
    if (state === 'asking') {
      asking.delete(conn)
      if (asking.size === 0 && guest) {
        // Others in the room may still be found: only give up once the find window is over.
        const left = guest.deadline - Date.now()
        if (left <= 0) stopLooking('nobody in the room answered')
        else guest.timer = setTimeout(() => stopLooking('nobody in the room answered'), left)
      }
      return
    }
    if (state !== 'member' || peers.get(id) !== conn) return // never admitted, or replaced by a newer connection
    peers.delete(id)
    emit({ type: 'peer-left', id, name })
  })
})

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
    for (const conn of [...peers.values(), ...asking, ...pending.values()]) conn.destroy()
    swarm.leave(topic).catch(() => {})
    swarm.leave(inviteTopic).catch(() => {})
    throw err
  }
  return hex(topic)
}

async function create (name) {
  if (roomSecret || guest) throw new Error('already in a room')
  setName(name)
  const code = invite.generate()
  const topic = await enterRoom(hex(crypto.randomBytes(32)), code)
  emit({ type: 'created', code, topic })
}

// Guest gives up on an invite code: stop looking, drop every open request, and let the app try again.
function stopLooking (message) {
  if (!guest) return
  const { topic, timer } = guest
  guest = null
  clearTimeout(timer)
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
  guest = { topic, code, deadline: Date.now() + FIND_HOST_TIMEOUT, timer: setTimeout(() => stopLooking('no room found for that code'), FIND_HOST_TIMEOUT) }
  swarm.join(topic, { server: false, client: true })
}

function approve (id, allow) {
  const conn = pending.get(String(id))
  if (!conn) throw new Error('that join request is gone')
  pending.delete(String(id))
  if (!allow) {
    send(conn, { denied: 1 })
    return conn.end()
  }
  send(conn, { secret: hex(roomSecret) }) // over the Noise session, to the key we just approved
  conn.admit()
}

async function handle (msg) {
  switch (msg.type) {
    case 'create': return create(msg.name)
    case 'join': return join(msg.code, msg.name)
    case 'approve': return approve(msg.id, msg.allow === true)
    case 'send': {
      if (!('data' in msg)) throw new Error('send needs data')
      const line = JSON.stringify({ data: msg.data }) + '\n'
      for (const conn of peers.values()) conn.write(line)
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
    await Promise.race([swarm.destroy(), new Promise((resolve) => setTimeout(resolve, SHUTDOWN_TIMEOUT))])
  } finally {
    process.exit(0)
  }
}

onLines(process.stdin,
  (msg) => handle(msg).catch((err) => emit({ type: 'error', message: err.message })),
  () => emit({ type: 'error', message: 'command too large; ignored' }))
process.stdout.on('error', shutdown) // the app closed our stdout: nobody is listening any more
process.stdin.on('end', shutdown) // app went away
