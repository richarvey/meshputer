#include "Noise.h"
#include <sodium.h>
#include <string.h>

namespace bitchat {

static void nonce(uint8_t dest[12], uint64_t n) {
  memset(dest, 0, 4);
  for (int i = 0; i < 8; i++) dest[4 + i] = n >> (i * 8);
}

static void hkdf(const uint8_t ck[32], const uint8_t* in, size_t n, uint8_t a[32], uint8_t b[32]) {
  uint8_t temp[32], buf[33];
  crypto_auth_hmacsha256_state st;
  crypto_auth_hmacsha256_init(&st, ck, 32);
  crypto_auth_hmacsha256_update(&st, in, n);
  crypto_auth_hmacsha256_final(&st, temp);
  const uint8_t one = 1;
  crypto_auth_hmacsha256(buf, &one, 1, temp);
  buf[32] = 2;
  crypto_auth_hmacsha256(b, buf, 33, temp);
  memcpy(a, buf, 32);
  sodium_memzero(temp, sizeof(temp));
  sodium_memzero(buf, sizeof(buf));
}

void NoiseSession::clear() { sodium_memzero(this, sizeof(*this)); }

void NoiseSession::start(bool initiator, const uint8_t secret[32], const uint8_t pub[32]) {
  clear();
  _initiator = initiator;
  _state = HANDSHAKE;
  memcpy(_s, secret, 32);
  memcpy(_spub, pub, 32);
  randombytes_buf(_e, 32);
  crypto_scalarmult_base(_epub, _e);
  memcpy(_h, "Noise_XX_25519_ChaChaPoly_SHA256", 32);
  memcpy(_ck, _h, 32);
  mixHash(nullptr, 0);   // no prologue
}

void NoiseSession::setEphemeral(const uint8_t secret[32]) {
  memcpy(_e, secret, 32);
  crypto_scalarmult_base(_epub, _e);
}

void NoiseSession::mixHash(const uint8_t* data, size_t n) {
  crypto_hash_sha256_state st;
  crypto_hash_sha256_init(&st);
  crypto_hash_sha256_update(&st, _h, 32);
  if (n) crypto_hash_sha256_update(&st, data, n);
  crypto_hash_sha256_final(&st, _h);
}

void NoiseSession::mixKey(const uint8_t* secret) {
  uint8_t ck[32];
  hkdf(_ck, secret, 32, ck, _k);
  memcpy(_ck, ck, 32);
  _has_key = true;
  _n = 0;
}

bool NoiseSession::dh(const uint8_t sk[32], const uint8_t pk[32]) {
  uint8_t shared[32];
  bool ok = crypto_scalarmult(shared, sk, pk) == 0;   // refuses keys that give a known result
  if (ok) mixKey(shared);
  sodium_memzero(shared, sizeof(shared));
  return ok;
}

size_t NoiseSession::seal(uint8_t* dest, const uint8_t* text, size_t n) {
  if (_has_key) {
    uint8_t iv[12];
    nonce(iv, _n++);
    crypto_aead_chacha20poly1305_ietf_encrypt(dest, nullptr, text, n, _h, 32, nullptr, iv, _k);
    n += 16;
  } else if (n) {
    memmove(dest, text, n);
  }
  mixHash(dest, n);
  return n;
}

bool NoiseSession::open(uint8_t* dest, const uint8_t* data, size_t n) {
  if (_has_key) {
    uint8_t iv[12];
    nonce(iv, _n++);
    if (n < 16 || crypto_aead_chacha20poly1305_ietf_decrypt(dest, nullptr, nullptr, data, n, _h, 32, iv, _k) != 0) return false;
  }
  mixHash(data, n);
  return true;
}

size_t NoiseSession::writeHandshake(uint8_t* dest) {
  if (!myTurn()) return 0;
  uint8_t* p = dest;
  bool ok = true;
  if (_step < 2) {                              // e
    memcpy(p, _epub, 32);
    p += 32;
    mixHash(_epub, 32);
  }
  if (_step == 1) {                             // ee, s, es
    ok = dh(_e, _re);
    p += seal(p, _spub, 32);
    ok = ok && dh(_s, _re);
  } else if (_step == 2) {                      // s, se
    p += seal(p, _spub, 32);
    ok = dh(_s, _re);
  }
  if (!ok) { clear(); return 0; }
  p += seal(p, nullptr, 0);
  if (++_step == 3) finish();
  return p - dest;
}

bool NoiseSession::readHandshake(const uint8_t* d, size_t n) {
  if (_state != HANDSHAKE || myTurn()) return false;
  static const uint8_t need[3] = { 32, 96, 64 };
  uint8_t rest[256];
  bool ok = n >= need[_step] && n <= need[_step] + sizeof(rest) - 16;   // a payload is allowed, and ignored
  if (ok && _step < 2) {
    memcpy(_re, d, 32);
    mixHash(d, 32);
    d += 32; n -= 32;
  }
  if (ok && _step == 1) {
    ok = dh(_e, _re) && open(_rs, d, 48) && dh(_e, _rs);
    d += 48; n -= 48;
  } else if (ok && _step == 2) {
    ok = open(_rs, d, 48) && dh(_e, _rs);
    d += 48; n -= 48;
  }
  ok = ok && open(rest, d, n);
  if (!ok) { clear(); return false; }
  if (++_step == 3) finish();
  return true;
}

void NoiseSession::finish() {
  uint8_t a[32], b[32];
  hkdf(_ck, nullptr, 0, a, b);
  memcpy(_tx, _initiator ? a : b, 32);
  memcpy(_rx, _initiator ? b : a, 32);
  sodium_memzero(a, 32);
  sodium_memzero(b, 32);
  sodium_memzero(_s, 32);
  sodium_memzero(_e, 32);
  sodium_memzero(_ck, 32);
  sodium_memzero(_k, 32);
  _state = READY;
}

// The number of the message is sent along (4 bytes): messages can get lost or overtake each other
size_t NoiseSession::encrypt(uint8_t* dest, const uint8_t* text, size_t n) {
  if (_state != READY || _tx_n == UINT32_MAX) return 0;
  uint8_t iv[12];
  nonce(iv, _tx_n);
  for (int i = 0; i < 4; i++) dest[i] = _tx_n >> (24 - i * 8);
  _tx_n++;
  crypto_aead_chacha20poly1305_ietf_encrypt(dest + 4, nullptr, text, n, nullptr, 0, nullptr, iv, _tx);
  return n + OVERHEAD;
}

int NoiseSession::decrypt(uint8_t* dest, const uint8_t* d, size_t n) {
  if (_state != READY || n < OVERHEAD) return -1;
  const uint32_t window = sizeof(_seen) * 8;
  uint32_t num = (uint32_t)d[0] << 24 | d[1] << 16 | d[2] << 8 | d[3];
  auto bit = [&](uint32_t i) -> uint8_t { return 1 << (i & 7); };
  auto byte = [&](uint32_t i) -> uint8_t& { return _seen[i % window >> 3]; };
  if (_rx_any && num <= _rx_top && (_rx_top - num >= window || (byte(num) & bit(num)))) return -1;   // seen already

  uint8_t iv[12];
  nonce(iv, num);
  if (crypto_aead_chacha20poly1305_ietf_decrypt(dest, nullptr, nullptr, d + 4, n - 4, nullptr, 0, iv, _rx) != 0) return -1;
  if (!_rx_any || num > _rx_top) {
    if (_rx_any && num - _rx_top < window) for (uint32_t i = _rx_top + 1; i != num; i++) byte(i) &= ~bit(i);
    else memset(_seen, 0, sizeof(_seen));
    _rx_top = num;
    _rx_any = true;
  }
  byte(num) |= bit(num);
  return n - OVERHEAD;
}

}
