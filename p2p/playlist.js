// Picks one stream from an HLS master playlist (resolve.mjs): the best variant at or under a bandwidth cap, and the
// audio rendition it names. mpv gets those two URLs instead of the master playlist, because its HLS reader opens
// every variant first (17 of them: about 7 s) where one variant plus its audio opens in about 2 s.
// Pure function: no network.

const STREAM = /^#EXT-X-STREAM-INF:(.*)$/
const attr = (line, name) => (line.match(new RegExp('(?:^|,)' + name + '=("[^"]*"|[^,]*)')) ?? [])[1]?.replace(/^"|"$/g, '')

// -> { video, audio } (audio null when the variant carries its own sound), or null if there's no variant at all.
// Falls back to the lowest variant when every one is over the cap.
function pick (text, maxBandwidth) {
  const lines = text.split(/\r?\n/)
  const variants = []
  for (let i = 0; i < lines.length - 1; i++) {
    const m = lines[i].match(STREAM)
    const uri = lines[i + 1].trim()
    if (m && uri && !uri.startsWith('#')) variants.push({ bw: Number(attr(m[1], 'BANDWIDTH')) || 0, audio: attr(m[1], 'AUDIO'), uri })
  }
  if (variants.length === 0) return null
  const under = variants.filter((v) => v.bw <= maxBandwidth)
  const best = under.length > 0
    ? under.reduce((a, b) => (b.bw > a.bw ? b : a))
    : variants.reduce((a, b) => (b.bw < a.bw ? b : a))
  let audio = null
  if (best.audio !== undefined) {
    const group = lines.filter((l) => l.startsWith('#EXT-X-MEDIA:') && attr(l.slice(13), 'TYPE') === 'AUDIO' &&
      attr(l.slice(13), 'GROUP-ID') === best.audio)
    const chosen = group.find((l) => attr(l.slice(13), 'DEFAULT') === 'YES') ?? group[0]
    audio = chosen ? attr(chosen.slice(13), 'URI') ?? null : null
  }
  return { video: best.uri, audio }
}

module.exports = { pick }
