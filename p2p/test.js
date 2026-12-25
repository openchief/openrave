// Checks the room ledger offline, then spawns sidecars and runs over the real DHT: create, join by code, shared
// approval, deny, chat, leave; then host control: host-only invites, kick, rejoin, hand-over, succession, end; then
// room limits (shares, tickets, unproven links, invite codes); then playback state, clock offset, control requests
// and ready. --rollback runs, on its own, a member moving back from a takeover that lost (about 2 min, so not in
// the full run).
const { spawn } = require('bare-subprocess')
const b4a = require('b4a')
const crypto = require('hypercore-crypto')
const Hyperswarm = require('hyperswarm')
const process = require('process')
const invite = require('./invite.js')
const roomstate = require('./roomstate.js')
const sodium = require('sodium-universal')

// seed: the identity the app would read from node_priv_key.json; the same seed rejoins as the same member.
function sidecar (name, seed = b4a.toString(crypto.randomBytes(32), 'hex')) {
  const child = spawn(process.execPath, [require.resolve('./index.js')], { stdio: ['pipe', 'pipe', 'inherit'] })
  child.stdin.write(JSON.stringify({ type: 'identity', seed }) + '\n')
  const waiters = []
  const events = []
  let buf = ''
  child.stdout.on('data', (chunk) => {
    buf += b4a.toString(chunk)
    let i
    while ((i = buf.indexOf('\n')) !== -1) {
      const msg = JSON.parse(buf.slice(0, i))
      buf = buf.slice(i + 1)
      console.log(name, '<-', JSON.stringify(msg))
      events.push(msg)
      for (const w of waiters.slice()) if (w.type === msg.type) { waiters.splice(waiters.indexOf(w), 1); w.resolve(msg) }
    }
  })
  return {
    send: (msg) => child.stdin.write(JSON.stringify(msg) + '\n'),
    raw: (buf) => child.stdin.write(buf),
    next: (type) => new Promise((resolve) => waiters.push({ type, resolve })),
    kill: () => child.kill(),
    events,
    seed
  }
}

const timer = setTimeout(() => { console.error('FAIL: timed out'); process.exit(1) }, 600000) // the whole run over the real DHT takes about 8 min
const assert = (ok, what) => { if (!ok) throw new Error(what) }
const throws = (fn) => { try { fn(); return false } catch { return true } }
const count = (side, type) => side.events.filter((m) => m.type === type).length
const until = async (side, type, ok) => { for (;;) { const m = await side.next(type); if (ok(m)) return m } }
// JSON lines from a raw Hyperswarm link (a hand-made peer).
const lines = (conn, cb) => {
  let buf = ''
  conn.on('data', (chunk) => {
    buf += b4a.toString(chunk)
    let i
    while ((i = buf.indexOf('\n')) !== -1) { const m = JSON.parse(buf.slice(0, i)); buf = buf.slice(i + 1); cb(m) }
  })
}
// A keyed hash bound to a link, as index.js proves the room secret (AUTH_NS) or the invite code (KNOCK_NS) with it.
const AUTH_NS = b4a.from('openrave/room-auth/v1')
const KNOCK_NS = b4a.from('openrave/invite-knock/v1')
const mac = (ns, conn, key) => {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.concat([ns, conn.handshakeHash, b4a.from([conn.isInitiator ? 1 : 0])]), key)
  return b4a.toString(out, 'hex')
}

