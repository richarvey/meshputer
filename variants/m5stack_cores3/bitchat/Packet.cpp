#include "Packet.h"
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
  #include <esp_heap_caps.h>
  #include <rom/miniz.h>
#else
  #include <zlib.h>
#endif

namespace bitchat {

void* bigAlloc(size_t n) {
#ifdef ESP_PLATFORM
  return heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
#else
  return malloc(n);
#endif
}

size_t maxPayload(uint8_t type) { return type == FILE_TRANSFER || type == NOISE_ENCRYPTED ? BC_MAX_FILE : BC_MAX_PAYLOAD; }

// unpacks exactly out_len bytes
static bool unpack(const uint8_t* in, size_t n, uint8_t* out, size_t out_len, bool zlib) {
#ifdef ESP_PLATFORM
  auto d = (tinfl_decompressor*)malloc(sizeof(tinfl_decompressor));   // 11 KB, comes from PSRAM
  if (d == nullptr) return false;
  tinfl_init(d);
  size_t used = n, got = out_len;
  tinfl_status s = tinfl_decompress(d, in, &used, out, out, &got, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF | (zlib ? TINFL_FLAG_PARSE_ZLIB_HEADER : 0));
  free(d);
  return s == TINFL_STATUS_DONE && got == out_len;
#else
  z_stream z = {};
  if (inflateInit2(&z, zlib ? 15 : -15) != Z_OK) return false;
  z.next_in = (Bytef*)in;
  z.avail_in = n;
  z.next_out = out;
  z.avail_out = out_len;
  int s = inflate(&z, Z_FINISH);
  bool ok = s == Z_STREAM_END && z.total_out == out_len;
  inflateEnd(&z);
  return ok;
#endif
}

static uint32_t be(const uint8_t* p, int n) {
  uint32_t v = 0;
  while (n--) v = v << 8 | *p++;
  return v;
}

static uint8_t* putTime(uint8_t* p, uint64_t t) {
  for (int i = 7; i >= 0; i--) *p++ = t >> (i * 8);
  return p;
}

Packet::~Packet() { free(owned); }

bool Packet::parse(const uint8_t* d, size_t n) {
  if (n < 22 || (d[0] != 1 && d[0] != 2)) return false;
  bool v2 = d[0] == 2;
  type = d[1];
  ttl = d[2];
  time = (uint64_t)be(d + 3, 4) << 32 | be(d + 7, 4);
  flags = d[11];
  size_t length = v2 ? be(d + 12, 4) : be(d + 12, 2);
  size_t pos = v2 ? 16 : 14;
  if (length > n || n < pos + 8) return false;

  memcpy(from.b, d + pos, 8);
  pos += 8;
  if (flags & HAS_RECIPIENT) {
    if (n < pos + 8) return false;
    memcpy(to.b, d + pos, 8);
    directed = !to.broadcast();
    pos += 8;
  }
  if (v2 && (flags & HAS_ROUTE)) {
    if (n < pos + 1) return false;
    pos += 1 + d[pos] * 8;
  }
  size_t sig = flags & HAS_SIGNATURE ? 64 : 0;
  if (n < pos + length + sig) return false;
  frame = d;
  size = pos + length + sig;
  if (sig) signature = d + pos + length;

  payload = d + pos;
  len = length;
  if (flags & IS_COMPRESSED) {
    size_t f = v2 ? 4 : 2;
    if (length <= f) return false;
    size_t full = be(d + pos, f), packed = length - f;
    if (full == 0 || full > maxPayload(type)) return false;
    owned = (uint8_t*)bigAlloc(full);
    if (owned == nullptr) return false;
    const uint8_t* in = d + pos + f;
    bool z = packed >= 2 && (in[0] & 15) == 8 && in[0] >> 4 <= 7 && (in[0] << 8 | in[1]) % 31 == 0;
    if (!(z && unpack(in, packed, owned, full, true)) && !unpack(in, packed, owned, full, false)) return false;
    payload = owned;
    len = full;
  }
  return true;
}

void Packet::id(uint8_t dest[16]) const {
  crypto_hash_sha256_state s;
  uint8_t head[17], hash[32];
  head[0] = type;
  memcpy(head + 1, from.b, 8);
  putTime(head + 9, time);
  crypto_hash_sha256_init(&s);
  crypto_hash_sha256_update(&s, head, sizeof(head));
  crypto_hash_sha256_update(&s, payload, len);
  crypto_hash_sha256_final(&s, hash);
  memcpy(dest, hash, 16);
}

// padding of what is signed is older than that of what is sent
static size_t paddedSize(size_t n) {
  for (size_t block = 256; block <= 2048; block *= 2) if (n + 16 <= block) return block - n <= 255 ? block : n;
  return n;
}

size_t wireSize(size_t n) { return n <= 2048 ? (n + 255) & ~(size_t)255 : n; }

void pad(uint8_t* data, size_t n, size_t padded) { memset(data + n, padded - n, padded - n); }

// What is signed: the packet as its sender packed it, but without what changes on the way
static uint8_t* signedPart(const uint8_t* frame, size_t n, size_t& total) {   // n without the signature
  total = paddedSize(n);
  auto b = (uint8_t*)malloc(total);
  if (b == nullptr) return nullptr;
  memcpy(b, frame, n);
  b[2] = 0;
  b[11] &= ~(HAS_SIGNATURE | IS_SYNC_REPLY);
  pad(b, n, total);
  return b;
}

bool Packet::verify(const uint8_t key[32]) const {
  if (signature == nullptr) return false;
  size_t n;
  uint8_t* b = signedPart(frame, size - 64, n);
  if (b == nullptr) return false;
  bool ok = crypto_sign_verify_detached(signature, b, n, key) == 0;
  free(b);
  return ok;
}

size_t build(uint8_t* dest, size_t cap, uint8_t type, uint8_t ttl, uint64_t time, const PeerID& from, const PeerID* to,
             const uint8_t* payload, size_t len, const uint8_t* sign_key) {
  bool v2 = type == FILE_TRANSFER || len > 0xFFFF;
  if ((v2 ? 24 : 22) + (to ? 8 : 0) + len + (sign_key ? 64 : 0) > cap) return 0;
  uint8_t* p = dest;
  *p++ = v2 ? 2 : 1;
  *p++ = type;
  *p++ = ttl;
  p = putTime(p, time);
  *p++ = to ? HAS_RECIPIENT : 0;
  if (v2) { *p++ = len >> 24; *p++ = len >> 16; }
  *p++ = len >> 8;
  *p++ = len;
  memcpy(p, from.b, 8);
  p += 8;
  if (to) { memcpy(p, to->b, 8); p += 8; }
  if (len) memcpy(p, payload, len);
  p += len;
  if (sign_key) {
    size_t n;
    uint8_t* b = signedPart(dest, p - dest, n);
    if (b == nullptr) return 0;
    crypto_sign_detached(p, nullptr, b, n, sign_key);
    free(b);
    dest[11] |= HAS_SIGNATURE;
    p += 64;
  }
  return p - dest;
}

bool Announcement::parse(const uint8_t* d, size_t n) {
  int have = 0;
  for (size_t i = 0; i + 2 <= n; ) {
    uint8_t t = d[i], l = d[i + 1];
    const uint8_t* v = d + i + 2;
    i += 2 + l;
    if (i > n) return false;
    if (t == 1) {
      size_t k = l < sizeof(nick) ? l : sizeof(nick) - 1;
      memcpy(nick, v, k);
      nick[k] = 0;
      have |= 1;
    } else if (t == 2 && l == 32) {
      memcpy(noise_key, v, 32);
      have |= 2;
    } else if (t == 3 && l == 32) {
      memcpy(sign_key, v, 32);
      have |= 4;
    }
  }
  return have == 7;
}

size_t buildAnnouncement(uint8_t* dest, const char* nick, const uint8_t noise_key[32], const uint8_t sign_key[32]) {
  uint8_t* p = dest;
  auto put = [&](uint8_t t, const void* v, uint8_t l) { *p++ = t; *p++ = l; memcpy(p, v, l); p += l; };
  size_t n = strlen(nick);
  put(1, nick, n > 255 ? 255 : n);
  put(2, noise_key, 32);
  put(3, sign_key, 32);
  static const uint8_t caps[] = { CAN_PRIVATE_FILES & 0xFF, CAN_PRIVATE_FILES >> 8 };
  put(5, caps, sizeof(caps));
  return p - dest;
}

PeerID peerOf(const uint8_t noise_key[32]) {
  uint8_t h[32];
  PeerID id;
  crypto_hash_sha256(h, noise_key, 32);
  memcpy(id.b, h, 8);
  return id;
}

bool File::parse(const uint8_t* d, size_t n) {
  auto copy = [](char* dest, size_t size, const uint8_t* v, size_t l) {
    if (l >= size) l = 0;   // not usable when cut off
    memcpy(dest, v, l);
    dest[l] = 0;
  };
  for (size_t i = 0; i + 3 <= n; ) {
    uint8_t t = d[i++];
    size_t head = 2, l = be(d + i, 2);
    if (t == 4 && i + 4 <= n && be(d + i, 4) <= n - i - 4) { head = 4; l = be(d + i, 4); }
    const uint8_t* v = d + i + head;
    if (l > n - i - head) return false;
    i += head + l;
    if (t == 1) copy(name, sizeof(name), v, l);
    else if (t == 3) copy(mime, sizeof(mime), v, l);
    else if (t == 4) { if (data) return false; data = v; len = l; }
  }
  return data != nullptr && len > 0;
}

size_t File::build(uint8_t* dest) const {
  uint8_t* p = dest;
  auto put = [&](uint8_t t, const void* v, size_t l) { *p++ = t; *p++ = l >> 8; *p++ = l; memcpy(p, v, l); p += l; };
  const uint8_t size[4] = { (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len };
  put(1, name, strlen(name));
  put(2, size, 4);
  put(3, mime, strlen(mime));
  *p++ = 4;
  memcpy(p, size, 4);
  memcpy(p + 4, data, len);
  return p + 4 + len - dest;
}

bool fileID(char dest[40], const PeerID& from, const PeerID& to, const char* name) {
  bool voice = strncmp(name, "voice_", 6) == 0;
  if ((!voice && strncmp(name, "img_", 4)) || strchr(name, '/')) return false;
  const char* dot = strrchr(name, '.');
  if (dot == nullptr || (voice ? strcasecmp(dot, ".m4a") != 0 : strcasecmp(dot, ".jpg") && strcasecmp(dot, ".jpeg"))) return false;
  const char* last = dot;
  while (last > name && last[-1] != '_') last--;
  int n = dot - last, hex = 0, dash = 0;
  for (const char* c = last; c < dot; c++) {
    if (strchr("0123456789abcdefABCDEF", *c)) hex++;
    else if (*c == '-' && (c - last == 8 || c - last == 13 || c - last == 18 || c - last == 23)) dash++;
    else return false;
  }
  if (!(n == 36 && hex == 32 && dash == 4) && !(voice && last == name + 6 && n == 16 && hex == 16)) return false;

  crypto_hash_sha256_state s;
  crypto_hash_sha256_init(&s);
  auto add = [&](const void* v, size_t l) { crypto_hash_sha256_update(&s, (const uint8_t*)v, l); };
  auto field = [&](const char* v) {
    size_t l = strlen(v);
    const uint8_t size[4] = { 0, 0, (uint8_t)(l >> 8), (uint8_t)l };
    add(size, 4);
    add(v, l);
  };
  char who[17];
  add("bitchat-private-media-message-v1", 32);
  field(sodium_bin2hex(who, sizeof(who), from.b, 8));
  field(sodium_bin2hex(who, sizeof(who), to.b, 8));
  field(name);
  uint8_t h[32];
  crypto_hash_sha256_final(&s, h);
  strcpy(dest, "media-");
  sodium_bin2hex(dest + 6, 33, h, 16);
  return true;
}

bool Fragment::parse(const uint8_t* p, size_t n) {
  if (n <= HEADER) return false;
  memcpy(id, p, 8);
  index = p[8] << 8 | p[9];
  total = p[10] << 8 | p[11];
  type = p[12];
  data = p + HEADER;
  len = n - HEADER;
  return index < total && type != FRAGMENT;
}

bool SyncRequest::parse(const uint8_t* d, size_t n) {
  int have = 0;
  types = 3;   // announcements and messages
  for (size_t i = 0; i + 3 <= n; ) {
    uint8_t t = d[i];
    size_t l = d[i + 1] << 8 | d[i + 2];
    const uint8_t* v = d + i + 3;
    i += 3 + l;
    if (i > n) return false;
    if (t == 1 && l == 1) { p = v[0]; have |= 1; }
    else if (t == 2 && l == 4) { m = be(v, 4); have |= 2; }
    else if (t == 3) { data = v; len = l; have |= 4; }
    else if (t == 4 && l >= 1 && l <= 8) { types = 0; for (size_t k = 0; k < l && k < 4; k++) types |= (uint32_t)v[k] << (k * 8); }
  }
  return have == 7 && p >= 1 && p <= 32 && m > 0;
}

uint64_t SyncRequest::bucket(const uint8_t packet_id[16]) const {
  uint8_t h[32];
  crypto_hash_sha256(h, packet_id, 16);
  uint64_t x = ((uint64_t)be(h, 4) << 32 | be(h + 4, 4)) & 0x7FFFFFFFFFFFFFFFull;
  x %= m;
  return x ? x : 1;
}

size_t buildSyncRequest(uint8_t* dest, uint8_t types) {
  static const uint8_t all[] = { 1, 0, 1, 7,  2, 0, 4, 0, 0, 0, 1,  3, 0, 0,  4, 0, 1 };   // nothing on the list
  memcpy(dest, all, sizeof(all));
  dest[sizeof(all)] = types;
  return sizeof(all) + 1;
}

}
