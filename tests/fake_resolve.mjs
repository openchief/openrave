// Stand-in for resolver/resolve.mjs in room tests (tests/watch_party.sh): never asks the video site, and answers every
// valid ID with the 720p and 360p HLS pictures and one sound stream the test serves from $FAKE_STREAMS
// (http://127.0.0.1:<port>), in separate files as the video site sends them.
// Dev builds only: MpvPlayer runs it via OPENRAVE_RESOLVER, and only they take http://127.0.0.1 stream URLs.
// Usage (as resolve.mjs): bare fake_resolve.mjs <11-char id> <state dir> [--fresh]
// bare has no process.env of its own: bare-env, a dev dependency of the resolver package this stands in for.
import env from '../resolver/node_modules/bare-env/index.js'

const id = Bare.argv[2] ?? ''
const base = env.FAKE_STREAMS ?? ''
const out = (o) => console.log(JSON.stringify(o))

if (!/^[A-Za-z0-9_-]{11}$/.test(id) || !base.startsWith('http://127.0.0.1:')) {
  out({ error: 'not a video ID, or FAKE_STREAMS unset', blocked: false })
  Bare.exitCode = 1
} else {
  const stream = (h) => ({ height: h, video: base + '/v' + h + '.m3u8', audio: base + '/sound.m3u8' })
  out({ title: 'Test film', duration: 240, ...stream(720), qualities: [stream(720), stream(360)], cached: false })
}