// Room ledger: only the host signs, options are fixed, and forks resolve the same way on every side.
function ledger () {
  const [kH, kA, kB] = [crypto.keyPair(), crypto.keyPair(), crypto.keyPair()]
  const hx = (k) => b4a.toString(k.publicKey, 'hex')
  let c = roomstate.create(kH, { invite: 'host', media: 'host' })
  c = roomstate.append(c, kH, 'add', hx(kA)).chain
  c = roomstate.append(c, kH, 'add', hx(kB)).chain
  assert(throws(() => roomstate.append(c, kA, 'add', hx(crypto.keyPair()))), 'a member signed an add')
  assert(throws(() => roomstate.append(c, kH, 'kick', hx(kH))), 'the host kicked itself')
  assert(throws(() => roomstate.append(c, kA, 'kick', hx(kB))), 'a member kicked someone')
  const forged = c.map((e) => ({ ...e }))
  forged[1].key = hx(crypto.keyPair())
  assert(roomstate.replay(forged) === null, 'a changed entry still verified')
  const reopened = c.map((e) => ({ ...e, opts: e.opts && { ...e.opts, invite: 'all' } }))
  assert(roomstate.replay(reopened) === null, 'options changed after signing')
  // A takeover needs proof: votes from a majority of the host's roster, or the fallback flag.
  assert(throws(() => roomstate.append(c, kA, 'succeed')), 'a takeover without proof')
  // Two members fall back at once: the one earlier in the list wins, whichever side compares.
  const fb = { fallback: true }
  const byA = roomstate.append(c, kA, 'succeed', null, null, fb).chain
  const byB = roomstate.append(c, kB, 'succeed', null, null, fb).chain
  assert(roomstate.choose(byB, byA).wins && !roomstate.choose(byA, byB).wins, 'succession fork')
  // The host, still around, beats a takeover; a returning old host is at the end of the list.
  const here = roomstate.append(c, kH, 'here').chain
  assert(roomstate.choose(byA, here).wins && !roomstate.choose(here, byA).wins, 'host loses to a takeover')
  const afterA = roomstate.replay(byA).at(-1)
  assert(afterA.host === hx(kA) && afterA.members.at(-1) === hx(kH), 'old host not moved to the end')
  const closed = roomstate.append(c, kH, 'close').chain
  assert(throws(() => roomstate.append(closed, kH, 'add', hx(crypto.keyPair()))), 'an op after close')
  assert(roomstate.choose(c, roomstate.create(kH, { invite: 'all', media: 'host' })) === null, 'another room mixed in')

  // Wrong types are refused, not thrown on: an array passes a regex test but breaks the signature check.
  assert(roomstate.replay([{ ...c[0], sig: [c[0].sig] }]) === null, 'array signature accepted or thrown')
  assert(roomstate.replay([{ ...c[0], by: [c[0].by] }]) === null, 'array key accepted or thrown')

  // The host signing two versions of one entry (e.g. un-doing a hand-over): whichever was seen first stays.
  const handed = roomstate.append(c, kH, 'handover', hx(kA)).chain
  const undone = roomstate.append(c, kH, 'add', hx(crypto.keyPair())).chain
  const eq = roomstate.choose(handed, undone)
  assert(!eq.wins && eq.equivocation === hx(kH) && !roomstate.choose(undone, handed).wins, 'host equivocation')

  // The old host's answer beats a takeover only while nothing is built on it yet.
  const builtOn = roomstate.append(byA, kA, 'here').chain
  // Building on a takeover doesn't help a member take the role from a host that is still there to answer.
  assert(roomstate.choose(builtOn, here).wins && !roomstate.choose(here, builtOn).wins, 'a built-on takeover beat the host')
  const hostKick = roomstate.append(c, kH, 'kick', hx(kA)).chain
  assert(roomstate.choose(builtOn, hostKick).wins, "a built-on takeover beat the host's kick")

  // Elections: votes from a majority of the host's signed roster, counted per member the host let in.
  const s = roomstate.replay(c).at(-1)
  const roster = roomstate.signRoster(s, kH, 1, [hx(kA), hx(kB)])
  const ballot = (k, candidate, attempt = 0) => ({ by: hx(k), sig: roomstate.signVote(s, k, c.length, attempt, hx(candidate)) })
  const elect = (votes, attempt = 0) => roomstate.append(c, kA, 'succeed', null, null, { attempt, roster, votes }).chain
  assert(throws(() => elect([ballot(kA, kA)])), 'one vote of two elected')
  const elected = elect([ballot(kA, kA), ballot(kB, kA)])
  assert(roomstate.replay(elected).at(-1).host === hx(kA), 'a majority did not elect')
  assert(throws(() => elect([ballot(kA, kA), ballot(kB, kB)])), 'a vote for someone else counted')
  assert(throws(() => elect([ballot(kA, kA), ballot(kB, kA, 1)])), 'a vote from another attempt counted')
  const notHost = roomstate.signRoster(s, kA, 1, [hx(kA), hx(kB)]) // signed by a member
  assert(throws(() => roomstate.append(c, kA, 'succeed', null, null, { attempt: 0, roster: notHost, votes: [ballot(kA, kA), ballot(kB, kA)] })), 'a roster the host never signed')
  // An election beats the host's entry (a majority lost it) and any fallback; the host beats a fallback.
  assert(roomstate.choose(here, elected).wins && !roomstate.choose(elected, here).wins, 'the host beat an election')
  assert(roomstate.choose(byA, elected).wins && roomstate.choose(byB, elected).wins, 'a fallback beat an election')
  // Keys a member brought in add no votes: A and A2 count once, so they're not a majority of {A, A2, B}.
  let open = roomstate.create(kH, { invite: 'all', media: 'host' })
  const kA2 = crypto.keyPair()
  open = roomstate.append(open, kH, 'add', hx(kA)).chain
  open = roomstate.append(open, kH, 'add', hx(kB)).chain
  open = roomstate.append(open, kH, 'add', hx(kA2), hx(kA)).chain
  const so = roomstate.replay(open).at(-1)
  const ro = roomstate.signRoster(so, kH, 1, [hx(kA), hx(kA2), hx(kB)])
  const v = (k) => ({ by: hx(k), sig: roomstate.signVote(so, k, open.length, 0, hx(kA)) })
  assert(throws(() => roomstate.append(open, kA, 'succeed', null, null, { attempt: 0, roster: ro, votes: [v(kA), v(kA2)] })), "a member's own keys made a majority")
  assert(!throws(() => roomstate.append(open, kA, 'succeed', null, null, { attempt: 0, roster: ro, votes: [v(kA), v(kB)] })), 'two of two groups did not elect')

  // Members are capped, so adds can't use up the entries removal and closing need.
  let full = roomstate.create(kH, { invite: 'all', media: 'host' })
  for (let i = 1; i < roomstate.MAX_MEMBERS; i++) full = roomstate.append(full, kH, 'add', hx(crypto.keyPair())).chain
  assert(throws(() => roomstate.append(full, kH, 'add', hx(crypto.keyPair()))), 'member cap not enforced')
  assert(!throws(() => roomstate.append(full, kH, 'close')), 'a full member list blocked closing')

  // Who brought in whom (invite 'all'): each member the host let in brings in at most MAX_BROUGHT, counting everyone
  // those bring in, and a kick takes the member with all of them, in one entry.
  let all = roomstate.create(kH, { invite: 'all', media: 'host' })
  all = roomstate.append(all, kH, 'add', hx(kA)).chain
  let last = hx(kA)
  for (let i = 0; i < roomstate.MAX_BROUGHT; i++) { // a chain of invitees: each brings in the next
    const k = hx(crypto.keyPair())
    all = roomstate.append(all, kH, 'add', k, i % 2 ? last : hx(kA)).chain
    last = k
  }
  assert(throws(() => roomstate.append(all, kH, 'add', hx(crypto.keyPair()), last)), 'share not counted through invitees')
  assert(!throws(() => roomstate.append(all, kH, 'add', hx(kB))), 'the host could not add someone itself')
  assert(throws(() => roomstate.append(all, kH, 'add', hx(kB), hx(crypto.keyPair()))), 'brought in by a non-member')
  assert(throws(() => roomstate.append(c, kH, 'add', hx(crypto.keyPair()), hx(kA))), 'brought in by a member of a host-only room')
  assert(throws(() => roomstate.append(all, kH, 'kick', hx(kA), hx(kA))), 'via on a kick')
  const out = roomstate.append(all, kH, 'kick', hx(kA)).state
  assert(out.members.length === 1 && out.members[0] === hx(kH) && out.banned.length === roomstate.MAX_BROUGHT + 1, 'kick left invitees behind')
  // Invitations: only the host moves or closes them.
  const moved = roomstate.append(c, kH, 'invite', hx(kB)).state
  assert(moved.invites === hx(kB) && roomstate.replay(c).at(-1).invites === 'first', 'invite topic not set')
  assert(roomstate.append(c, kH, 'invite', null).state.invites === 'closed', 'invitations not closed')
  assert(throws(() => roomstate.append(c, kA, 'invite', null)), 'a member closed invitations')
  // A room whose state filled up (answered takeovers, joins) can still remove someone and end.
  let filled = c
  while (!throws(() => { filled = roomstate.append(filled, kH, 'here').chain }));
  assert(filled.length < 256 && !throws(() => roomstate.append(filled, kH, 'kick', hx(kA))) && !throws(() => roomstate.append(filled, kH, 'close')), 'a full room could not kick or end')
  console.log('ledger checks pass')
}

