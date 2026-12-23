// Checks the web-video resolver's stream pick (playlist.js) offline: no network, no video site.
const playlist = require('./playlist.js')

const assert = (ok, what) => { if (!ok) throw new Error(what) }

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

streamPick()
