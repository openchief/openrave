// OpenRave P2P sidecar. Talks to the Qt app with JSON lines on stdin/stdout.
//
// app -> core: {type:'create'} | {type:'join', secret:<64 hex>} | {type:'send', data} | {type:'leave'}
// core -> app: {type:'joined', secret, topic} | {type:'peer', id} | {type:'peer-left', id}
//              {type:'message', from, data} | {type:'error', message}

const Hyperswarm = require('hyperswarm')
const crypto = require('hypercore-crypto')
const b4a = require('b4a')
const sodium = require('sodium-universal')
const process = require('process')

const MAX_LINE = 64 * 1024
const AUTH_TIMEOUT = 10000
const AUTH_NS = b4a.from('openrave/room-auth/v1')

const swarm = new Hyperswarm()
const peers = new Map() // id hex -> authenticated connection
let discovery = null
let roomSecret = null

const emit = (msg) => process.stdout.write(JSON.stringify(msg) + '\n')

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

swarm.on('connection', (conn, info) => {
  const id = b4a.toString(info.publicKey, 'hex')
  let authed = false
  conn.on('error', () => {}) // close follows; nothing to recover
  if (!roomSecret) return conn.destroy() // not in a room yet: nothing to authenticate against
  const timer = setTimeout(() => conn.destroy(), AUTH_TIMEOUT)

  conn.write(JSON.stringify({ auth: b4a.toString(proof(conn.handshakeHash, conn.isInitiator), 'hex') }) + '\n')

  onLines(conn, (msg) => {
    if (authed) return emit({ type: 'message', from: id, data: msg.data })
    const expected = proof(conn.handshakeHash, !conn.isInitiator)
    const got = typeof msg.auth === 'string' && /^[0-9a-f]{64}$/.test(msg.auth) ? b4a.from(msg.auth, 'hex') : null
    if (!got || !sodium.sodium_memcmp(got, expected)) return conn.destroy()
    authed = true
    clearTimeout(timer)
    const known = peers.has(id) // reconnect while the old connection is still open
    peers.set(id, conn)
    if (!known) emit({ type: 'peer', id })
  })

  conn.on('close', () => {
    clearTimeout(timer)
    if (!authed || peers.get(id) !== conn) return // never admitted, or replaced by a newer connection
    peers.delete(id)
    emit({ type: 'peer-left', id })
  })
})

async function join (secretHex) {
  if (discovery) throw new Error('already in a room')
  if (!/^[0-9a-f]{64}$/i.test(secretHex)) throw new Error('secret must be 64 hex chars')
  roomSecret = b4a.from(secretHex, 'hex')
  const topic = crypto.discoveryKey(roomSecret) // hashed, so DHT nodes never see the secret
  // shortcut: mesh (server+client), not the host star from idea.md §8; switch in Phase 1
  try {
    discovery = swarm.join(topic, { server: true, client: true })
    await discovery.flushed()
  } catch (err) {
    // leave no half-joined state, so the app can retry
    await swarm.leave(topic).catch(() => {})
    discovery = null
    roomSecret = null
    throw err
  }
  emit({ type: 'joined', secret: secretHex, topic: b4a.toString(topic, 'hex') })
}

async function handle (msg) {
  switch (msg.type) {
    case 'create': return join(b4a.toString(crypto.randomBytes(32), 'hex'))
    case 'join': return join(String(msg.secret))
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