// Host control over the DHT (idea.md §6.6).
async function hostControl () {
  const h = sidecar('h')
  const a = sidecar('a')
  const b = sidecar('b')
  const c = sidecar('c')
  h.send({ type: 'create', name: 'Host', invite: 'host', media: 'host' })
  const [made, room] = await Promise.all([h.next('created'), h.next('room')])
  assert(room.host === room.me && room.invite === 'host' && room.media === 'host', 'host room state')
  const hostId = room.me

  const admit = async (guest, name) => {
    guest.send({ type: 'join', code: made.code, name })
    const req = await h.next('join-request')
    const done = guest.next('joined')
    h.send({ type: 'approve', id: req.id, allow: true })
    await done
    return req.id
  }
  const aId = await admit(a, 'A')
  const bId = await admit(b, 'B')
  await admit(c, 'C')
  assert(count(a, 'join-request') === 0 && count(b, 'join-request') === 0, 'a member was asked in a host-only room')
  console.log('only the host was asked')

  // Kick A: A is told, the others drop it, and the room moves to a new secret but keeps working.
  const kicked = Promise.all([a.next('closed'), b.next('peer-left'), c.next('peer-left')])
  h.send({ type: 'kick', id: aId })
  const [aClosed, bSaw, cSaw] = await kicked
  assert(aClosed.reason === 'kicked' && bSaw.id === aId && cSaw.id === aId, 'kick not applied everywhere')
  a.kill()
  const heard = b.next('message')
  h.send({ type: 'send', data: { type: 'chat', text: 'still here' } })
  assert((await heard).data.text === 'still here', 'room broke after a kick')
  console.log('kick works')

  // B leaves and comes back with the same identity: same key, in without anyone clicking Allow.
  const bGone = h.next('peer-left')
  b.send({ type: 'leave' })
  await bGone
  h.send({ type: 'handover', id: bId }) // B is a member but gone: a host nobody can reach is refused
  assert((await h.next('error')).message.includes('not connected'), 'handed over to someone offline')
  const asked = count(h, 'join-request')
  const b2 = sidecar('b2', b.seed)
  b2.send({ type: 'join', code: made.code, name: 'B' })
  const [, b2room] = await Promise.all([b2.next('joined'), b2.next('room')])
  assert(b2room.me === bId, 'the same seed and code gave a different key')
  assert(count(h, 'join-request') === asked, 'a returning member had to ask again')
  console.log('a known member got back in by themselves')

  // Hand-over to B, then B leaves: the next in line (the old host) takes over, and C accepts it.
  const handed = Promise.all([h.next('room'), b2.next('room'), c.next('room')])
  h.send({ type: 'handover', id: bId })
  for (const m of await handed) assert(m.host === bId, 'hand-over not seen everywhere')
  const took = Promise.all([h.next('room'), c.next('room')])
  b2.send({ type: 'leave' })
  for (const m of await took) assert(m.host === hostId, 'the next in line did not take over')
  console.log('hand-over and succession work')

  // B was host and was taken over from; it comes back with the same identity: it gets in as a member.
  const b3 = sidecar('b3', b.seed)
  b3.send({ type: 'join', code: made.code, name: 'B' })
  const [, b3room] = await Promise.all([b3.next('joined'), b3.next('room')])
  assert(b3room.host === hostId && b3room.me === bId, 'a taken-over host could not rejoin as a member')
  console.log('a taken-over host rejoined as a member')

  // A rogue member: let in properly, then it sends a tampered room state. The host removes it and says why.
  const rogue = new Hyperswarm()
  const rogueOut = new Promise((resolve) => {
    rogue.on('connection', (conn) => {
      conn.on('error', () => {})
      let buf = ''
      conn.on('data', (chunk) => {
        buf += b4a.toString(chunk)
        let i
        while ((i = buf.indexOf('\n')) !== -1) {
          const msg = JSON.parse(buf.slice(0, i))
          buf = buf.slice(i + 1)
          if (msg.auth && !msg.chain) conn.write(JSON.stringify({ invite: 1, knock: mac(KNOCK_NS, conn, invite.key(made.code)), name: 'Rogue' }) + '\n')
          if (msg.secret) { // we're in: now send a room state shaped to crash the parser (a signature as an array)
            const forged = msg.chain.map((e) => ({ ...e }))
            forged[forged.length - 1].sig = [forged[forged.length - 1].sig]
            conn.write(JSON.stringify({ chain: forged }) + '\n')
          }
        }
      })
      conn.on('close', resolve)
    })
  })
  rogue.join(invite.topic(made.code), { server: false, client: true })
  const rogueReq = await h.next('join-request')
  const reported = h.next('error')
  h.send({ type: 'approve', id: rogueReq.id, allow: true })
  const why = await reported
  assert(why.message.includes('forged room state') && why.message.includes(rogueReq.id.slice(0, 12)), 'rogue not reported: ' + why.message)
  await rogueOut
  await rogue.destroy()
  console.log('a member sending a forged room state was removed')

  // A fake room on the invite topic answers with its own secret. Without the code (it only saw the topic), the guest
  // drops it, even its instant decline, and gets in. With the code, two rooms answered: the guest must refuse.
  // (It answers 3 s late only so the real members' proofs are surely in; the guest waits for them either way.)
  const fakeRoom = async (knowsCode) => {
    const fakeSecret = crypto.randomBytes(32)
    const fake = new Hyperswarm()
    fake.on('connection', (conn) => {
      conn.on('error', () => {})
      const knock = mac(KNOCK_NS, conn, knowsCode ? invite.key(made.code) : invite.topic(made.code))
      conn.write(JSON.stringify({ auth: mac(AUTH_NS, conn, fakeSecret), knock, name: 'Fake' }) + '\n')
      if (!knowsCode) conn.write(JSON.stringify({ denied: 1 }) + '\n')
      conn.once('data', () => setTimeout(() => {
        const fakeChain = roomstate.create(fake.keyPair, { invite: 'all', media: 'host' })
        conn.write(JSON.stringify({ secret: b4a.toString(fakeSecret, 'hex'), chain: fakeChain }) + '\n')
      }, 3000))
    })
    await fake.join(invite.topic(made.code), { server: true, client: false }).flushed()
    return fake
  }
  let fake = await fakeRoom(false)
  const g0 = sidecar('g0')
  g0.send({ type: 'join', code: made.code, name: 'Guest' })
  const g0Req = await h.next('join-request')
  const g0In = Promise.race([g0.next('joined'), g0.next('error')])
  h.send({ type: 'approve', id: g0Req.id, allow: true })
  const g0Got = await g0In
  assert(g0Got.type === 'joined', 'a room without the code blocked the guest: ' + JSON.stringify(g0Got))
  await fake.destroy()
  g0.kill()
  console.log('a fake room that only saw the topic, and its decline, were ignored')
  fake = await fakeRoom(true)
  const g = sidecar('g')
  g.send({ type: 'join', code: made.code, name: 'Guest' })
  const refused = await g.next('error')
  assert(refused.message.includes('two different rooms'), 'guest joined despite a second room: ' + refused.message)
  await fake.destroy()
  g.kill()
  console.log('a guest refused a code answered by two rooms that both know it')

  const ended = c.next('closed')
  h.send({ type: 'end' })
  assert((await ended).reason === 'ended', 'ending the room not seen')
  console.log('end room works')
  h.kill()
  c.kill()
  b3.kill()
}

