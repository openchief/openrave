// Spawns sidecars and runs the invite flow over the real DHT: create, join by code, shared approval, deny, chat, leave.
const { spawn } = require('bare-subprocess')
const b4a = require('b4a')
const Hyperswarm = require('hyperswarm')
const process = require('process')
const invite = require('./invite.js')

function sidecar (name) {
  const child = spawn(process.execPath, [require.resolve('./index.js')], { stdio: ['pipe', 'pipe', 'inherit'] })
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
    events
  }
}

const timer = setTimeout(() => { console.error('FAIL: timed out'); process.exit(1) }, 120000)
const assert = (ok, what) => { if (!ok) throw new Error(what) }

async function main () {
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
  const dropped = new Promise((resolve) => {
    let closes = 0
    intruder.on('connection', (conn) => {
      conn.on('error', () => {})
      conn.once('data', (chunk) => conn.write(chunk))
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

  console.log('PASS')
  clearTimeout(timer)
  for (const m of [alice, sam, tom, una]) m.kill()
}

main().catch((err) => { console.error('FAIL:', err.message); process.exit(1) })
