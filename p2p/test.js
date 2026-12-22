// Checks the room ledger offline, then spawns sidecars and runs over the real DHT: create, join by code, shared
// approval, deny, chat, leave; then host control: host-only invites, kick, rejoin, hand-over, succession, end; then
// playback state, clock offset, control requests and ready.
const { spawn } = require('bare-subprocess')
const b4a = require('b4a')
const crypto = require('hypercore-crypto')
const Hyperswarm = require('hyperswarm')
const process = require('process')
const invite = require('./invite.js')
const roomstate = require('./roomstate.js')
const playlist = require('./playlist.js')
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

const timer = setTimeout(() => { console.error('FAIL: timed out'); process.exit(1) }, 300000)
const assert = (ok, what) => { if (!ok) throw new Error(what) }
const throws = (fn) => { try { fn(); return false } catch { return true } }
const count = (side, type) => side.events.filter((m) => m.type === type).length

// Stream pick (resolve.mjs): the best variant under the cap with its own audio group; commas inside quoted URIs.
function streamPick () {
  const master = [
    '#EXTM3U',
    '#EXT-X-MEDIA:URI="https://a.test/233/met/1,/mm/31,29",TYPE=AUDIO,GROUP-ID="233",NAME="Default",DEFAULT=YES',
    '#EXT-X-MEDIA:URI="https://a.test/234-other",TYPE=AUDIO,GROUP-ID="234",NAME="Other",DEFAULT=NO',
    '#EXT-X-MEDIA:URI="https://a.test/234",TYPE=AUDIO,GROUP-ID="234",NAME="Default",DEFAULT=YES',
    '#EXT-X-MEDIA:URI="https://a.test/vtt",TYPE=SUBTITLES,GROUP-ID="vtt",DEFAULT=NO',
    '#EXT-X-STREAM-INF:BANDWIDTH=277210,CODECS="avc1.4D4015,mp4a.40.5",RESOLUTION=426x240,AUDIO="233",SUBTITLES="vtt"',
    'https://v.test/240',
    '#EXT-X-STREAM-INF:BANDWIDTH=5742285,CODECS="vp09.00.40.08,mp4a.40.2",RESOLUTION=1920x1080,AUDIO="234"',
    'https://v.test/1080',
    '#EXT-X-STREAM-INF:BANDWIDTH=19117677,CODECS="vp09.00.50.08,mp4a.40.2",RESOLUTION=3840x2160,AUDIO="234"',
    'https://v.test/2160',
    ''
  ].join('\n')
  const best = playlist.pick(master, 6000000)
  assert(best.video === 'https://v.test/1080' && best.audio === 'https://a.test/234', 'cap or audio group: ' + JSON.stringify(best))
  const low = playlist.pick(master, 100000)
  assert(low.video === 'https://v.test/240' && low.audio === 'https://a.test/233/met/1,/mm/31,29', 'fallback or quoted URI: ' + JSON.stringify(low))
  const muxed = playlist.pick('#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000\nhttps://v.test/one\n', 6000000)
  assert(muxed.video === 'https://v.test/one' && muxed.audio === null, 'muxed variant')
  assert(playlist.pick('#EXTM3U\n', 6000000) === null, 'empty playlist')
  assert(best.height === 1080, 'height of the pick')
  // One per resolution, highest first, each with its own audio group.
  const all = playlist.variants(master)
  assert(JSON.stringify(all.map((v) => v.height)) === '[2160,1080,240]', 'heights: ' + JSON.stringify(all))
  assert(all[1].video === 'https://v.test/1080' && all[1].audio === 'https://a.test/234', '1080p entry')
  assert(all[2].audio === 'https://a.test/233/met/1,/mm/31,29', '240p keeps its own audio group')
  const twoCodecs = '#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2000,RESOLUTION=1920x1080\nhttps://v.test/vp9\n' +
    '#EXT-X-STREAM-INF:BANDWIDTH=4000,RESOLUTION=1920x1080\nhttps://v.test/avc\n'
  assert(playlist.variants(twoCodecs).length === 1 && playlist.variants(twoCodecs)[0].video === 'https://v.test/avc', 'one per height, the richer one')
  console.log('stream pick: ok')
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
  // Two members take over at once: the one earlier in the list wins, whichever side compares.
  const byA = roomstate.append(c, kA, 'succeed').chain
  const byB = roomstate.append(c, kB, 'succeed').chain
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
  assert(!roomstate.choose(builtOn, here).wins && roomstate.choose(here, builtOn).wins, 'old host undid a built-on takeover')

  // Members are capped, so adds can't use up the entries removal and closing need.
  let full = roomstate.create(kH, { invite: 'all', media: 'host' })
  for (let i = 1; i < roomstate.MAX_MEMBERS; i++) full = roomstate.append(full, kH, 'add', hx(crypto.keyPair())).chain
  assert(throws(() => roomstate.append(full, kH, 'add', hx(crypto.keyPair()))), 'member cap not enforced')
  assert(!throws(() => roomstate.append(full, kH, 'close')), 'a full member list blocked closing')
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
          if (msg.auth && !msg.chain) conn.write(JSON.stringify({ invite: 1, name: 'Rogue' }) + '\n')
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

  // A fake room answers the same code with its own secret, next to the real members: the guest must refuse.
  // (It answers 3 s late only so the real members' proofs are surely in; the guest waits for them either way.)
  const fakeSecret = crypto.randomBytes(32)
  const fake = new Hyperswarm()
  const authNs = b4a.from('openrave/room-auth/v1')
  fake.on('connection', (conn) => {
    conn.on('error', () => {})
    const auth = b4a.alloc(32)
    sodium.crypto_generichash(auth, b4a.concat([authNs, conn.handshakeHash, b4a.from([conn.isInitiator ? 1 : 0])]), fakeSecret)
    conn.write(JSON.stringify({ auth: b4a.toString(auth, 'hex'), name: 'Fake' }) + '\n')
    conn.once('data', () => setTimeout(() => {
      const fakeChain = roomstate.create(fake.keyPair, { invite: 'all', media: 'host' })
      conn.write(JSON.stringify({ secret: b4a.toString(fakeSecret, 'hex'), chain: fakeChain }) + '\n')
    }, 3000))
  })
  await fake.join(invite.topic(made.code), { server: true, client: false }).flushed()
  const g = sidecar('g')
  g.send({ type: 'join', code: made.code, name: 'Guest' })
  const refused = await g.next('error')
  assert(refused.message.includes('two different rooms'), 'guest joined despite a second room: ' + refused.message)
  await fake.destroy()
  g.kill()
  console.log('a guest refused a code answered by two rooms')

  const ended = c.next('closed')
  h.send({ type: 'end' })
  assert((await ended).reason === 'ended', 'ending the room not seen')
  console.log('end room works')
  h.kill()
  c.kill()
  b3.kill()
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

  await new Promise((resolve) => setTimeout(resolve, 3000)) // a few clock pings
  const got = m.next('media')
  const sentAt = Date.now()
  h.send({ type: 'media', playing: true, position: 12.5, rate: 1, file: { name: 'film.mkv', size: 1234, video: 'd9MyW72ELq0' }, waiting: [mId, 'junk'] })
  const st = await got
  assert(st.playing && st.position === 12.5 && st.file.name === 'film.mkv' && st.file.size === 1234 && st.file.video === 'd9MyW72ELq0', 'state lost: ' + JSON.stringify(st))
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
  streamPick()
  ledger()
  if (process.argv.includes('--offline')) { // quick run: ledger checks only, no DHT
    console.log('PASS (offline)')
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
  assert(/^[a-z]+-[a-z]+-[a-z]+$/.test(code), 'bad generated code ' + code)
  assert(invite.normalize('  Abandon ABILITY_able ') === 'abandon-ability-able', 'normalize')
  assert(invite.normalize('abandon-ability') === null && invite.normalize('abandon-ability-notaword') === null, 'reject')

  const host = sidecar('H')
  const alice = sidecar('A')
  const sam = sidecar('S')
  const tom = sidecar('T')
  const una = sidecar('U')

  alice.send({ type: 'join', code: 'not-a-code' })
  assert((await alice.next('error')).message.includes('3 words'), 'bad code accepted')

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
  const samIn = Promise.all([sam.next('joined'), host.next('join-closed'), host.next('peer'), sam.next('peer')])
  alice.send({ type: 'approve', id: reqSa.id, allow: true })
  const [, closedAtHost, hostSawSam] = await samIn
  assert(closedAtHost.id === reqSh.id && hostSawSam.id === reqSh.id, 'host request for Sam not resolved')
  console.log('a guest approved a newcomer; the host was updated')

  // Tom asks; the host declines; Tom is told and Alice's dialog closes.
  tom.send({ type: 'join', code: created.code, name: 'Tom' })
  const [reqTh] = await Promise.all([host.next('join-request'), alice.next('join-request')])
  const tomOut = Promise.all([tom.next('error'), alice.next('join-closed')])
  host.send({ type: 'approve', id: reqTh.id, allow: false })
  const [tomErr, closedAtAlice] = await tomOut
  assert(tomErr.message.includes('declined'), 'Tom not declined')
  assert(closedAtAlice.id === reqTh.id, "Alice's request for Tom not closed")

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
  await playback()

  console.log('PASS')
  clearTimeout(timer)
}

main().catch((err) => { console.error('FAIL:', err.message); process.exit(1) })