// Room limits: in an 'all' room the secret alone doesn't let a key in, a member's share is capped, a kick takes the
// member with everyone they brought, unproven links are capped, and the host can change or close the invite code.
async function limits () {
  const TICKET_NS = b4a.from('openrave/ticket/v1')
  const h = sidecar('lh')
  const m = sidecar('lm')
  h.send({ type: 'create', name: 'Host', invite: 'all', media: 'host' })
  const made = await h.next('created')
  m.send({ type: 'join', code: made.code, name: 'M' })
  const mReq = await h.next('join-request')
  const mIn = m.next('joined')
  h.send({ type: 'approve', id: mReq.id, allow: true })
  await mIn

  // A rogue member, let in by the host like anyone else.
  const rogue = new Hyperswarm()
  const rogueId = b4a.toString(rogue.keyPair.publicKey, 'hex')
  const inviteTopic = invite.topic(made.code)
  const got = new Promise((resolve) => rogue.on('connection', (conn) => {
    conn.on('error', () => {})
    conn.write(JSON.stringify({ invite: 1, knock: mac(KNOCK_NS, conn, invite.key(made.code)), name: 'Rogue' }) + '\n')
    lines(conn, (msg) => { if (msg.secret) resolve(msg) })
  }))
  rogue.join(inviteTopic, { server: false, client: true })
  const rogueReq = await h.next('join-request')
  assert(rogueReq.id === rogueId, 'rogue request not seen')
  h.send({ type: 'approve', id: rogueReq.id, allow: true })
  const { secret, chain } = await got
  const roomTopic = crypto.discoveryKey(b4a.from(secret, 'hex'))

  // It hands the secret to keys of its own. Without its ticket none gets in; with one, only MAX_BROUGHT do.
  const sybils = []
  const sybil = (withTicket) => {
    const s = new Hyperswarm()
    const id = b4a.toString(s.keyPair.publicKey, 'hex')
    const sig = b4a.alloc(64)
    sodium.crypto_sign_detached(sig, b4a.concat([TICKET_NS, b4a.from(chain[0].room + id)]), rogue.keyPair.secretKey)
    s.on('connection', (conn) => {
      conn.on('error', () => {})
      conn.write(JSON.stringify({ auth: mac(AUTH_NS, conn, b4a.from(secret, 'hex')), name: 'S', ...(withTicket ? { ticket: { by: rogueId, sig: b4a.toString(sig, 'hex') } } : {}) }) + '\n')
    })
    s.join(roomTopic, { server: false, client: true })
    sybils.push(s)
    return id
  }
  const bare = sybil(false)
  const ticketed = []
  for (let i = 0; i <= roomstate.MAX_BROUGHT; i++) ticketed.push(sybil(true))
  await new Promise((resolve) => setTimeout(resolve, 15000))
  const inAtHost = new Set(h.events.filter((e) => e.type === 'peer').map((e) => e.id))
  assert(!inAtHost.has(bare), 'a key with only the secret got in')
  const n = ticketed.filter((id) => inAtHost.has(id)).length
  assert(n === roomstate.MAX_BROUGHT, 'ticketed keys let in: ' + n)
  console.log('the secret alone lets nobody in; one member brings in at most', roomstate.MAX_BROUGHT)

  // Kick the rogue: its keys go with it, in one entry.
  h.send({ type: 'kick', id: rogueId })
  await new Promise((resolve) => setTimeout(resolve, 3000))
  const left = (side) => new Set(side.events.filter((e) => e.type === 'peer-left').map((e) => e.id))
  const linked = (side) => ticketed.filter((id) => side.events.some((e) => e.type === 'peer' && e.id === id))
  assert(left(h).has(rogueId) && linked(h).every((id) => left(h).has(id)) && linked(m).every((id) => left(m).has(id)), 'kick left keys behind')
  for (const s of sybils) await s.destroy()
  await rogue.destroy()
  console.log('a kick took the member with everyone they brought in')

  // Links that never prove anything: at most MAX_UNPROVEN_PER_HOST from one address at a time.
  const idle = []
  let early = 0 // closed before AUTH_TIMEOUT (10 s) could have closed them: refused at once
  const started = Date.now()
  for (let i = 0; i < 6; i++) {
    const s = new Hyperswarm()
    s.on('connection', (conn) => { conn.on('error', () => {}); conn.on('close', () => { if (Date.now() - started < 8000) early++ }) })
    s.join(inviteTopic, { server: false, client: true })
    idle.push(s)
  }
  await new Promise((resolve) => setTimeout(resolve, 7000))
  for (const s of idle) await s.destroy()
  assert(early >= 2, 'unproven links not capped: ' + early + ' closed early')
  console.log('unproven links are capped')

  // A new invite code reaches the members; a guest gets in with it. Closing invitations clears it everywhere.
  const codes = Promise.all([until(h, 'code', (e) => e.code), until(m, 'code', (e) => e.code)]) // a member sees '' until the code reaches it
  h.send({ type: 'new-code' })
  const [hc, mc] = await codes
  assert(hc.code && hc.code !== made.code && mc.code === hc.code, 'new code not passed on: ' + JSON.stringify([hc, mc]))
  // M declines first: the guest is told and keeps waiting, and the host can still let it in.
  const g = sidecar('lg')
  g.send({ type: 'join', code: hc.code, name: 'G' })
  const [gReq, gReqM] = await Promise.all([h.next('join-request'), m.next('join-request')])
  const told = g.next('notice')
  m.send({ type: 'approve', id: gReqM.id, allow: false })
  assert((await told).message.includes('Others can still let you in'), 'guest not told of one decline')
  const gIn = Promise.race([g.next('joined'), g.next('error')])
  h.send({ type: 'approve', id: gReq.id, allow: true })
  const gGot = await gIn
  assert(gGot.type === 'joined' && gGot.code === hc.code, 'one member declining kept the guest out: ' + JSON.stringify(gGot))
  console.log('one member declining does not keep a guest out')
  const closed = Promise.all([until(m, 'code', (e) => e.code === ''), until(g, 'room', (e) => e.open === false)])
  h.send({ type: 'close-invites' })
  const [mClosed, gRoom] = await closed
  assert(mClosed.code === '' && gRoom.open === false, 'invitations not closed everywhere')
  m.send({ type: 'new-code' })
  assert((await m.next('error')).message.includes('only the host'), 'a member changed the code')
  console.log('the host can change and close the invite code')
  for (const s of [h, m, g]) s.kill()
}

