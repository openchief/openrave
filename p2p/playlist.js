// Picks one stream from an HLS master playlist (resolve.mjs): the best variant at or under a bandwidth cap, and the
// audio rendition it names; and lists one per resolution for the player's quality menu. mpv gets those two URLs instead of the master playlist, because its HLS reader opens
// every variant first (17 of them: about 7 s) where one variant plus its audio opens in about 2 s.
// Pure function: no network.

const STREAM = /^#EXT-X-STREAM-INF:(.*)$/
const attr = (line, name) => (line.match(new RegExp('(?:^|,)' + name + '=("[^"]*"|[^,]*)')) ?? [])[1]?.replace(/^"|"$/g, '')

function parse (text) {
  const lines = text.split(/\r?\n/)
  const variants = []
  for (let i = 0; i < lines.length - 1; i++) {
    const m = lines[i].match(STREAM)
    const uri = lines[i + 1].trim()
    if (!m || !uri || uri.startsWith('#')) continue
    const height = Number((attr(m[1], 'RESOLUTION') ?? '').split('x')[1]) || 0
    variants.push({ bw: Number(attr(m[1], 'BANDWIDTH')) || 0, height, audio: attr(m[1], 'AUDIO'), uri })
  }
  // The audio rendition a variant names (DEFAULT=YES first), or null when it carries its own sound.
  const audioOf = (v) => {
    if (v.audio === undefined) return null
    const group = lines.filter((l) => l.startsWith('#EXT-X-MEDIA:') && attr(l.slice(13), 'TYPE') === 'AUDIO' &&
      attr(l.slice(13), 'GROUP-ID') === v.audio)
    const chosen = group.find((l) => attr(l.slice(13), 'DEFAULT') === 'YES') ?? group[0]
    return chosen ? attr(chosen.slice(13), 'URI') ?? null : null
  }
  return { variants, audioOf }
}

// -> { video, audio, height } (audio null when the variant carries its own sound), or null if there's no variant
// at all. Falls back to the lowest variant when every one is over the cap.
function pick (text, maxBandwidth) {
  const { variants, audioOf } = parse(text)
  if (variants.length === 0) return null
  const under = variants.filter((v) => v.bw <= maxBandwidth)
  const best = under.length > 0
    ? under.reduce((a, b) => (b.bw > a.bw ? b : a))
    : variants.reduce((a, b) => (b.bw < a.bw ? b : a))
  return { video: best.uri, audio: audioOf(best), height: best.height }
}

// Every resolution on offer, highest first, for the viewer's quality menu: at each height the variant with the
// most bandwidth (the best of its codecs), as [{ height, video, audio }]. Variants with no RESOLUTION are left out.
function variants (text) {
  const { variants, audioOf } = parse(text)
  const best = new Map()
  for (const v of variants) if (v.height > 0 && (!best.has(v.height) || v.bw > best.get(v.height).bw)) best.set(v.height, v)
  return [...best.values()].sort((a, b) => b.height - a.height).map((v) => ({ height: v.height, video: v.uri, audio: audioOf(v) }))
}

module.exports = { pick, variants }
