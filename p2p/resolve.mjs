// Turns one video ID into stream URLs mpv can play. Runs in its own bare process, never the room's.
// Usage: bare resolve.mjs <11-char id>  ->  one JSON line { title, duration, video, audio } or { error }, exit code 1
// on error. audio is null when the video stream carries its own sound.
//
// Why HLS from the visionOS client (tested 2026-12-22): every client's direct file URLs stop with 403 after about
// 19 MB (the site's PO-token check), and only visionOS returns an HLS playlist, which plays and seeks to the end.
// Its URLs need no unscrambling, so the site's player script is never fetched or run. From the playlist we pick one
// stream and its audio (playlist.js) so mpv opens in about 2 s instead of 9.
import fetch from 'bare-fetch'
import b4a from 'b4a'
import sodium from 'sodium-universal'
import playlist from './playlist.js'
// The self-contained bundle: the regular build pulls in fflate's Node build (module, worker_threads), which bare lacks.
import { Innertube, Platform } from 'youtubei.js/web.bundle'

globalThis.TextEncoder ??= class { encode (s) { return b4a.from(s, 'utf8') } }
globalThis.TextDecoder ??= class { decode (b) { return b4a.toString(b, 'utf8') } }
const uuidv4 = () => {
  const b = b4a.alloc(16)
  sodium.randombytes_buf(b)
  b[6] = (b[6] & 0x0f) | 0x40
  b[8] = (b[8] & 0x3f) | 0x80
  const h = b4a.toString(b, 'hex')
  return `${h.slice(0, 8)}-${h.slice(8, 12)}-${h.slice(12, 16)}-${h.slice(16, 20)}-${h.slice(20)}`
}

Platform.load({
  runtime: 'unknown',
  server: true,
  Cache: class { get () {} set () {} remove () {} },
  sha1Hash: async () => { throw new Error('sha1 is only for signed-in requests') },
  uuidv4,
  eval: () => { throw new Error('no player script is run') },
  fetch,
  Request: fetch.Request,
  Response: fetch.Response,
  Headers: fetch.Headers
})

const MAX_BANDWIDTH = 6000000 // bits/s: the best 1080p stream, not 1440p or 4K
const id = Bare.argv[2] ?? ''
const out = (o) => console.log(JSON.stringify(o))

try {
  if (!/^[A-Za-z0-9_-]{11}$/.test(id)) throw new Error('not a video ID')
  const client = await Innertube.create({ retrieve_player: false })
  const info = await client.getBasicInfo(id, { client: 'VISIONOS' })
  if (info.playability_status?.status !== 'OK') throw new Error(info.playability_status?.reason || 'not playable')
  const hls = info.streaming_data?.hls_manifest_url
  if (!hls) throw new Error('no playlist for this video')
  const res = await fetch(hls)
  if (!res.ok) throw new Error('playlist request failed: ' + res.status)
  const stream = playlist.pick(await res.text(), MAX_BANDWIDTH)
  if (!stream) throw new Error('the playlist has no streams')
  out({ title: info.basic_info.title, duration: info.basic_info.duration, ...stream })
} catch (err) {
  out({ error: err.message })
  Bare.exitCode = 1
}