// A member takes the host role while the host is there, and builds on it (it kicks the host) so a fork rule that
// looked only at the tip would let it stand. The other member stays with the host; a second claim, on a link that
// could see the host, gets the claimant removed.
// A host-only room with the given members, each let in by the host. Returns the code, the host's key and theirs.
async function hostRoom (h, members, prefix) {
  h.send({ type: 'create', name: 'Host', invite: 'host', media: 'host' })
  const [made, room] = await Promise.all([h.next('created'), h.next('room')])
  const ids = []
  for (const [i, m] of members.entries()) {
    m.send({ type: 'join', code: made.code, name: prefix + i })
    const req = await h.next('join-request')
    const done = m.next('joined')
    h.send({ type: 'approve', id: req.id, allow: true })
    await done
    ids.push(req.id)
  }
  return { made, hostId: room.me, ids }
}

// A hand-made member the host lets in, linked to the other members: it can sign whatever it likes with its own key.
async function joinRogue (h, others, made) {
  const r = { swarm: new Hyperswarm(), links: [], secret: null, latest: null } // latest: the newest state it was sent
  r.id = b4a.toString(r.swarm.keyPair.publicKey, 'hex')
  let gotSecret
  const inRoom = new Promise((resolve) => { gotSecret = resolve })
  r.swarm.on('connection', (conn) => {
    conn.on('error', () => {})
    r.links.push(conn)
    lines(conn, (msg) => {
      if (msg.chain) r.latest = msg.chain
      if (msg.secret) { r.secret = b4a.from(msg.secret, 'hex'); gotSecret() }
      if (!msg.auth || conn.answered) return
      conn.answered = true // a member's first line: ask to join, or once in, prove the secret
      conn.write(JSON.stringify(r.secret ? { auth: mac(AUTH_NS, conn, r.secret), name: 'Rogue' } : { invite: 1, knock: mac(KNOCK_NS, conn, invite.key(made.code)), name: 'Rogue' }) + '\n')
    })
  })
  r.swarm.join(invite.topic(made.code), { server: false, client: true })
  const req = await h.next('join-request')
  const seen = Promise.all(others.map((o) => until(o, 'peer', (e) => e.id === r.id)))
  h.send({ type: 'approve', id: req.id, allow: true })
  await inRoom
  r.swarm.join(crypto.discoveryKey(r.secret), { server: true, client: true })
  await seen
  // A takeover on its own word (all it can sign alone), built on with `then` entries, sent on every link.
  r.claim = (...then) => {
    let atk = roomstate.append(r.latest, r.swarm.keyPair, 'succeed', null, null, { fallback: true }).chain
    for (const [op, key] of then) atk = roomstate.append(atk, r.swarm.keyPair, op, key).chain
    for (const conn of r.links) conn.write(JSON.stringify({ chain: atk }) + '\n')
  }
  return r
}

const hosts = (side) => side.events.filter((e) => e.type === 'room').map((e) => e.host)

// A member whose link was down through a kick comes back with the old secret's proof: it is sent the room state and
// the kick's signed new secret, not just dropped. A stranger's second line in a frame that closed its link is ignored,
// and one address holds at most two join requests.
async function catchUp () {
  const h = sidecar('ch')
  const m = sidecar('cm')
  const { made, hostId, ids } = await hostRoom(h, [m], 'M')
  const bob = await joinRogue(h, [m], made)
  const { keyPair } = bob.swarm
  const oldSecret = bob.secret
  await bob.swarm.destroy()
  await until(h, 'peer-left', (e) => e.id === bob.id)
  h.send({ type: 'kick', id: ids[0] })
  await until(h, 'peer-left', (e) => e.id === ids[0])
  const back = new Hyperswarm({ keyPair })
  const sent = new Promise((resolve) => back.on('connection', (conn) => {
    conn.on('error', () => {})
    conn.write(JSON.stringify({ auth: mac(AUTH_NS, conn, oldSecret), name: 'Bob' }) + '\n')
    lines(conn, (msg) => { if (msg.rekey) resolve(msg) })
  }))
  back.joinPeer(b4a.from(hostId, 'hex'))
  const got = await sent
  assert(got.rekey.rekey !== b4a.toString(oldSecret, 'hex') && got.chain.at(-1).op === 'kick', 'a member who missed a kick was not caught up')
  await back.destroy()
  console.log('a member who missed a kick is sent the new secret')

  const strangers = []
  const knock = (lines_) => {
    const s = new Hyperswarm()
    s.on('connection', (conn) => {
      conn.on('error', () => {})
      const k = mac(KNOCK_NS, conn, invite.key(made.code))
      conn.write(lines_.map((l) => JSON.stringify(l === 'invite' ? { invite: 1, knock: k, name: 'ghost' } : l) + '\n').join(''))
    })
    s.join(invite.topic(made.code), { server: false, client: true })
    strangers.push(s)
  }
  knock([{ x: 1 }, 'invite']) // the first line closes the link: the second must not count
  await new Promise((resolve) => setTimeout(resolve, 4000))
  assert(count(h, 'join-request') === 2, 'a line after the one that closed the link was handled') // M's and Bob's only
  for (let i = 0; i < 3; i++) { knock(['invite']); await new Promise((resolve) => setTimeout(resolve, 1500)) }
  await new Promise((resolve) => setTimeout(resolve, 3000))
  assert(count(h, 'join-request') === 4, 'one address held more than two requests: ' + (count(h, 'join-request') - 2))
  for (const s of strangers) await s.destroy()
  console.log('lines after a closing one are ignored; one address holds at most two requests')
  h.kill()
  m.kill()
}

