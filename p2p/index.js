// OpenRave P2P sidecar. Talks to the Qt app with JSON lines on stdin/stdout.
//
// app -> core: {type:'create', name}            host a new room; answers 'created' with an invite code
//              {type:'join', code, name}        ask the host behind an invite code to let us in
//              {type:'approve', id, allow}      host's answer to a 'join-request'
//              {type:'send', data} | {type:'leave'}
// core -> app: {type:'created', code, topic} | {type:'join-request', id, name} | {type:'joined', topic}
//              {type:'peer', id, name} | {type:'peer-left', id, name} | {type:'message', from, data} | {type:'error', message}
//
// Wire (first line on every connection): {auth, name} from room members, {invite:1, name} from a guest with a code.
// The host answers an approved guest with {secret}, or {denied:1}.

const Hyperswarm = require('hyperswarm')
const crypto = require('hypercore-crypto')
const b4a = require('b4a')
const sodium = require('sodium-universal')
const process = require('process')
const invite = require('./invite.js')

const MAX_LINE = 64 * 1024
const AUTH_TIMEOUT = 10000 // to send a valid first line
const APPROVAL_TIMEOUT = 120000 // for the host's human to click Allow
const FIND_HOST_TIMEOUT = 60000 // for a guest to reach a host
const AUTH_NS = b4a.from('openrave/room-auth/v1')
const HEX64 = /^[0-9a-f]{64}$/

const swarm = new Hyperswarm()
const peers = new Map() // id hex -> member connection
const pending = new Map() // id hex -> guest connection waiting for the host's approval
let roomSecret = null
let hosting = false // true while our invite code is open
let guest = null // { topic, timer } while we look for a host
let myName = '' // our display name, sent in every first line

const emit = (msg) => process.stdout.write(JSON.stringify(msg) + '\n')
const send = (conn, msg) => conn.write(JSON.stringify(msg) + '\n')
const hex = (buf) => b4a.toString(buf, 'hex')

// Splits a byte stream into JSON objects, one per line. Drops bad or oversized lines.
// Buffers bytes, not text, so a multi-byte character split across chunks decodes intact.
function onLines (stream, cb) {
  let buf = b4a.alloc(0)
  stream.on('data', (chunk) => {
    buf = buf.length ? b4a.concat([buf, chunk]) : chunk
    let i
    while ((i = buf.indexOf(0x0a)) !== -1) {
      const line = b4a.toString(buf.subarray(0, i))
      buf = buf.subarray(i + 1)
      if (!line.trim()) continue
      let msg
      try { msg = JSON.parse(line) } catch { continue }
      if (msg && typeof msg === 'object') cb(msg)
    }
    if (buf.length > MAX_LINE) buf = b4a.alloc(0)
  })
}

// Proof that we know the room secret, bound to this Noise session and to our role in it.
// The role byte stops an intruder from passing by echoing our own proof back to us.
function proof (handshakeHash, initiator) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([AUTH_NS, handshakeHash, b4a.from([initiator ? 1 : 0])]), roomSecret)
  return out
}

function validProof (conn, auth) {
  if (typeof auth !== 'string' || !HEX64.test(auth)) return false
  return sodium.sodium_memcmp(b4a.from(auth, 'hex'), proof(conn.handshakeHash, !conn.isInitiator))
}

swarm.on('connection', (conn, info) => {
  const id = hex(info.publicKey)
  let state = 'new' // -> 'member', 'requesting' (host side) or 'asking' (guest side)
  let name = '' // the peer's display name from its first line; untrusted, the app cleans it
  conn.on('error', () => {}) // close follows; nothing to recover
  let timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)

  conn.admit = () => {
    state = 'member'
    clearTimeout(timer)
    const known = peers.has(id) // reconnect while the old connection is still open
    peers.set(id, conn)
    if (!known) emit({ type: 'peer', id, name })
  }

  if (roomSecret) send(conn, { auth: hex(proof(conn.handshakeHash, conn.isInitiator)), name: myName })
  else if (guest) {
    send(conn, { invite: 1, name: myName })
    state = 'asking'
    clearTimeout(guest.timer) // found a host; now we wait for its human
  } else return conn.destroy()

  onLines(conn, (msg) => {
    if (state === 'member') return emit({ type: 'message', from: id, data: msg.data })
    // Capped so a peer can't push huge strings through; the host's name arrives on its {auth} line.
    if (typeof msg.name === 'string') name = msg.name.slice(0, 64)

    if (state === 'asking') {
      if (typeof msg.secret === 'string' && HEX64.test(msg.secret)) {
        if (roomSecret) return conn.destroy() // another host already let us in (code collision)
        conn.admit()
        return enterRoom(msg.secret).then((topic) => emit({ type: 'joined', topic }))
      }
      if (msg.denied) {
        state = 'done'
        conn.destroy()
        return stopLooking('the host declined your request')
      }
      return // ignore the host's {auth}: we can't check it without the secret
    }

    if (state === 'new' && roomSecret && validProof(conn, msg.auth)) return conn.admit()
    if (state === 'new' && hosting && msg.invite) {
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
    if (pending.get(id) === conn) pending.delete(id)
    if (state === 'asking') return stopLooking('the host did not answer')
    if (state !== 'member' || peers.get(id) !== conn) return // never admitted, or replaced by a newer connection
    peers.delete(id)
    emit({ type: 'peer-left', id, name })
  })
})

// Joins the room topic once we hold the secret.
// shortcut: mesh (server+client), not the host star from idea.md §8; switch in Phase 1
async function enterRoom (secretHex) {
  roomSecret = b4a.from(secretHex, 'hex')
  const topic = crypto.discoveryKey(roomSecret) // hashed, so DHT nodes never see the secret
  if (guest) {
    clearTimeout(guest.timer)
    swarm.leave(guest.topic).catch(() => {})
    guest = null
  }
  await swarm.join(topic, { server: true, client: true }).flushed()
  return hex(topic)
}

async function create (name) {
  setName(name)
  if (roomSecret || guest) throw new Error('already in a room')
  const topic = await enterRoom(hex(crypto.randomBytes(32)))
  const code = invite.generate()
  hosting = true
  await swarm.join(invite.topic(code), { server: true, client: false }).flushed()
  emit({ type: 'created', code, topic })
}

// Guest gives up on an invite code: stop looking and let the app try again.
function stopLooking (message) {
  if (!guest) return
  clearTimeout(guest.timer)
  swarm.leave(guest.topic).catch(() => {})
  guest = null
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
  guest = { topic, timer: setTimeout(() => stopLooking('no host found for that code'), FIND_HOST_TIMEOUT) }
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
  send(conn, { secret: hex(roomSecret) }) // over the Noise session, to the key the host just approved
  conn.admit()
}

async function handle (msg) {
  switch (msg.type) {
    case 'create': return create(msg.name)
    case 'join': return join(msg.code, msg.name)
    case 'approve': return approve(msg.id, msg.allow === true)
    case 'send': {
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
  await swarm.destroy()
  process.exit(0)
}

onLines(process.stdin, (msg) => handle(msg).catch((err) => emit({ type: 'error', message: err.message })))
process.stdin.on('end', shutdown) // app went away
