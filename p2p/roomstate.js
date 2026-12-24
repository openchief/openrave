// Room ledger (idea.md §6.6): a hash chain of ops signed by Ed25519 room keys. Replaying it from the first op gives
// the room's state: host, options, members in join order, banned keys, closed. Only the host may sign ops, except
// 'succeed', where a member takes over from a host that is gone. Pure functions: no network, no clocks.
//
// ops: create {opts}  add {key, via}  kick {key}  handover {key}  succeed {proof}  here (host proves it's still
//      around)  invite {key}  close
// succeed's proof, like a Raft election: {attempt, roster, votes}, where roster is the old host's last signed list of
// the members linked to it and votes are signed by a majority of them (counted per member the host let in, so keys a
// member brought in don't add votes), each saying it lost the host; or {fallback: true} after a long time with no
// host and no majority, which members accept only on their own clock (index.js).
// add's via is the member who let the key in (invite 'all'), null when the host did. Each member the host let in can
// bring in at most MAX_BROUGHT, counting everyone those bring in; a kick removes the member and all they brought in.
// invite's key is the invite code's topic (invite.js), or null once invitations are closed.

const sodium = require('sodium-universal')
const b4a = require('b4a')

const NS = b4a.from('openrave/room-state/v3') // v3: takeovers carry proof (v2: via, invite, kicks with invitees)
const ROSTER_NS = b4a.from('openrave/roster/v1')
const VOTE_NS = b4a.from('openrave/vote/v1')
const HEX64 = /^[0-9a-f]{64}$/
const HEX128 = /^[0-9a-f]{128}$/
const MAX_OPS = 256 // a whole chain stays well under one 256 KiB line
// Members are capped well below MAX_OPS, so adds alone (which anyone holding the secret can cause in an invite-'all'
// room) can never use up the entries that removal, hand-over, takeover and closing need.
const MAX_MEMBERS = 64
// So one member holding the secret can't fill the room with keys of their own (idea.md §6.6).
const MAX_BROUGHT = 8
const INVITE = ['all', 'host']
const MEDIA = ['host', 'all', 'free'] // free: everyone plays at their own pace (idea.md §8)

const hex = (buf) => b4a.toString(buf, 'hex')

// A takeover's proof in a fixed shape and field order, so it hashes the same everywhere; anything else is kept as
// is, for apply to refuse.
function proofOf (p) {
  if (p === null || typeof p !== 'object') return p ?? null
  if (p.fallback === true) return { fallback: true }
  const r = p.roster && typeof p.roster === 'object' ? { seq: p.roster.seq, members: p.roster.members, sig: p.roster.sig } : p.roster
  const votes = Array.isArray(p.votes) ? p.votes.map((v) => (v && typeof v === 'object' ? { by: v.by, sig: v.sig } : v)) : p.votes
  return { attempt: p.attempt, roster: r, votes }
}

// Fixed field order, so the signer and every checker hash the same bytes.
function encode (e) {
  return b4a.from(JSON.stringify({ v: 3, room: e.room, i: e.i, prev: e.prev, by: e.by, op: e.op, key: e.key, via: e.via, proof: proofOf(e.proof), opts: e.opts && { invite: e.opts.invite, media: e.opts.media } }))
}

// What the host signs: who is linked to it now (seq: its clock, newer is larger). And what a member signs to vote.
const rosterBytes = (room, host, seq, members) => b4a.concat([ROSTER_NS, b4a.from(JSON.stringify({ room, host, seq, members }))])
const voteBytes = (room, host, i, attempt, candidate) => b4a.concat([VOTE_NS, b4a.from(JSON.stringify({ room, host, i, attempt, candidate }))])
const signed = (bytes, keyPair) => {
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, bytes, keyPair.secretKey)
  return hex(sig)
}
const verify = (sig, bytes, key) => typeof sig === 'string' && HEX128.test(sig) && sodium.crypto_sign_verify_detached(b4a.from(sig, 'hex'), bytes, b4a.from(key, 'hex'))

function signRoster (s, keyPair, seq, members) {
  return { seq, members, sig: signed(rosterBytes(s.room, s.host, seq, members), keyPair) }
}
const signVote = (s, keyPair, i, attempt, candidate) => signed(voteBytes(s.room, s.host, i, attempt, candidate), keyPair)