// A member takes the host role while the host is there, and builds on it (it kicks the host) so a fork rule that
// looked only at the tip would let it stand. The other member stays with the host; a second claim, on a link that
// could see the host, gets the claimant removed.
async function takeover () {
  const h = sidecar('th')
  const m = sidecar('tm')
  const { made, hostId } = await hostRoom(h, [m], 'M')
  const rogue = await joinRogue(h, [m], made)
  rogue.claim(['kick', hostId])
  await new Promise((resolve) => setTimeout(resolve, 3000))
  assert(hosts(m).every((x) => x === hostId) && hosts(h).every((x) => x === hostId), 'the takeover took: ' + hosts(m))
  console.log('a member claiming the host role while the host is there did not take it')

  const removed = until(h, 'error', (e) => e.message.includes('claimed to be host'))
  const mDropped = until(m, 'peer-left', (e) => e.id === rogue.id)
  rogue.claim(['kick', hostId]) // on the state the host answered with: a link that has synced with the host could see it
  await removed
  await mDropped
  assert(hosts(m).every((x) => x === hostId), 'member followed the claimant')
  console.log('a member that claims again is removed')
  await rogue.swarm.destroy()
  h.kill()
  m.kill()
}

// The host leaves. A rogue last in line claims the role at once, on its own word: nobody takes it, and the members
// elect the first in line with a majority of the host's roster (the rogue never votes for anyone but itself).
async function election () {
  const h = sidecar('eh')
  const m1 = sidecar('e1')
  const m2 = sidecar('e2')
  const { made, hostId, ids } = await hostRoom(h, [m1, m2], 'M')
  const rogue = await joinRogue(h, [m1, m2], made)
  await new Promise((resolve) => setTimeout(resolve, 4000)) // a roster with everyone in it
  const gone = Promise.all([m1, m2].map((m) => until(m, 'peer-left', (e) => e.id === hostId)))
  h.send({ type: 'leave' })
  await gone
  const started = Date.now()
  rogue.claim()
  const won = Promise.all([m1, m2].map((m) => until(m, 'room', (e) => e.host === ids[0])))
  await won
  assert(![...hosts(m1), ...hosts(m2)].includes(rogue.id), 'a member followed the queue-jumper')
  console.log('the queue-jumper got nothing; the first in line was elected in', Math.round((Date.now() - started) / 1000), 's')
  await rogue.swarm.destroy()
  m1.kill()
  m2.kill()
}

// A member follows a takeover on one member's word, and the kick and new secret that came with it. Then the real
// host comes back with an entry of its own, which outranks such a takeover: the member must take the host's version
// and move back to the secret it had, not stay on a topic only the losing side knows. (About 2 minutes: a takeover on
// one member's word only counts after HOSTLESS_ACCEPT without the host.)
async function rollback () {
  const ROOM_KEY_NS = b4a.from('openrave/room-key/v1')
  const REKEY_NS = b4a.from('openrave/rekey/v1')
  const h = sidecar('rh')
  const m = sidecar('rm')
  const gone = sidecar('rx') // a member the takeover kicks; offline, so it never votes
  const { made, hostId, ids } = await hostRoom(h, [m, gone], 'M')
  const rogue = await joinRogue(h, [m, gone], made)
  const base = rogue.secret
  gone.kill()
  await until(h, 'peer-left', (e) => e.id === ids[1])
  await new Promise((resolve) => setTimeout(resolve, 4000)) // a roster without it: no majority to elect anyone
  const fork = rogue.latest // the state the takeover builds on, and the host's comeback too
  h.send({ type: 'leave' })
  await until(m, 'peer-left', (e) => e.id === hostId)
  await new Promise((resolve) => setTimeout(resolve, 95000)) // past HOSTLESS_ACCEPT, before M's own fallback

  // The takeover, a kick, and the kick's new secret, signed by the rogue as the new host.
  let atk = roomstate.append(fork, rogue.swarm.keyPair, 'succeed', null, null, { fallback: true }).chain
  atk = roomstate.append(atk, rogue.swarm.keyPair, 'kick', ids[1]).chain
  const at = atk.length - 1
  const fresh = b4a.toString(crypto.randomBytes(32), 'hex')
  const sig = b4a.alloc(64)
  sodium.crypto_sign_detached(sig, b4a.concat([REKEY_NS, b4a.from(JSON.stringify({ room: atk[0].room, at, secret: fresh }))]), rogue.swarm.keyPair.secretKey)
  const followed = until(m, 'room', (e) => e.host === rogue.id)
  for (const conn of rogue.links) conn.write(JSON.stringify({ chain: atk }) + '\n' + JSON.stringify({ rekey: fresh, at, sig: b4a.toString(sig, 'hex') }) + '\n')
  await followed
  await new Promise((resolve) => setTimeout(resolve, 2000)) // the re-key moves it to the fresh secret
  await rogue.swarm.destroy()

  // The host comes back: its own key (the room key comes from its seed and the code), an entry after the fork.
  const roomSeed = b4a.alloc(32)
  sodium.crypto_generichash(roomSeed, b4a.concat([ROOM_KEY_NS, b4a.from(made.code)]), b4a.from(h.seed, 'hex'))
  const hostKeys = crypto.keyPair(roomSeed)
  const comeback = roomstate.append(fork, hostKeys, 'here').chain
  const host = new Hyperswarm({ keyPair: hostKeys })
  let provedBase = null
  const backOnBase = new Promise((resolve) => { provedBase = resolve })
  host.on('connection', (conn) => {
    conn.on('error', () => {})
    conn.write(JSON.stringify({ auth: mac(AUTH_NS, conn, base), name: 'Host' }) + '\n')
    lines(conn, (msg) => {
      // Its proof of the old secret, as this link's other side makes it: it moved back.
      if (msg.auth === mac(AUTH_NS, { handshakeHash: conn.handshakeHash, isInitiator: !conn.isInitiator }, base)) provedBase()
      if (msg.rekey || (msg.chain && !msg.auth)) conn.write(JSON.stringify({ chain: comeback }) + '\n') // its catch-up line
    })
  })
  const hostAgain = until(m, 'room', (e) => e.host === hostId)
  host.joinPeer(b4a.from(ids[0], 'hex'))
  await hostAgain
  host.join(crypto.discoveryKey(base), { server: true, client: false })
  await backOnBase
  console.log('a member that followed a losing takeover moved back to the room\'s secret')
  await host.destroy()
  m.kill()
}

