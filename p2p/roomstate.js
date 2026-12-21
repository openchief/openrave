// Room ledger (idea.md §6.6): a hash chain of ops signed by Ed25519 room keys. Replaying it from the first op gives
// the room's state: host, options, members in join order, banned keys, closed. Only the host may sign ops, except
// 'succeed', where a member takes over from a host that is gone. Pure functions: no network, no clocks.
//
// ops: create {opts}  add {key}  kick {key}  handover {key}  succeed  here (host proves it's still around)  close

const sodium = require('sodium-universal')
const b4a = require('b4a')

const NS = b4a.from('openrave/room-state/v1')
const HEX64 = /^[0-9a-f]{64}$/
const HEX128 = /^[0-9a-f]{128}$/
const MAX_OPS = 256 // a whole chain stays well under one 256 KiB line
const INVITE = ['all', 'host']
const MEDIA = ['host', 'all']

const hex = (buf) => b4a.toString(buf, 'hex')

// Fixed field order, so the signer and every checker hash the same bytes.
function encode (e) {
  return b4a.from(JSON.stringify({ v: 1, room: e.room, i: e.i, prev: e.prev, by: e.by, op: e.op, key: e.key, opts: e.opts && { invite: e.opts.invite, media: e.opts.media } }))
}

function digest (e) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([encode(e), b4a.from(e.sig, 'hex')]))
  return hex(out)
}

function sign (fields, keyPair) {
  const e = { key: null, opts: null, ...fields, by: hex(keyPair.publicKey) }
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, b4a.concat([NS, encode(e)]), keyPair.secretKey)
  return { ...e, sig: hex(sig) }
}

// The state after entry e, given the state before it (null for the first entry), or null if e is not allowed there.
function apply (s, e, i, prev) {
  if (!e || typeof e !== 'object' || e.i !== i || !HEX64.test(e.room) || !HEX64.test(e.by) || !HEX128.test(e.sig)) return null
  if (e.key !== null && !HEX64.test(e.key)) return null
  if (e.prev !== (prev ? digest(prev) : '')) return null
  if (!sodium.crypto_sign_verify_detached(b4a.from(e.sig, 'hex'), b4a.concat([NS, encode(e)]), b4a.from(e.by, 'hex'))) return null

  if (i === 0) {
    const o = e.opts
    if (e.op !== 'create' || e.key !== null || !o || !INVITE.includes(o.invite) || !MEDIA.includes(o.media)) return null
    return { room: e.room, opts: { invite: o.invite, media: o.media }, host: e.by, members: [e.by], banned: [], closed: false }
  }
  if (s.closed || e.room !== s.room || e.opts !== null) return null
  const byHost = e.by === s.host
  const member = e.key !== null && s.members.includes(e.key) && e.key !== s.host
  switch (e.op) {
    case 'add':
      if (!byHost || e.key === null || s.members.includes(e.key) || s.banned.includes(e.key)) return null
      return { ...s, members: [...s.members, e.key] }
    case 'kick':
      if (!byHost || !member) return null
      return { ...s, members: s.members.filter((k) => k !== e.key), banned: [...s.banned, e.key] }
    case 'handover':
      if (!byHost || !member) return null
      return { ...s, host: e.key }
    case 'succeed': // the old host moves to the end of the list: back as an ordinary member if it returns
      if (byHost || e.key !== null || !s.members.includes(e.by)) return null
      return { ...s, host: e.by, members: [...s.members.filter((k) => k !== s.host), s.host] }
    case 'here':
      return byHost && e.key === null ? s : null
    case 'close':
      return byHost && e.key === null ? { ...s, closed: true } : null
    default:
      return null
  }
}

// States after each entry, or null if any entry is invalid.
function replay (chain) {
  if (!Array.isArray(chain) || chain.length === 0 || chain.length > MAX_OPS) return null
  const states = []
  for (let i = 0; i < chain.length; i++) {
    const s = apply(i ? states[i - 1] : null, chain[i], i, i ? chain[i - 1] : null)
    if (!s) return null
    states.push(s)
  }
  return states
}

function create (keyPair, opts) {
  const room = b4a.alloc(32)
  sodium.randombytes_buf(room)
  const chain = [sign({ room: hex(room), i: 0, prev: '', op: 'create', opts: { invite: opts.invite, media: opts.media } }, keyPair)]
  if (!replay(chain)) throw new Error('bad room options')
  return chain
}

// Signs the next op: returns { chain, state }, or throws if the op isn't allowed (e.g. we aren't the host).
function append (chain, keyPair, op, key = null) {
  if (chain.length >= MAX_OPS) throw new Error('the room is full')
  const last = chain[chain.length - 1]
  const next = [...chain, sign({ room: last.room, i: chain.length, prev: digest(last), op, key }, keyPair)]
  const states = replay(next)
  if (!states) throw new Error(op + ' is not allowed')
  return { chain: next, state: states[states.length - 1] }
}

// Only the signed fields, so nothing unsigned rides along when we pass a peer's chain on.
const clean = (chain) => chain.map((e) => ({
  room: e.room, i: e.i, prev: e.prev, by: e.by, op: e.op, key: e.key, opts: e.opts && { invite: e.opts.invite, media: e.opts.media }, sig: e.sig
}))

// Compares a peer's chain with ours. Returns null if theirs is invalid or for another room; otherwise
// { wins, d, chain, states }: d is where the chains first differ, wins says whether to take theirs, and chain
// (cleaned) and states are theirs.
// Fork rule: at the first difference, an op by the host of that moment beats a takeover; between two takeovers,
// the member earlier in the list wins; anything else is settled by the lower signature.
function choose (mine, theirs) {
  const states = replay(theirs)
  if (!states) return null
  theirs = clean(theirs)
  if (mine.length && mine[0].sig !== theirs[0].sig) return null
  let d = 0
  while (d < mine.length && d < theirs.length && mine[d].sig === theirs[d].sig) d++
  if (d === theirs.length) return { wins: false, d, chain: theirs, states }
  if (d === mine.length) return { wins: true, d, chain: theirs, states }
  const before = states[d - 1]
  const rank = (e) => e.by === before.host ? -1 : before.members.indexOf(e.by)
  const a = rank(mine[d])
  const b = rank(theirs[d])
  return { wins: b < a || (b === a && theirs[d].sig < mine[d].sig), d, chain: theirs, states }
}

module.exports = { create, append, replay, choose }