// A roster the host of state s signed, listing only its members (never itself).
function validRoster (s, r) {
  if (!r || typeof r !== 'object' || !Number.isSafeInteger(r.seq) || r.seq < 0 || !Array.isArray(r.members)) return false
  if (r.members.length > MAX_MEMBERS || new Set(r.members).size !== r.members.length) return false
  if (!r.members.every((k) => typeof k === 'string' && HEX64.test(k) && k !== s.host && s.members.includes(k))) return false
  return verify(r.sig, rosterBytes(s.room, s.host, r.seq, r.members), s.host)
}

// Votes count once per member the host let in, with everyone that member brought in: their keys add no votes.
const groups = (s, keys) => new Set(keys.map((k) => root(s, k)))
const needed = (s, roster) => Math.floor(groups(s, roster.members).size / 2) + 1

function digest (e) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([encode(e), b4a.from(e.sig, 'hex')]))
  return hex(out)
}

function sign (fields, keyPair) {
  const e = { key: null, via: null, proof: null, opts: null, ...fields, by: hex(keyPair.publicKey) }
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, b4a.concat([NS, encode(e)]), keyPair.secretKey)
  return { ...e, sig: hex(sig) }
}

// The member the host let in that k descends from (itself if the host let it in).
function root (s, k) {
  while (s.via[k]) k = s.via[k]
  return k
}

// How many members the root r has brought in, directly or through those it brought in.
const brought = (s, r) => s.members.filter((k) => k !== r && root(s, k) === r).length

// The state after entry e, given the state before it (null for the first entry), or null if e is not allowed there.
function apply (s, e, i, prev) {
  // Strings only: a regex test coerces its argument, so ['<hex>'] would pass and then break the crypto calls.
  const hexOf = (re, v) => typeof v === 'string' && re.test(v)
  if (!e || typeof e !== 'object' || e.i !== i || typeof e.op !== 'string' || typeof e.prev !== 'string') return null
  if (!hexOf(HEX64, e.room) || !hexOf(HEX64, e.by) || !hexOf(HEX128, e.sig)) return null
  if (e.key !== null && !hexOf(HEX64, e.key)) return null
  if (e.via !== null && (!hexOf(HEX64, e.via) || e.op !== 'add')) return null
  if (e.proof !== null && e.op !== 'succeed') return null
  if (e.opts !== null && (typeof e.opts !== 'object' || Array.isArray(e.opts))) return null
  if (e.prev !== (prev ? digest(prev) : '')) return null
  if (!sodium.crypto_sign_verify_detached(b4a.from(e.sig, 'hex'), b4a.concat([NS, encode(e)]), b4a.from(e.by, 'hex'))) return null

  if (i === 0) {
    const o = e.opts
    if (e.op !== 'create' || e.key !== null || !o || !INVITE.includes(o.invite) || !MEDIA.includes(o.media)) return null
    return { room: e.room, opts: { invite: o.invite, media: o.media }, host: e.by, members: [e.by], banned: [], via: {}, invites: 'first', closed: false }
  }
  if (s.closed || e.room !== s.room || e.opts !== null) return null
  const byHost = e.by === s.host
  const member = e.key !== null && s.members.includes(e.key) && e.key !== s.host
  switch (e.op) {
    case 'add':
      if (!byHost || e.key === null || s.members.includes(e.key) || s.banned.includes(e.key)) return null
      if (s.members.length >= MAX_MEMBERS) return null
      if (e.via === null) return { ...s, members: [...s.members, e.key] }
      if (s.opts.invite !== 'all' || !s.members.includes(e.via) || brought(s, root(s, e.via)) >= MAX_BROUGHT) return null
      return { ...s, members: [...s.members, e.key], via: { ...s.via, [e.key]: e.via } }
    case 'kick': { // with everyone they brought in, so a kick can't be undone by keys they made (never the host)
      if (!byHost || !member) return null
      const out = s.members.filter((k) => k !== s.host && (k === e.key || descends(s, k, e.key)))
      return { ...s, members: s.members.filter((k) => !out.includes(k)), banned: [...s.banned, ...out] }
    }
    case 'invite':
      return byHost ? { ...s, invites: e.key === null ? 'closed' : e.key } : null
    case 'handover':
      if (!byHost || !member) return null
      return { ...s, host: e.key }
    case 'succeed': // the old host moves to the end of the list: back as an ordinary member if it returns
      if (byHost || e.key !== null || !s.members.includes(e.by) || !(fallback(e) || elected(s, e, i))) return null
      return { ...s, host: e.by, members: [...s.members.filter((k) => k !== s.host), s.host] }
    case 'here':
      return byHost && e.key === null ? s : null
    case 'close':
      return byHost && e.key === null ? { ...s, closed: true } : null
    default:
      return null
  }
}