// Playback (idea.md §8): only the host's state counts, members' requests need media 'all', ready reaches the host.
async function playback () {
  const room = async (media) => {
    const h = sidecar('ph')
    const m = sidecar('pm')
    h.send({ type: 'create', name: 'Host', invite: 'host', media })
    const made = await h.next('created')
    m.send({ type: 'join', code: made.code, name: 'M' })
    const req = await h.next('join-request')
    const done = Promise.all([m.next('joined'), m.next('room')])
    h.send({ type: 'approve', id: req.id, allow: true })
    await done
    return { h, m, mId: req.id, code: made.code }
  }

  const { h, m, mId, code } = await room('host')
  m.send({ type: 'control', action: 'play' })
  assert((await m.next('error')).message.includes('only the host controls'), 'member control in a host-only room')
  m.send({ type: 'media', playing: true, position: 1, rate: 1 })
  assert((await m.next('error')).message.includes('only the host sends'), 'a member sent the playback state')
  h.send({ type: 'media', playing: 'yes', position: 1, rate: 1 })
  assert((await h.next('error')).message.includes('bad playback state'), 'bad state accepted')
  h.send({ type: 'media', playing: false, position: 0, rate: 1, file: { name: 'x', size: 0, video: 'https://a.test/watch?v=d9MyW72ELq0' } })
  assert((await h.next('error')).message.includes('bad playback state'), 'a link went out as a video ID')
  h.send({ type: 'media', playing: false, position: 0, rate: 1, file: { name: 'x', size: 1, title: { kind: 'movie', id: 949, season: -1, episode: -1, hash: '../etc/passwd' } } })
  assert((await h.next('error')).message.includes('bad playback state'), 'a linked title went out with a bad hash')

  await new Promise((resolve) => setTimeout(resolve, 3000)) // a few clock pings
  const got = m.next('media')
  const sentAt = Date.now()
  h.send({ type: 'media', playing: true, position: 12.5, rate: 1, file: { name: 'film.mkv', size: 1234, video: 'd9MyW72ELq0', title: { kind: 'tv', id: 1396, season: 1, episode: 2, hash: 'a'.repeat(40), path: '/home/x.mkv' } }, waiting: [mId, 'junk'] })
  const st = await got
  assert(st.playing && st.position === 12.5 && st.file.name === 'film.mkv' && st.file.size === 1234 && st.file.video === 'd9MyW72ELq0', 'state lost: ' + JSON.stringify(st))
  assert(st.file.title.id === 1396 && st.file.title.episode === 2 && st.file.title.path === undefined, 'linked title lost or not cleaned: ' + JSON.stringify(st.file.title))
  assert(st.waiting.length === 1 && st.waiting[0] === mId, 'waiting list not cleaned')
  // Same machine, same clock: the offset must come out near zero.
  assert(Math.abs(st.at - sentAt) < 500, 'clock offset off by ' + (st.at - sentAt) + ' ms')

  // A late joiner gets the last state as soon as it's in, not at the next one (none is sent after it joins here).
  const late = sidecar('pl')
  late.send({ type: 'join', code, name: 'Late' })
  const lateReq = await h.next('join-request')
  const lateState = late.next('media')
  h.send({ type: 'approve', id: lateReq.id, allow: true })
  const ls = await lateState
  assert(ls.playing && ls.position === 12.5 && Math.abs(ls.at - sentAt) < 500, 'late joiner got no or a re-timed state')
  console.log('a late joiner gets the playback state at once')
  late.kill()

  const ready = h.next('ready')
  m.send({ type: 'ready', state: 'buffering' })
  const r = await ready
  assert(r.id === mId && r.state === 'buffering', 'ready not reported to the host')
  console.log('playback state and ready reach the room; members cannot drive a host-only room')
  h.kill()
  m.kill()

  const all = await room('all')
  const asked = all.h.next('control')
  all.m.send({ type: 'control', action: 'seek', position: 42 })
  const c = await asked
  assert(c.from === all.mId && c.action === 'seek' && c.position === 42, 'control not passed to the host')
  const sped = all.h.next('control')
  all.m.send({ type: 'control', action: 'rate', rate: 9 }) // out of range: refused here, never reaches the host
  assert((await all.m.next('error')).message.includes('bad playback request'), 'speed out of range accepted')
  all.m.send({ type: 'control', action: 'rate', rate: 1.5 })
  assert((await sped).rate === 1.5, 'speed request not passed to the host')
  const opened = all.h.next('control')
  all.m.send({ type: 'control', action: 'video', video: 'https://a.test/watch?v=d9MyW72ELq0' }) // a link, not an ID
  assert((await all.m.next('error')).message.includes('bad playback request'), 'a link went out as a video request')
  all.m.send({ type: 'control', action: 'video', video: 'd9MyW72ELq0' })
  const v = await opened
  assert(v.action === 'video' && v.video === 'd9MyW72ELq0' && v.from === all.mId, 'video request not passed: ' + JSON.stringify(v))
  console.log('members can ask the host to seek in a media-all room')
  all.h.kill()
  all.m.kill()

  // Free play: members play on their own, but still get the host's state (for "sync to host"); requests are refused.
  const free = await room('free')
  const freeState = free.m.next('media')
  free.h.send({ type: 'media', playing: true, position: 7, rate: 1 })
  assert((await freeState).position === 7, 'no host state in a free-play room')
  free.m.send({ type: 'control', action: 'play' })
  assert((await free.m.next('error')).message.includes('only the host controls'), 'control request in a free-play room')
  console.log('free play: the host state still arrives, requests do not')
  free.h.kill()
  free.m.kill()
}

