// Invite codes: a random UUID v4, e.g. '1b4e28ba-2fa1-41d2-883f-0016d3cca427' (122 random bits). The topic members
// listen on is a hash of it, which DHT nodes see; with 122 bits nobody can work the code out from it, so the code
// itself stays a secret that members and guests prove to each other (the knock in index.js).

const sodium = require('sodium-universal')
const b4a = require('b4a')

const UUID4 = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/

const dashed = (h) => [h.slice(0, 8), h.slice(8, 12), h.slice(12, 16), h.slice(16, 20), h.slice(20)].join('-')

function generate () {
  const r = b4a.alloc(16)
  sodium.randombytes_buf(r)
  r[6] = (r[6] & 0x0f) | 0x40 // version 4
  r[8] = (r[8] & 0x3f) | 0x80 // RFC 4122 variant
  return dashed(b4a.toString(r, 'hex'))
}

// Lowercases; with or without its dashes, and spaces or line breaks a paste picked up. Null unless it is a UUID v4.
function normalize (input) {
  const h = String(input).toLowerCase().replace(/[\s-]/g, '')
  const c = /^[0-9a-f]{32}$/.test(h) ? dashed(h) : ''
  return UUID4.test(c) ? c : null
}

const hash = (ns, code) => {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.from(ns + code))
  return out
}

// Hashed and namespaced, so DHT nodes see a topic, not the code (idea.md §5).
const topic = (code) => hash('openrave/invite/v2:', code)

// The key both sides prove the code with. Not the topic: DHT nodes see that.
const key = (code) => hash('openrave/invite-key/v1:', code)

module.exports = { generate, normalize, topic, key }