const fallback = (e) => e.proof !== null && typeof e.proof === 'object' && e.proof.fallback === true

// Takeover entry e, at index i, carries votes from a majority of the old host's roster, each for e's author.
function elected (s, e, i) {
  const p = e.proof
  if (!p || typeof p !== 'object' || !Number.isSafeInteger(p.attempt) || p.attempt < 0 || !validRoster(s, p.roster)) return false
  if (!p.roster.members.includes(e.by) || !Array.isArray(p.votes) || p.votes.length > MAX_MEMBERS) return false
  const voters = new Set()
  for (const v of p.votes) {
    if (!v || typeof v !== 'object' || !p.roster.members.includes(v.by) || voters.has(v.by)) return false
    if (!verify(v.sig, voteBytes(s.room, s.host, i, p.attempt, e.by), v.by)) return false
    voters.add(v.by)
  }
  return groups(s, [...voters]).size >= needed(s, p.roster)
}

function descends (s, k, from) {
  for (let v = s.via[k]; v; v = s.via[v]) if (v === from) return true
  return false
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
// The last few entries are kept for removing someone, a new host and ending the room, so a room that filled up with
// joins and answered takeovers can still be run.
const KEPT_FOR = ['kick', 'close', 'handover', 'succeed']
const KEPT = 16

function append (chain, keyPair, op, key = null, via = null, proof = null) {
  if (chain.length >= MAX_OPS - (KEPT_FOR.includes(op) ? 0 : KEPT)) throw new Error('the room is full')
  const last = chain[chain.length - 1]
  const next = [...chain, sign({ room: last.room, i: chain.length, prev: digest(last), op, key, via, proof: proofOf(proof) }, keyPair)]
  const states = replay(next)
  if (!states) throw new Error(op + ' is not allowed')
  return { chain: next, state: states[states.length - 1] }
}

// Only the signed fields, so nothing unsigned rides along when we pass a peer's chain on.
const clean = (chain) => chain.map((e) => ({
  room: e.room, i: e.i, prev: e.prev, by: e.by, op: e.op, key: e.key, via: e.via ?? null, proof: proofOf(e.proof), opts: e.opts && { invite: e.opts.invite, media: e.opts.media }, sig: e.sig
}))

// Compares a peer's chain with ours. Returns null if theirs is invalid or for another room; otherwise
// { wins, d, chain, states }: d is where the chains first differ, wins says whether to take theirs, and chain
// (cleaned) and states are theirs.
// Fork rule, at the first difference d (both entries are valid there; only the host's ops and takeovers can be):
// - two entries by the host of that moment: the host equivocated. Keep ours (the one seen first), so a key that once
//   held the role can't rewrite the room from that point; `equivocation` names the key.
// - otherwise by strength: an elected takeover (a majority of the roster lost the host, like a new Raft term) beats
//   the host's entry, which beats a fallback takeover (one member's word that the host is gone). Building on a weaker
//   entry doesn't change that, or any member could take the role from a host that is still there.
// - two elected takeovers: the later attempt, then the member earlier in the list, then the lower signature; two
//   fallbacks: the member earlier in the list, then the lower signature.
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
  const a = mine[d]
  const b = theirs[d]
  const byHost = (e) => e.by === before.host
  if (byHost(a) && byHost(b)) return { wins: false, d, chain: theirs, states, equivocation: a.by }
  const strength = (e) => byHost(e) ? 1 : fallback(e) ? 0 : 2
  if (strength(a) !== strength(b)) return { wins: strength(b) > strength(a), d, chain: theirs, states }
  if (strength(a) === 2 && a.proof.attempt !== b.proof.attempt) return { wins: b.proof.attempt > a.proof.attempt, d, chain: theirs, states }
  const ia = before.members.indexOf(a.by)
  const ib = before.members.indexOf(b.by)
  return { wins: ib < ia || (ib === ia && b.sig < a.sig), d, chain: theirs, states }
}

module.exports = {
  create, append, replay, choose, root, brought, validRoster, signRoster, signVote, voteBytes, needed, groups, fallback,
  MAX_MEMBERS, MAX_BROUGHT
}
