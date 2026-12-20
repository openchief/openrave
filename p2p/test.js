// Spawns two sidecars, joins them to one room over the real DHT, and checks a message gets through.
const { spawn } = require('bare-subprocess')
const b4a = require('b4a')
const Hyperswarm = require('hyperswarm')
const process = require('process')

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

const timer = setTimeout(() => { console.error('FAIL: timed out'); process.exit(1) }, 60000)

async function main () {
  const a = sidecar('A')
  const b = sidecar('B')

  a.send({ type: 'join', secret: 'nothex' })
  if (!(await a.next('error')).message.includes('64 hex')) throw new Error('bad secret accepted')

  a.send({ type: 'create' })
  const { secret, topic } = await a.next('joined')
  b.send({ type: 'join', secret })
  await Promise.all([a.next('peer'), b.next('peer')])

  // Intruder knows the topic (DHT nodes see it) but not the secret. It replays the proof it receives.
  const intruder = new Hyperswarm()
  const dropped = new Promise((resolve) => {
    let closes = 0
    intruder.on('connection', (conn) => {
      conn.on('error', () => {})
      conn.once('data', (chunk) => conn.write(chunk))
      conn.on('close', () => { if (++closes === 2) resolve() })
    })
  })
  intruder.join(b4a.from(topic, 'hex'), { server: false, client: true })
  await dropped
  await intruder.destroy()
  const intruderId = b4a.toString(intruder.keyPair.publicKey, 'hex')
  if ([...a.events, ...b.events].some((m) => m.type === 'peer' && m.id === intruderId)) throw new Error('intruder admitted')
  console.log('intruder dropped by both sidecars')

  // Split the command mid-character to check multi-byte text survives chunking.
  const cmd = b4a.from(JSON.stringify({ type: 'send', data: { type: 'chat', text: 'héllo ദ' } }) + '\n')
  const cut = cmd.indexOf(0xc3) + 1 // inside the two-byte 'é'
  a.raw(cmd.subarray(0, cut))
  await new Promise((resolve) => setTimeout(resolve, 50))
  a.raw(cmd.subarray(cut))
  const got = await b.next('message')
  if (got.data.text !== 'héllo ദ') throw new Error('wrong message: ' + JSON.stringify(got))

  a.send({ type: 'leave' })
  await b.next('peer-left')

  console.log('PASS')
  clearTimeout(timer)
  b.kill()
}

main().catch((err) => { console.error('FAIL:', err.message); process.exit(1) })
