// Spawns sidecars and runs the invite flow over the real DHT: create, join by code, approve, deny, chat, leave.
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

const timer = setTimeout(() => { console.error('FAIL: timed out'); process.exit(1) }, 90000)
const assert = (ok, what) => { if (!ok) throw new Error(what) }

async function main () {
  // Codes: 3 known words, normalized; anything else rejected.
  const code = invite.generate()
  assert(/^[a-z]+-[a-z]+-[a-z]+$/.test(code), 'bad generated code ' + code)
  assert(invite.normalize('  Abandon ABILITY_able ') === 'abandon-ability-able', 'normalize')
  assert(invite.normalize('abandon-ability') === null && invite.normalize('abandon-ability-notaword') === null, 'reject')

  const host = sidecar('H')
  const guest = sidecar('G')
  const stranger = sidecar('S')

  guest.send({ type: 'join', code: 'not-a-code' })
  assert((await guest.next('error')).message.includes('3 words'), 'bad code accepted')

  host.send({ type: 'create', name: 'Hana' })
  const created = await host.next('created')

  // Approved guest gets in.
  guest.send({ type: 'join', code: created.code.toUpperCase().replace(/-/g, ' '), name: 'Alice' })
  const req = await host.next('join-request')
  assert(req.name === 'Alice', 'guest name not passed to host: ' + JSON.stringify(req))
  host.send({ type: 'approve', id: req.id, allow: true })
  const [, guestSaw, hostSaw] = await Promise.all([guest.next('joined'), guest.next('peer'), host.next('peer')])
  assert(guestSaw.name === 'Hana' && hostSaw.name === 'Alice', 'names on peer events: ' + JSON.stringify([guestSaw, hostSaw]))

  // Declined stranger stays out.
  stranger.send({ type: 'join', code: created.code })
  const req2 = await host.next('join-request')
  host.send({ type: 'approve', id: req2.id, allow: false })
  assert((await stranger.next('error')).message.includes('declined'), 'stranger not declined')

  // Intruder knows the room topic (DHT nodes see it) but not the secret. It replays the proof it receives.
  const intruder = new Hyperswarm()
  const dropped = new Promise((resolve) => {
    let closes = 0
    intruder.on('connection', (conn) => {
      conn.on('error', () => {})
      conn.once('data', (chunk) => conn.write(chunk))
      conn.on('close', () => { if (++closes === 2) resolve() })
    })
  })
  intruder.join(b4a.from(created.topic, 'hex'), { server: false, client: true })
  await dropped
  await intruder.destroy()
  const outsiders = new Set([b4a.toString(intruder.keyPair.publicKey, 'hex')])
  const admitted = [...host.events, ...guest.events].filter((m) => m.type === 'peer').map((m) => m.id)
  assert(admitted.length === 2 && !admitted.some((id) => outsiders.has(id)), 'outsider admitted: ' + admitted)
  assert(!host.events.some((m) => m.type === 'peer' && m.id === req2.id), 'declined stranger admitted')
  console.log('intruder and stranger kept out')

  // Split the command mid-character to check multi-byte text survives chunking.
  const cmd = b4a.from(JSON.stringify({ type: 'send', data: { type: 'chat', text: 'héllo ദ' } }) + '\n')
  const cut = cmd.indexOf(0xc3) + 1 // inside the two-byte 'é'
  host.raw(cmd.subarray(0, cut))
  await new Promise((resolve) => setTimeout(resolve, 50))
  host.raw(cmd.subarray(cut))
  const got = await guest.next('message')
  assert(got.data.text === 'héllo ദ', 'wrong message: ' + JSON.stringify(got))

  host.send({ type: 'leave' })
  assert((await guest.next('peer-left')).name === 'Hana', 'name on peer-left')

  console.log('PASS')
  clearTimeout(timer)
  guest.kill()
  stranger.kill()
}

main().catch((err) => { console.error('FAIL:', err.message); process.exit(1) })
