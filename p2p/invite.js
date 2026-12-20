// Invite codes: 3 BIP39 words joined by '-', e.g. 'purple-falcon-river' (33 bits).
// shortcut: the code only finds the host and the host approves each join; idea.md §6.1 PAKE replaces this in Phase 3.

const sodium = require('sodium-universal')
const b4a = require('b4a')
const WORDS = require('./wordlist.js')

const INDEX = new Set(WORDS)

function generate () {
  const r = b4a.alloc(6)
  sodium.randombytes_buf(r)
  // 2 random bytes masked to 11 bits is uniform, since 65536 is a multiple of 2048
  return [0, 2, 4].map((i) => WORDS[((r[i] << 8) | r[i + 1]) & 0x7ff]).join('-')
}

// Lowercases and accepts spaces, '-', '_' or '.' between words. Returns null unless it is 3 known words.
function normalize (input) {
  const parts = String(input).toLowerCase().trim().split(/[\s\-_.]+/).filter(Boolean)
  if (parts.length !== 3 || !parts.every((p) => INDEX.has(p))) return null
  return parts.join('-')
}

// Hashed and namespaced, so DHT nodes see a topic, not the code (idea.md §5).
function topic (code) {
  const out = b4a.alloc(32)
  sodium.crypto_generichash(out, b4a.from('openrave/invite/v1:' + code))
  return out
}

module.exports = { generate, normalize, topic }
