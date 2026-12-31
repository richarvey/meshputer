#include "Mesh.h"
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>

namespace bitchat {

#define SECOND            1000
#define MINUTE            60000
#define NEAR_TIME         (3 * MINUTE)         // as the phones do
#define ANNOUNCE_EVERY    (12 * SECOND)
#define MAX_AGE_ANNOUNCE  (10 * MINUTE)
#define MAX_AGE_TEXT      (6 * 60 * MINUTE)
#define MAX_AGE_FILE      (15 * MINUTE)
#define MAX_AHEAD         (2 * MINUTE)
#define CLOCK_TOLERANCE   (60 * SECOND)
#define SHAKE_TIMEOUT     (8 * SECOND)
#define REKEY_TIME        (50 * MINUTE)        // phones give up a connection after an hour
#define REKEY_MESSAGES    900
#define GIVE_UP_AFTER     (2 * MINUTE)         // on a private message
#define FILE_TRIES        3
#define FRAGMENT_EVERY    25                   // ms, as the phones do. Faster, and some get lost
#define PART_TIMEOUT      (30 * SECOND)

// what is inside an encrypted packet
enum Secret : uint8_t { S_TEXT = 0x01, S_READ = 0x02, S_DELIVERED = 0x03, S_FILE_OLD = 0x09, S_FILE = 0x20, S_PEER_STATE = 0x21 };

template <size_t N> static void copyText(char (&dest)[N], const char* s) {   // does not cut a UTF-8 character in half
  size_t n = strnlen(s, N - 1);
  if (s[n]) while (n && (s[n] & 0xC0) == 0x80) n--;
  memcpy(dest, s, n);
  dest[n] = 0;
}

static void shortHash(uint8_t dest[8], const PeerID& who, const char* id) {
  crypto_hash_sha256_state s;
  uint8_t h[32];
  crypto_hash_sha256_init(&s);
  crypto_hash_sha256_update(&s, who.b, 8);
  crypto_hash_sha256_update(&s, (const uint8_t*)id, strlen(id));
  crypto_hash_sha256_final(&s, h);
  memcpy(dest, h, 8);
}

// ------------------------------------------------ setup ------------------------------------------------

void Mesh::begin(Port& port, Listener& listener, const uint8_t noise_key[32], const uint8_t sign_seed[32], const char* nick) {
  if (_port) {
    for (auto& a : _parts) drop(a);
    for (auto& t : _transfers) if (t.used) free(t.frame);
    for (auto& o : _out) if (o.used) release(o);
  }
  memset((void*)this, 0, sizeof(*this));
  _port = &port;
  _listener = &listener;
  memcpy(_noise_sk, noise_key, 32);
  crypto_scalarmult_base(_noise_pk, _noise_sk);
  crypto_sign_seed_keypair(_sign_pk, _sign_sk, sign_seed);
  _id = peerOf(_noise_pk);
  copyText(_nick, nick);
  for (auto& l : _links) l.peer = -1;
}

void Mesh::setNick(const char* nick, uint32_t ms) {
  copyText(_nick, nick);
  _next_announce = ms;
}

const Mesh::Peer* Mesh::find(const PeerID& id) const {
  for (auto& p : _peers) if (p.used && p.id == id) return &p;
  return nullptr;
}

Mesh::Peer* Mesh::get(const PeerID& id) { return (Peer*)find(id); }

Mesh::Peer* Mesh::add(const PeerID& id) {
  Peer* slot = nullptr;
  for (auto& p : _peers) {
    if (!p.used) { slot = &p; break; }
    if (p.near || p.num_unread) continue;
    if (slot == nullptr || (int32_t)(p.seen - slot->seen) < 0) slot = &p;
  }
  if (slot == nullptr) return nullptr;   // a crowd
  memset((void*)slot, 0, sizeof(*slot));
  slot->used = true;
  slot->id = id;
  slot->link = -1;
  slot->seen = _ms;
  return slot;
}

int Mesh::numNear() const {
  int n = 0;
  for (auto& p : _peers) n += p.used && p.near;
  return n;
}

int Mesh::linkedPeer(int link) const { return link >= 0 && link < MAX_LINKS && _links[link].up ? _links[link].peer : -1; }

// ------------------------------------------------ links ------------------------------------------------

void Mesh::linkUp(int link, size_t max_packet) {
  if (link < 0 || link >= MAX_LINKS) return;
  if (_links[link].up) linkDown(link);
  _links[link] = { true, max_packet, -1 };
  announce(link);
}

void Mesh::linkDown(int link) {
  if (link < 0 || link >= MAX_LINKS || !_links[link].up) return;
  int i = _links[link].peer;
  _links[link] = { false, 0, -1 };
  for (auto& t : _transfers) t.on[link] = t.on[link] && t.next[link] >= t.total;   // what was finished counts
  if (i < 0) return;
  _peers[i].link = -1;
  for (int k = 0; k < MAX_LINKS; k++) if (_links[k].up && _links[k].peer == i) _peers[i].link = k;
  _listener->onPeers();
}

void Mesh::bind(Peer& p, int link) {
  if (link < 0 || !_links[link].up) return;
  int i = &p - _peers;
  if (_links[link].peer == i) return;
  if (_links[link].peer >= 0 && _peers[_links[link].peer].link == link) _peers[_links[link].peer].link = -1;
  _links[link].peer = i;
  p.link = link;
  _listener->onPeers();
}

// ------------------------------------------------ sending ------------------------------------------------

// packets are told apart by their time, among other things
uint64_t Mesh::stamp() {
  uint64_t t = time();
  if (t <= _last_time && _last_time - t < SECOND) t = _last_time + 1;
  return _last_time = t;
}

/**
 *  Sends a packet over all links, or some.
 *  \param frame   has to have room for the padding
 *  \param only    this link, or -1
 *  \param except  not this link, or -1
 */
void Mesh::emit(uint8_t* frame, size_t n, int only, int except, bool padded) {
  size_t full = padded ? wireSize(n) : n, small = SIZE_MAX;
  if (full > n && full <= BC_MAX_FRAME) pad(frame, n, full); else full = n;
  for (int i = 0; i < MAX_LINKS; i++) {
    const Link& l = _links[i];
    if (!l.up || i == except || (only >= 0 && i != only)) continue;
    if (full <= l.max) _port->send(i, frame, full);
    else if (n <= l.max) _port->send(i, frame, n);
    else if (l.max < small) small = l.max;
  }
  if (small == SIZE_MAX || frame[1] == FRAGMENT) return;

  // too long for some
  Packet p;
  const size_t overhead = 22 + 8 + Fragment::HEADER;
  if (small < overhead + 32 || !p.parse(frame, n)) return;
  size_t step = small - overhead;
  if (step > 469) step = 469;
  int total = (n + step - 1) / step;
  randombytes_buf(_part, 8);
  for (int k = 0; k < total; k++) {
    size_t from = k * step, len = n - from < step ? n - from : step;
    _part[8] = k >> 8;
    _part[9] = k;
    _part[10] = total >> 8;
    _part[11] = total;
    _part[12] = p.type;
    memcpy(_part + Fragment::HEADER, frame + from, len);
    size_t size = build(_frag, sizeof(_frag), FRAGMENT, p.ttl, p.time, p.from, p.directed ? &p.to : nullptr, _part, Fragment::HEADER + len, nullptr);
    for (int i = 0; i < MAX_LINKS; i++) {
      const Link& l = _links[i];
      if (l.up && i != except && (only < 0 || i == only) && n > l.max) _port->send(i, _frag, size);
    }
  }
}

void Mesh::relay(const Packet& p, int from) {
  if (p.ttl < 2 || p.size > BC_MAX_FRAME) return;
  int links = 0, only = -1;
  for (int i = 0; i < MAX_LINKS; i++) links += _links[i].up && i != from;
  if (links == 0) return;
  if (p.directed) {
    Peer* to = get(p.to);
    if (to && to->link >= 0) only = to->link;
    if (only == from && from >= 0) return;
  }
  memcpy(_relay, p.frame, p.size);
  _relay[2] = p.ttl - 1;
  emit(_relay, p.size, only, from, p.type == NOISE_ENCRYPTED || p.type == NOISE_HANDSHAKE);
}

void Mesh::announce(int link) {
  uint8_t payload[sizeof(_nick) + 70];
  size_t n = buildAnnouncement(payload, _nick, _noise_pk, _sign_pk);
  n = build(_tx, sizeof(_tx), ANNOUNCE, BC_TTL, stamp(), _id, nullptr, payload, n, _sign_sk);
  emit(_tx, n, link, -1, false);
}

// on the link only, and answered with packets marked as such
void Mesh::requestSync(Peer& p, int link) {
  uint8_t payload[24];
  size_t n = buildSyncRequest(payload, 3);
  n = build(_tx, sizeof(_tx), REQUEST_SYNC, 0, stamp(), _id, &p.id, payload, n, _sign_sk);
  p.synced_at = _ms;
  emit(_tx, n, link, -1, false);
}

void Mesh::sendTo(Peer& p, uint8_t type, const uint8_t* payload, size_t n) {
  n = build(_tx, sizeof(_tx), type, BC_TTL, stamp(), _id, &p.id, payload, n, nullptr);
  if (n) emit(_tx, n, p.link, -1, true);
}

bool Mesh::sendSecret(Peer& p, uint8_t kind, const uint8_t* data, size_t n) {
  uint8_t clear[MAX_TEXT + 64], secret[sizeof(clear) + NoiseSession::OVERHEAD];
  if (n + 1 > sizeof(clear)) return false;
  clear[0] = kind;
  memcpy(clear + 1, data, n);
  n = p.noise.encrypt(secret, clear, n + 1);
  if (n) sendTo(p, NOISE_ENCRYPTED, secret, n);
  return n > 0;
}

void Mesh::say(const char* text) {
  size_t len = strlen(text);
  if (len > MAX_TEXT) len = MAX_TEXT;
  size_t n = build(_tx, sizeof(_tx), MESSAGE, BC_TTL, stamp(), _id, nullptr, (const uint8_t*)text, len, _sign_sk);
  if (n == 0) return;
  Packet p;
  if (p.parse(_tx, n)) { seenBefore(p); store(p); }
  emit(_tx, n, -1, -1, false);
}

void Mesh::leave() {
  size_t n = build(_tx, sizeof(_tx), LEAVE, BC_TTL, stamp(), _id, nullptr, nullptr, 0, _sign_sk);
  emit(_tx, n, -1, -1, false);
}

// ------------------------------------------------ private messages ------------------------------------------------

uint32_t Mesh::tell(const PeerID& to, const char* text) {
  Peer* p = get(to);
  if (p == nullptr || strlen(text) > MAX_TEXT) return 0;
  Outgoing* o = nullptr;
  for (auto& x : _out) if (!x.used) { o = &x; break; }
  if (o == nullptr) return 0;
  uint8_t r[16];
  randombytes_buf(r, sizeof(r));
  o->used = true;
  o->state = WAITING;
  o->to = to;
  o->ref = ++_last_ref;
  o->next = o->made = _ms;
  o->tries = 0;
  snprintf(o->id, sizeof(o->id), "%02X%02X%02X%02X-%02X%02X-4%01X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", r[0], r[1], r[2], r[3], r[4], r[5],
           r[6] & 15, r[7], (r[8] & 0x3F) | 0x80, r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
  strcpy(o->text, text);
  p->tries = 0;
  return o->ref;   // sent in loop(), so that the caller knows this before the first report
}

void Mesh::report(Outgoing& o, Delivery state) {
  if (o.state == state) return;
  o.state = state;
  uint32_t ref = o.ref;
  if (state >= READ) release(o);
  else if (state == DELIVERED) { free(o.file); o.file = nullptr; }
  _listener->onDelivery(ref, state);
}

void Mesh::outbox() {
  for (auto& o : _out) {
    if (!o.used || !due(o.next)) continue;
    if (o.state == DELIVERED) {   // it may still be read, but do not wait for ever
      release(o);
      continue;
    }
    if (o.sending) continue;
    bool was_sent = o.file && o.state == SENT;
    if (was_sent && (o.tries >= FILE_TRIES || since(o.made) > GIVE_UP_AFTER)) { release(o); continue; }   // stays "sent": some apps do not confirm files
    Peer* p = get(o.to);
    if (p == nullptr || since(o.made) > GIVE_UP_AFTER) { report(o, FAILED); continue; }
    if (p->noise.state() != NoiseSession::READY) {
      if (p->next.state() == NoiseSession::HANDSHAKE && since(p->next_at) < SHAKE_TIMEOUT) continue;
      if (p->tries >= 6) { report(o, FAILED); continue; }
      p->tries++;
      shake(*p);
      continue;
    }
    if (o.file) { sendFile(o, *p); continue; }
    if (o.tries >= 6) { report(o, FAILED); continue; }
    if ((o.tries == 3 || o.tries == 5) && p->next.state() == NoiseSession::NONE) shake(*p);   // perhaps they lost the keys
    uint8_t data[MAX_TEXT + 48];
    size_t a = strlen(o.id), b = strlen(o.text);
    data[0] = 0;
    data[1] = a;
    memcpy(data + 2, o.id, a);
    data[2 + a] = 1;
    data[3 + a] = b;
    memcpy(data + 4 + a, o.text, b);
    if (!sendSecret(*p, S_TEXT, data, 4 + a + b)) { p->noise.clear(); continue; }
    o.tries++;
    o.next = _ms + (o.tries == 1 ? 6 : 12) * SECOND;
    if (o.state == WAITING) report(o, SENT);
  }
}

// ------------------------------------------------ files ------------------------------------------------

void Mesh::release(Outgoing& o) {
  free(o.file);
  o.file = nullptr;
  o.used = false;
}

uint32_t Mesh::say(const File& file) {
  if (file.len > MAX_SEND) return 0;
  size_t n = file.size(), cap = n + 120;
  auto payload = (uint8_t*)bigAlloc(n), frame = (uint8_t*)bigAlloc(cap);
  size_t size = 0;
  if (payload && frame) size = build(frame, cap, FILE_TRANSFER, BC_TTL, stamp(), _id, nullptr, payload, file.build(payload), _sign_sk);
  free(payload);
  uint32_t ref = ++_last_ref;
  if (size && start(ref, frame, size, nullptr)) return ref;
  free(frame);
  return 0;
}

uint32_t Mesh::tell(const PeerID& to, const File& file) {
  Peer* p = get(to);
  Outgoing* o = nullptr;
  for (auto& x : _out) if (!x.used) { o = &x; break; }
  if (p == nullptr || o == nullptr || file.len > MAX_SEND) return 0;
  auto data = (uint8_t*)bigAlloc(1 + file.size());
  if (data == nullptr) return 0;
  memset((void*)o, 0, sizeof(*o));
  if (!fileID(o->id, _id, to, file.name)) { free(data); return 0; }
  o->file = data;
  data[0] = S_FILE;
  o->file_len = 1 + file.build(data + 1);
  o->used = true;
  o->state = WAITING;
  o->to = to;
  o->ref = ++_last_ref;
  o->next = o->made = _ms;
  p->tries = 0;
  return o->ref;   // sent in loop(), so that the caller knows this before the first report
}

void Mesh::sendFile(Outgoing& o, Peer& p) {
  if (!p.proven) {   // everybody who can receive files says so right after the handshake
    if (since(p.noise_at) > 8 * SECOND && since(o.made) > 8 * SECOND) report(o, FAILED);
    return;
  }
  if (!(p.can & CAN_PRIVATE_FILES) || o.tries >= FILE_TRIES + 1) { report(o, FAILED); return; }
  size_t n = o.file_len + NoiseSession::OVERHEAD, cap = n + 40;
  auto secret = (uint8_t*)bigAlloc(n), frame = (uint8_t*)bigAlloc(cap);
  size_t size = 0;
  if (secret && frame && (n = p.noise.encrypt(secret, o.file, o.file_len))) size = build(frame, cap, NOISE_ENCRYPTED, BC_TTL, stamp(), _id, &p.id, secret, n, nullptr);
  free(secret);
  if (size && start(o.ref, frame, size, &p)) {
    o.sending = true;
    o.tries++;
    return;
  }
  free(frame);
  o.next = _ms + 2 * SECOND;
}

// \param frame  is kept if this succeeds
bool Mesh::start(uint32_t ref, uint8_t* frame, size_t n, const Peer* to) {
  Transfer* t = nullptr;
  for (auto& x : _transfers) if (!x.used) { t = &x; break; }
  if (t == nullptr) return false;
  memset((void*)t, 0, sizeof(*t));
  size_t small = SIZE_MAX;
  for (int i = 0; i < MAX_LINKS; i++) {
    if (!_links[i].up || (to && to->link >= 0 && i != to->link)) continue;
    if (to == nullptr && _links[i].peer >= 0 && _peers[_links[i].peer].link != i) continue;   // connected twice
    t->on[i] = true;
    t->due[i] = _ms;
    if (_links[i].max < small) small = _links[i].max;
  }
  const size_t overhead = 22 + 8 + Fragment::HEADER;
  if (small == SIZE_MAX || small < overhead + 32) return false;
  t->step = small - overhead < 469 ? small - overhead : 469;
  size_t total = (n + t->step - 1) / t->step;
  if (total > 0xFFFF) return false;
  t->used = true;
  t->ref = ref;
  t->frame = frame;
  t->size = n;
  t->total = total;
  t->type = frame[1];
  t->time = _last_time;
  t->directed = to != nullptr;
  if (to) t->to = to->id;
  randombytes_buf(t->id, 8);
  return true;
}

void Mesh::end(Transfer& t, bool ok) {
  free(t.frame);
  t.used = false;
  if (!t.directed) { _listener->onDelivery(t.ref, ok ? SENT : FAILED); return; }
  for (auto& o : _out) {
    if (!o.used || o.ref != t.ref) continue;
    o.sending = false;
    if (ok) {
      o.next = _ms + (o.tries >= FILE_TRIES ? 60 : 10) * SECOND;   // again without a confirmation. They recognise it by its name
      if (o.state == WAITING) report(o, SENT);
    } else if (o.state < DELIVERED) {
      o.next = _ms + SECOND;

    }
    break;
  }
}

void Mesh::transfers() {
  for (auto& t : _transfers) {
    if (!t.used) continue;
    bool any = false, busy = false;
    for (int i = 0; i < MAX_LINKS; i++) {
      if (!t.on[i]) continue;
      any = true;
      if ((int32_t)(_ms - t.due[i]) > 100) t.due[i] = _ms - 100;   // held up, do not catch up all at once
      while (t.next[i] < t.total && due(t.due[i]) && _port->waiting(i) < 8) {
        size_t from = t.next[i] * t.step, len = t.size - from < t.step ? t.size - from : t.step;
        memcpy(_part, t.id, 8);
        _part[8] = t.next[i] >> 8;
        _part[9] = t.next[i];
        _part[10] = t.total >> 8;
        _part[11] = t.total;
        _part[12] = t.type;
        memcpy(_part + Fragment::HEADER, t.frame + from, len);
        size_t n = build(_frag, sizeof(_frag), FRAGMENT, BC_TTL, t.time, _id, t.directed ? &t.to : nullptr, _part, Fragment::HEADER + len, nullptr);
        if (!_port->send(i, _frag, n)) break;
        t.next[i]++;
        t.due[i] += FRAGMENT_EVERY;
      }
      busy = busy || t.next[i] < t.total;
    }
    if (!busy) end(t, any);
  }
}

int Mesh::progress(uint32_t ref) const {
  for (auto& t : _transfers) {
    if (!t.used || t.ref != ref) continue;
    int least = 100;
    for (int i = 0; i < MAX_LINKS; i++) if (t.on[i] && t.next[i] * 100 / t.total < least) least = t.next[i] * 100 / t.total;
    return least;
  }
  return -1;
}

// Tells them what we can do and which key we sign with. Only this proves it, anybody can write announcements
void Mesh::prove(Peer& p) {
  uint8_t d[7 + 32] = { 1, 1, 2, CAN_PRIVATE_FILES & 0xFF, CAN_PRIVATE_FILES >> 8, 2, 32 };
  memcpy(d + 7, _sign_pk, 32);
  p.proofs++;
  sendSecret(p, S_PEER_STATE, d, sizeof(d));
}

void Mesh::onSecretFile(Peer& p, const uint8_t* data, size_t n, uint64_t time) {
  File f;
  if (!f.parse(data, n)) return;
  char id[40];
  uint8_t h[32];
  bool unique = fileID(id, p.id, _id, f.name);
  if (unique) {
    sendSecret(p, S_DELIVERED, (const uint8_t*)id, strlen(id));
    shortHash(h, p.id, id);
  } else {
    crypto_hash_sha256(h, data, n);
  }
  if (!remember(_recent_msg, 64, _next_msg, h)) return;
  if (unique && p.num_unread < 8) strcpy(p.unread[p.num_unread++], id);
  _listener->onFile(p.id, p.nick, f, time, true);
}

void Mesh::onPublicFile(const Packet& p, bool& pass) {
  int64_t age = time() - p.time;
  Peer* from = get(p.from);
  File f;
  if (p.directed || age > (int64_t)MAX_AGE_FILE || age < -(int64_t)MAX_AHEAD || !p.verify(from->sign_key)) { pass = false; return; }
  from->seen = _ms;
  if (f.parse(p.payload, p.len)) _listener->onFile(from->id, from->nick, f, p.time, false);
}

void Mesh::read(const PeerID& from) {
  Peer* p = get(from);
  if (p == nullptr || !p->num_unread || !p->secure()) return;
  for (int i = 0; i < p->num_unread; i++) sendSecret(*p, S_READ, (const uint8_t*)p->unread[i], strlen(p->unread[i]));
  p->num_unread = 0;
}

void Mesh::shake(Peer& p) {
  p.next.start(true, _noise_sk, _noise_pk);
  p.next_at = _ms;
  uint8_t m[NoiseSession::MAX_HANDSHAKE];
  size_t n = p.next.writeHandshake(m);
  if (n) sendTo(p, NOISE_HANDSHAKE, m, n);
}

void Mesh::onHandshake(const Packet& pkt) {
  Peer* p = get(pkt.from);
  if (p == nullptr) return;    // not introduced yet
  NoiseSession& s = p->next;
  if (pkt.len == 32) {         // they start
    bool ours = s.state() == NoiseSession::HANDSHAKE && s.initiator() && since(p->next_at) < SHAKE_TIMEOUT;
    if (ours && !(_id > p->id)) return;   // both started: the smaller ID goes ahead
    s.start(false, _noise_sk, _noise_pk);
    p->next_at = _ms;
  }
  if (!s.readHandshake(pkt.payload, pkt.len)) return;
  if (s.myTurn()) {
    uint8_t m[NoiseSession::MAX_HANDSHAKE];
    size_t n = s.writeHandshake(m);
    if (n) sendTo(*p, NOISE_HANDSHAKE, m, n);
  }
  if (s.state() == NoiseSession::READY) shaken(*p);
}

void Mesh::shaken(Peer& p) {
  bool genuine = memcmp(p.next.remoteKey(), p.noise_key, 32) == 0;
  if (genuine) {
    p.noise = p.next;
    p.noise_at = _ms;
    p.tries = p.bad = p.proofs = 0;
    p.proven = false;
    prove(p);
    for (auto& t : _transfers) if (t.used && t.directed && t.to == p.id) end(t, false);
    for (auto& o : _out) if (o.used && o.state < DELIVERED && o.to == p.id) { o.next = _ms; if (!o.file) o.tries = 0; }   // nothing sent before can be read any more
  }
  p.next.clear();
  if (genuine) _listener->onPeers();
}

void Mesh::onEncrypted(const Packet& pkt) {
  Peer* p = get(pkt.from);
  if (p == nullptr || pkt.len < NoiseSession::OVERHEAD + 1) return;
  auto clear = (uint8_t*)(pkt.len > 1024 ? bigAlloc(pkt.len) : malloc(pkt.len));
  if (clear == nullptr) return;
  int n = p->noise.decrypt(clear, pkt.payload, pkt.len);
  if (n < 1) {
    free(clear);
    // They use new keys, but the last step to get to these did not arrive? Then do not wait for it any longer
    int32_t patience = p->next.initiator() ? SHAKE_TIMEOUT : 1 * SECOND;
    bool shaking = p->next.state() == NoiseSession::HANDSHAKE && since(p->next_at) < patience;
    bool lost = p->next.state() == NoiseSession::HANDSHAKE && !shaking;
    if (shaking || (!lost && p->secure() && ++p->bad < 3)) return;
    if (p->tried_at && since(p->tried_at) < 5 * SECOND) return;
    p->tried_at = _ms;
    p->bad = 0;
    shake(*p);
    return;
  }
  p->bad = 0;
  p->seen = _ms;
  const uint8_t* d = clear + 1;
  n--;

  if (clear[0] == S_TEXT) {
    char id[40] = "";
    char* text = nullptr;
    for (int i = 0; i + 2 <= n; ) {
      int t = d[i], head = t == 2 ? 3 : 2, l = t == 2 ? (i + 3 <= n ? d[i + 1] << 8 | d[i + 2] : n) : d[i + 1];
      if (t > 2 || i + head + l > n) break;
      if (t == 0 && l < (int)sizeof(id)) { memcpy(id, d + i + head, l); id[l] = 0; }
      if (t && text == nullptr && (text = (char*)malloc(l + 1))) { memcpy(text, d + i + head, l); text[l] = 0; }
      i += head + l;
    }
    if (id[0] && text) {
      sendSecret(*p, S_DELIVERED, (const uint8_t*)id, strlen(id));
      uint8_t h[8];
      shortHash(h, p->id, id);
      bool note = strncmp(text, "[FAVORITED]", 11) == 0 || strncmp(text, "[UNFAVORITED]", 13) == 0;   // between the apps
      if (remember(_recent_msg, 64, _next_msg, h) && !note) {
        if (p->num_unread < 8) strcpy(p->unread[p->num_unread++], id);
        _listener->onText(p->id, p->nick, text, pkt.time, true, false);
      }
    }
    free(text);
  } else if (clear[0] == S_FILE || clear[0] == S_FILE_OLD) {
    onSecretFile(*p, d, n, pkt.time);
  } else if (clear[0] == S_PEER_STATE && n && d[0] == 1) {
    uint32_t can = 0;
    bool key = false;
    for (int i = 1; i + 2 <= n && i + 2 + d[i + 1] <= n; i += 2 + d[i + 1]) {
      if (d[i] == 1) for (int k = 0; k < d[i + 1] && k < 4; k++) can |= (uint32_t)d[i + 2 + k] << (k * 8);
      if (d[i] == 2 && d[i + 1] == 32) key = memcmp(d + i + 2, p->sign_key, 32) == 0;
    }
    if (key) {
      p->can = can;
      p->proven = true;
      for (auto& o : _out) if (o.used && o.file && o.to == p->id && o.state == WAITING) o.next = _ms;
    }
    if (p->proofs < 3) prove(*p);   // they may not have had the keys yet when we did
  } else if (clear[0] == S_DELIVERED || clear[0] == S_READ) {
    for (auto& o : _out) {
      if (!o.used || !(o.to == p->id) || (int)strlen(o.id) != n || memcmp(o.id, d, n)) continue;
      o.next = _ms + 30 * MINUTE;
      report(o, clear[0] == S_READ ? READ : DELIVERED);
      break;
    }
  }
  free(clear);
}

// ------------------------------------------------ receiving ------------------------------------------------

bool Mesh::remember(uint8_t (*list)[8], int size, int& next, const uint8_t* id) {
  for (int i = 0; i < size; i++) if (memcmp(list[i], id, 8) == 0) return false;
  memcpy(list[next], id, 8);
  next = (next + 1) % size;
  return true;
}

bool Mesh::seenBefore(const Packet& p) {
  uint8_t id[16];
  p.id(id);
  return !remember(_recent, RECENT, _next_recent, id);
}

void Mesh::receive(int link, const uint8_t* data, size_t n) {
  Packet p;
  if (link < 0 || link >= MAX_LINKS || !_links[link].up || !p.parse(data, n)) return;
  handle(p, link, false);
}

/** \param whole  put together from fragments, which have been passed on already */
void Mesh::handle(const Packet& p, int link, bool whole) {
  if (p.from == _id) return;
  bool to_me = p.directed && p.to == _id, pass = !to_me && !whole;
  bool needs_sender = p.type == MESSAGE || p.type == LEAVE || p.type == REQUEST_SYNC || p.type == FILE_TRANSFER || (to_me && p.type == NOISE_HANDSHAKE);
  if (needs_sender && get(p.from) == nullptr) return;   // not introduced yet. May come again, so it does not count as seen
  if (seenBefore(p)) {
    // their announcement can arrive through others first
    Peer* known = p.type == ANNOUNCE && p.ttl == BC_TTL && !whole ? get(p.from) : nullptr;
    if (known && known->announced == p.time) bind(*known, link);
    return;
  }
  switch (p.type) {
    case ANNOUNCE:        pass = onAnnounce(p, whole ? -1 : link) && pass; break;
    case MESSAGE:         pass = !p.directed && onMessage(p) && pass; break;
    case LEAVE: {
      Peer* from = get(p.from);
      pass = from && p.verify(from->sign_key) && p.time > from->announced && pass;
      if (pass && from->near) { from->near = false; _listener->onPeers(); }
      break;
    }
    case FILE_TRANSFER:   onPublicFile(p, pass); break;   // to one person they have to be encrypted
    case NOISE_HANDSHAKE: if (to_me) onHandshake(p); break;
    case NOISE_ENCRYPTED: if (to_me) onEncrypted(p); break;
    case REQUEST_SYNC:    if (to_me || !p.directed) onSyncRequest(p, link); pass = false; break;
    case FRAGMENT:        if (!whole && (to_me || !p.directed)) onFragment(p, link); break;
    default: break;       // unknown to us, but perhaps not to others
  }
  if (pass) relay(p, link);
}

bool Mesh::onAnnounce(const Packet& p, int link) {
  Announcement a;
  if (!a.parse(p.payload, p.len) || !(peerOf(a.noise_key) == p.from) || !p.verify(a.sign_key)) return false;
  Peer* peer = get(p.from);
  if (peer && (memcmp(peer->sign_key, a.sign_key, 32) || memcmp(peer->noise_key, a.noise_key, 32))) return false;

  // Too old or too new packets are ignored by all devices. If our clock is wrong go by theirs
  bool direct = p.ttl == BC_TTL && link >= 0;
  int64_t ahead = p.time - time();
  uint64_t off = ahead < 0 ? -ahead : ahead;
  if (direct) {
    if (off <= CLOCK_TOLERANCE) {
      _agreed = _ms | 1;
      _differs = 0;
    } else if (_differs == 0) {
      _differs = _ms | 1;
    }
    // At first a later time is right: clocks that were not set are behind. Otherwise only if it stays like this,
    // because the other one may well be about to go by ours
    if (off > CLOCK_TOLERANCE && ((_agreed == 0 && ahead > 0) || (since(_differs) > 30 * SECOND && (_agreed == 0 || since(_agreed) > MINUTE)))) {
      _offset += ahead;
      _agreed = _ms | 1;
      _differs = 0;
      _last_time = 0;
      ahead = off = 0;
      _next_announce = _ms;
    }
  }
  bool old = off > MAX_AGE_ANNOUNCE;
  if (old && (ahead > 0 || p.ttl != 0 || off > MAX_AGE_TEXT + NEAR_TIME)) return false;   // old ones only when asked for
  if (peer && p.time < peer->announced) return !old;

  bool fresh = peer == nullptr || !peer->near;
  if (peer == nullptr) {
    peer = add(p.from);
    if (peer == nullptr) return !old;
    memcpy(peer->noise_key, a.noise_key, 32);
    memcpy(peer->sign_key, a.sign_key, 32);
  }
  bool renamed = strcmp(peer->nick, a.nick) != 0;
  memcpy(peer->nick, a.nick, sizeof(peer->nick));
  peer->announced = p.time;
  peer->frame_len = p.size <= sizeof(peer->frame) ? p.size : 0;
  memcpy(peer->frame, p.frame, peer->frame_len);
  if (!old) {
    peer->near = true;
    peer->seen = _ms;
  }
  if (direct) {
    bool met = _links[link].peer != peer - _peers;
    bind(*peer, link);
    if (met) announce(link);
    if (met && (peer->synced_at == 0 || since(peer->synced_at) > MINUTE)) requestSync(*peer, link);
  } else if (fresh && !old && (int32_t)(_next_announce - _ms) > 2000) {
    _next_announce = _ms + 2000;   // so that they get to know us soon
  }
  if ((fresh && !old) || renamed) _listener->onPeers();
  return !old;
}

bool Mesh::onMessage(const Packet& p) {
  int64_t age = time() - p.time;
  if (age > (int64_t)MAX_AGE_TEXT || age < -(int64_t)MAX_AHEAD) return false;
  Peer* from = get(p.from);
  if (from == nullptr || !p.verify(from->sign_key)) return false;
  store(p);
  bool old = p.ttl == 0 && age > (int64_t)MINUTE;
  if (!old) {
    from->seen = _ms;
    if (!from->near) { from->near = true; _listener->onPeers(); }
  }
  auto text = (char*)malloc(p.len + 1);
  if (text == nullptr) return true;
  memcpy(text, p.payload, p.len);
  text[p.len] = 0;
  _listener->onText(from->id, from->nick, text, p.time, false, old);
  free(text);
  return true;
}

void Mesh::drop(Assembly& a) {
  if (!a.used) return;
  for (auto& x : a.piece) { free(x); x = nullptr; }
  a.used = false;
}

void Mesh::onFragment(const Packet& p, int link) {
  Fragment f;
  if (!f.parse(p.payload, p.len) || f.total > MAX_PIECES || f.len > 1024) return;
  Assembly* a = nullptr;
  Assembly* spare = &_parts[0];
  for (auto& x : _parts) {
    if (x.used && memcmp(x.id, f.id, 8) == 0 && x.from == p.from) { a = &x; break; }
    if (spare->used && (!x.used || (int32_t)(x.at - spare->at) < 0)) spare = &x;
  }
  if (a == nullptr) {
    a = spare;
    drop(*a);
    memset(a, 0, sizeof(*a));
    a->used = true;
    memcpy(a->id, f.id, 8);
    a->from = p.from;
    a->type = f.type;
    a->total = f.total;
  }
  if (a->total != f.total || a->type != f.type || a->piece[f.index]) return;
  if (a->bytes + f.len > maxPayload(f.type) + 1024) { drop(*a); return; }
  if ((a->piece[f.index] = (uint8_t*)bigAlloc(f.len)) == nullptr) { drop(*a); return; }
  memcpy(a->piece[f.index], f.data, f.len);
  a->len[f.index] = f.len;
  a->bytes += f.len;
  a->at = _ms;
  if (++a->have < a->total) return;

  auto all = (uint8_t*)bigAlloc(a->bytes);
  size_t n = 0;
  if (all) for (int i = 0; i < a->total; i++) { memcpy(all + n, a->piece[i], a->len[i]); n += a->len[i]; }
  uint8_t type = a->type;
  drop(*a);
  {
    Packet whole;
    if (all && whole.parse(all, n) && whole.type == type) handle(whole, link, true);
  }
  free(all);
}

// ------------------------------------------------ history ------------------------------------------------

void Mesh::store(const Packet& p) {
  if (p.size > BC_MAX_FRAME) return;
  Stored& s = _stored[_next_stored];
  _next_stored = (_next_stored + 1) % MAX_STORED;
  p.id(s.id);
  s.time = p.time;
  s.len = p.size;
  memcpy(s.frame, p.frame, p.size);
}

// somebody just met asks for what they missed
void Mesh::onSyncRequest(const Packet& p, int link) {
  Peer* from = get(p.from);
  SyncRequest q;
  if (p.ttl != 0 || from == nullptr || !p.verify(from->sign_key) || !q.parse(p.payload, p.len)) return;
  int64_t age = time() - p.time;
  if (age > (int64_t)MAX_AHEAD || age < -(int64_t)MAX_AHEAD) return;
  if (from->asked_at && since(from->asked_at) < 3 * SECOND) return;
  from->asked_at = _ms;

  uint64_t buckets[MAX_PEERS + MAX_STORED];
  bool has[MAX_PEERS + MAX_STORED] = {};
  for (int i = 0; i < MAX_PEERS + MAX_STORED; i++) {
    buckets[i] = 0;
    if (i < MAX_PEERS) {
      Packet a;
      uint8_t id[16];
      if (!(q.types & 1) || !_peers[i].used || &_peers[i] == from || !_peers[i].frame_len || !a.parse(_peers[i].frame, _peers[i].frame_len)) continue;
      a.id(id);
      buckets[i] = q.bucket(id);
    } else {
      const Stored& s = _stored[i - MAX_PEERS];
      if ((q.types & 2) && s.len && (int64_t)(time() - s.time) < (int64_t)MAX_AGE_TEXT) buckets[i] = q.bucket(s.id);
    }
  }
  q.each([&](uint64_t b) { for (int i = 0; i < MAX_PEERS + MAX_STORED; i++) if (buckets[i] == b) has[i] = true; });
  for (int i = 0; i < MAX_PEERS + MAX_STORED; i++) {
    int k = i < MAX_PEERS ? i : MAX_PEERS + (_next_stored + i - MAX_PEERS) % MAX_STORED;   // oldest first
    if (!buckets[k] || has[k]) continue;
    const uint8_t* frame = k < MAX_PEERS ? _peers[k].frame : _stored[k - MAX_PEERS].frame;
    size_t n = k < MAX_PEERS ? _peers[k].frame_len : _stored[k - MAX_PEERS].len;
    memcpy(_tx, frame, n);
    _tx[2] = 0;
    _tx[11] |= IS_SYNC_REPLY;
    emit(_tx, n, link, -1, false);
  }
}

// ------------------------------------------------ now and then ------------------------------------------------

void Mesh::loop(uint32_t ms, uint64_t utc) {
  _ms = ms;
  _utc = utc;
  if (_agreed && since(_agreed) > 60 * MINUTE) _agreed = (_ms - 60 * MINUTE) | 1;   // long ago
  if (due(_next_announce)) {
    _next_announce = _ms + ANNOUNCE_EVERY + randombytes_uniform(3000);
    announce();
  }
  bool changed = false;
  for (auto& p : _peers) {
    if (!p.used) continue;
    if (p.near && since(p.seen) > NEAR_TIME) { p.near = false; changed = true; }
    if (p.next.state() == NoiseSession::HANDSHAKE && since(p.next_at) > 2 * SHAKE_TIMEOUT) p.next.clear();
    if (p.secure() && p.next.state() == NoiseSession::NONE && (since(p.noise_at) > REKEY_TIME || p.noise.sent() > REKEY_MESSAGES)) {
      if (p.near) { p.noise_at = _ms - REKEY_TIME + MINUTE; shake(p); }   // again in a minute if it fails
    }
  }
  for (auto& a : _parts) if (a.used && since(a.at) > PART_TIMEOUT) drop(a);
  outbox();
  transfers();
  if (changed) _listener->onPeers();
}

}
