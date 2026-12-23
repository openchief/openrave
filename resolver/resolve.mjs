// Turns one video ID into stream URLs mpv can play. Runs in its own bare process, never the room's.
// Usage: bare resolve.mjs <11-char id> <state dir> [--fresh]
//   -> one JSON line { title, duration, video, audio, height, qualities, cached }, exit code 0, or
//      { error, blocked, page }, exit code 1. audio is null when the video stream carries its own sound; qualities is
//      every resolution on offer, highest first, as [{ height, video, audio }] (the viewer's choice; video/audio is the
//      default); blocked is true when the site wants a sign-in or a bot check, and page is the video's own page there.
//
// Why HLS from the visionOS client (tested 2026-12-22): every client's direct file URLs stop with 403 after about
// 19 MB (the site's PO-token check), and only visionOS returns an HLS playlist, which plays and seeks to the end.
// Its URLs need no unscrambling, so the site's player script is never fetched or run. From the playlist we pick one
// stream and its audio (playlist.js) so mpv opens in about 2 s instead of 9.
//
// Staying a quiet, steady client (the site turns away bursts of fresh anonymous clients with a bot check): results
// are kept for 3 hours per ID (the stream URLs last about 6), and one session (visitor data) and user agent are kept
// and reused, all in <state dir>. --fresh skips the kept result: its URLs are tied to the IP that asked, so after a
// network change they fail and the app asks again (MpvPlayer).
import fetch from 'bare-fetch'
import fs from 'bare-fs'
import b4a from 'b4a'
import sodium from 'sodium-universal'
import playlist from './playlist.js'
// The self-contained bundle: the regular build pulls in fflate's Node build (module, worker_threads), which bare lacks.
import { Constants, Innertube, Platform } from 'youtubei.js/web.bundle'

const MAX_BANDWIDTH = 6000000 // bits/s: the best 1080p stream, not 1440p or 4K
const KEEP_MS = 3 * 60 * 60 * 1000

const id = Bare.argv[2] ?? ''
const dir = Bare.argv[3] ?? ''
const fresh = Bare.argv.includes('--fresh')
const out = (o) => console.log(JSON.stringify(o))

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

// Files in the state dir; a replace goes through a temporary file so a crash never leaves half of one.
const file = (name) => dir + '/' + name
const read = (name) => { try { return fs.readFileSync(file(name)) } catch { return null } }
const write = (name, data) => {
  try {
    fs.writeFileSync(file(name) + '.tmp', data)
    fs.renameSync(file(name) + '.tmp', file(name))
  } catch {} // shortcut: a state dir we can't write just means nothing is kept
}

// The library's cache, for its session: kept as files, under names it chooses (checked, so never a path).
class Cache {
  #name (key) { if (!/^[a-z_]+$/.test(key)) throw new Error('bad cache key'); return 'cache-' + key }
  get (key) { const b = read(this.#name(key)); return b ? b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength) : undefined }
  set (key, value) { write(this.#name(key), b4a.from(value)) }
  remove (key) { try { fs.unlinkSync(file(this.#name(key))) } catch {} }
}

Platform.load({
  runtime: 'unknown',
  server: true,
  Cache,
  sha1Hash: async () => { throw new Error('sha1 is only for signed-in requests') },
  uuidv4,
  eval: () => { throw new Error('no player script is run') },
  fetch,
  Request: fetch.Request,
  Response: fetch.Response,
  Headers: fetch.Headers
})

try {
  if (!/^[A-Za-z0-9_-]{11}$/.test(id)) throw new Error('not a video ID')
  if (!dir) throw new Error('no state directory')

  let kept = null // a kept answer; a damaged file is just a miss (asked again, and written over)
  try { kept = fresh ? null : JSON.parse(read('result-' + id + '.json') ?? 'null') } catch {}
  if (kept && kept.result && Number.isFinite(kept.at) && Date.now() - kept.at < KEEP_MS) {
    out({ ...kept.result, cached: true })
  } else {
    // One user agent for good: a new one on every visit is what bots look like.
    const userAgent = b4a.toString(read('user-agent') ?? b4a.alloc(0)).trim()
    const client = await Innertube.create({ retrieve_player: false, cache: new Cache(), user_agent: userAgent || undefined })
    if (!userAgent) write('user-agent', client.session.context.client.userAgent ?? '')
    const info = await client.getBasicInfo(id, { client: 'VISIONOS' })
    const status = info.playability_status?.status
    if (status !== 'OK') {
      const e = new Error(info.playability_status?.reason || 'not playable')
      e.blocked = status === 'LOGIN_REQUIRED'
      throw e
    }
    const hls = info.streaming_data?.hls_manifest_url
    if (!hls) throw new Error('no playlist for this video')
    const res = await fetch(hls)
    if (!res.ok) throw new Error('playlist request failed: ' + res.status)
    const text = await res.text()
    const stream = playlist.pick(text, MAX_BANDWIDTH)
    if (!stream) throw new Error('the playlist has no streams')
    const result = { title: info.basic_info.title, duration: info.basic_info.duration, ...stream, qualities: playlist.variants(text) }
    write('result-' + id + '.json', JSON.stringify({ at: Date.now(), result }))
    out({ ...result, cached: false })
  }
} catch (err) {
  // The video's page on the site, for "open it there" when we can't play it here.
  out({ error: err.message, blocked: err.blocked === true, page: Constants.URLS.YT_BASE + '/watch?v=' + id })
  Bare.exitCode = 1
}