async function main () {
  ledger()
  if (process.argv.includes('--offline')) { // quick run: ledger checks only, no DHT
    console.log('PASS (offline)')
    clearTimeout(timer)
    return
  }
  if (process.argv.includes('--limits')) { // just the room limits, takeover and election (about 2 min)
    await limits()
    await takeover()
    await election()
    await catchUp()
    console.log('PASS (limits)')
    clearTimeout(timer)
    return
  }
  if (process.argv.includes('--rollback')) { // just the losing-takeover check (about 2 min)
    await rollback()
    console.log('PASS (rollback)')
    clearTimeout(timer)
    return
  }
  if (process.argv.includes('--playback')) { // just the playback checks (about 20 s)
    await playback()
    console.log('PASS (playback)')
    clearTimeout(timer)
    return
  }
  // Codes: 3 known words, normalized; anything else rejected.
  const code = invite.generate()
  assert(/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(code), 'bad generated code ' + code)
  assert(invite.generate() !== code, 'the same code twice')
  assert(invite.normalize('  ' + code.toUpperCase().replace(/-/g, '') + ' ') === code, 'normalize')
  assert(invite.normalize(code.slice(0, 19) + '\n' + code.slice(19)) === code, 'a line break from a wrapped paste')
  assert(invite.normalize('purple-falcon-river') === null && invite.normalize(code.slice(0, -1)) === null, 'reject')
  assert(invite.normalize(code.slice(0, 14) + '1' + code.slice(15)) === null, 'not a version 4 UUID accepted')
  assert(!b4a.equals(invite.topic(code), invite.key(code)), 'the code key is the topic')

  const host = sidecar('H')
  const alice = sidecar('A')
  const sam = sidecar('S')
  const tom = sidecar('T')
  const una = sidecar('U')

  alice.send({ type: 'join', code: 'not-a-code' })
  assert((await alice.next('error')).message.includes("isn't an invite code"), 'bad code accepted')

  host.send({ type: 'create', name: 'Hana' })
  const created = await host.next('created')

  // The host lets Alice in. Alice typed the code loosely; she still learns the normalized code.
  alice.send({ type: 'join', code: created.code.toUpperCase().replace(/-/g, ' '), name: 'Alice' })
  const reqA = await host.next('join-request')
  assert(reqA.name === 'Alice', 'guest name not passed: ' + JSON.stringify(reqA))
  // A human takes a while: the guest must keep waiting past the 10s first-line timeout.
  await new Promise((resolve) => setTimeout(resolve, 12000))
  host.send({ type: 'approve', id: reqA.id, allow: true })
  const [joinedA, aliceSaw, hostSaw] = await Promise.all([alice.next('joined'), alice.next('peer'), host.next('peer')])
  assert(joinedA.code === created.code, 'guest should know the room code')
  assert(aliceSaw.name === 'Hana' && hostSaw.name === 'Alice', 'names on peer events')

  // Sam asks; everyone in the room gets the request. Alice (not the host) lets him in,
  // and the host's open request closes by itself as Sam proves the secret.
  sam.send({ type: 'join', code: created.code, name: 'Sam' })
  const [reqSh, reqSa] = await Promise.all([host.next('join-request'), alice.next('join-request')])
  assert(reqSh.name === 'Sam' && reqSa.name === 'Sam', 'everyone gets the request')
  // Wait on everything before acting: these events can fire before an await placed after the send.
  const samIn = Promise.all([sam.next('joined'), host.next('join-closed'), host.next('peer'), sam.next('peer'), alice.next('join-closed')])
  alice.send({ type: 'approve', id: reqSa.id, allow: true })
  const [, closedAtHost, hostSawSam, , closedAtAlice] = await samIn
  assert(closedAtHost.id === reqSh.id && hostSawSam.id === reqSh.id, 'host request for Sam not resolved')
  assert(closedAtAlice.id === reqSa.id, 'the member who answered should be told the request is closed')
  console.log('a guest approved a newcomer; the host was updated')

  // Tom asks; the host declines: Tom is told and keeps waiting. Only once everyone he asked has declined is he out.
  tom.send({ type: 'join', code: created.code, name: 'Tom' })
  const [reqTh, reqTa, reqTs] = await Promise.all([host.next('join-request'), alice.next('join-request'), sam.next('join-request')])
  const tomTold = tom.next('notice')
  host.send({ type: 'approve', id: reqTh.id, allow: false })
  await tomTold
  assert(count(tom, 'error') === 0, 'one decline ended Tom\'s request')
  const tomOut = tom.next('error')
  alice.send({ type: 'approve', id: reqTa.id, allow: false })
  sam.send({ type: 'approve', id: reqTs.id, allow: false })
  assert((await tomOut).message.includes('declined'), 'Tom not declined')

  // Intruder knows the room topic (DHT nodes see it) but not the secret. It replays the proof it receives.
  const intruder = new Hyperswarm()
  const firstLines = [] // what members tell someone who hasn't proved anything
  const dropped = new Promise((resolve) => {
    let closes = 0
    intruder.on('connection', (conn) => {
      conn.on('error', () => {})
      conn.once('data', (chunk) => {
        firstLines.push(JSON.parse(b4a.toString(chunk).split('\n')[0]))
        conn.write(chunk)
      })
      conn.on('close', () => { if (++closes === 3) resolve() })
    })
  })
  intruder.join(b4a.from(created.topic, 'hex'), { server: false, client: true })
  await dropped
  await intruder.destroy()
  const members = [host, alice, sam]
  const admitted = members.flatMap((m) => m.events).filter((m) => m.type === 'peer').map((m) => m.id)
  const outsiders = new Set([b4a.toString(intruder.keyPair.publicKey, 'hex'), reqTh.id])
  assert(admitted.length === 6 && !admitted.some((id) => outsiders.has(id)), 'wrong members: ' + admitted)
  assert(firstLines.length === 3 && firstLines.every((m) => m.auth && !('chain' in m)), 'room state shown before auth')
  console.log('intruder and Tom kept out')

  // Split the command mid-character to check multi-byte text survives chunking.
  const heard = Promise.all([alice.next('message'), sam.next('message')])
  const cmd = b4a.from(JSON.stringify({ type: 'send', data: { type: 'chat', text: 'héllo ദ' } }) + '\n')
  const cut = cmd.indexOf(0xc3) + 1 // inside the two-byte 'é'
  host.raw(cmd.subarray(0, cut))
  await new Promise((resolve) => setTimeout(resolve, 50))
  host.raw(cmd.subarray(cut))
  for (const m of await heard) {
    assert(m.data.text === 'héllo ദ', 'chat did not arrive intact')
    assert(m.name === 'Hana', 'chat name should come from the link, not the message')
  }

  const gone = Promise.all([alice.next('peer-left'), sam.next('peer-left')])
  host.send({ type: 'leave' })
  for (const m of await gone) assert(m.name === 'Hana', 'name on peer-left')

  // Una asks Alice and Sam; Alice declines and Sam allows at the same moment. Whichever wins,
  // Una's sidecar must survive the late answer (it used to crash on a null guest).
  una.send({ type: 'join', code: created.code, name: 'Una' })
  const [reqUa, reqUs] = await Promise.all([alice.next('join-request'), sam.next('join-request')])
  const outcome = Promise.race([una.next('joined'), una.next('error')])
  alice.send({ type: 'approve', id: reqUa.id, allow: false })
  sam.send({ type: 'approve', id: reqUs.id, allow: true })
  console.log('Una:', (await outcome).type)
  una.send({ type: 'join', code: 'not-a-code' })
  const alive = await Promise.race([una.next('error'), new Promise((resolve) => setTimeout(() => resolve(null), 5000))])
  assert(alive !== null, "Una's sidecar died after a deny and an approve raced")
  for (const m of [alice, sam, tom, una]) m.kill()

  await hostControl()
  await limits()
  await takeover()
  await election()
  await catchUp()
  await playback()

  console.log('PASS')
  clearTimeout(timer)
}

main().catch((err) => { console.error('FAIL:', err.message); process.exit(1) })
