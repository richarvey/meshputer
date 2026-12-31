#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/**
 *  Packets of the bitchat mesh (https://bitchat.free), as the iPhone and Android apps send them.
 *
 *  No Arduino code in here, nor in Noise and Mesh: they are also tested on a computer.
 */
namespace bitchat {

enum PacketType : uint8_t {
  ANNOUNCE = 0x01, MESSAGE = 0x02, LEAVE = 0x03, NOISE_HANDSHAKE = 0x10, NOISE_ENCRYPTED = 0x11,
  FRAGMENT = 0x20, REQUEST_SYNC = 0x21, FILE_TRANSFER = 0x22
};
enum PacketFlag : uint8_t { HAS_RECIPIENT = 1, HAS_SIGNATURE = 2, IS_COMPRESSED = 4, HAS_ROUTE = 8, IS_SYNC_REPLY = 16 };

#define BC_TTL            7       // of new packets
#define BC_MAX_FRAME      640     // largest packet built here
#define BC_MAX_PAYLOAD    16384   // largest payload unpacked here
#define BC_MAX_FILE       (520 * 1024)   // the same with a picture or recording inside. The phones allow 512 KB for these

void* bigAlloc(size_t n);         // for free(). In PSRAM, internal memory is short
size_t maxPayload(uint8_t type);

struct PeerID {
  uint8_t b[8];
  bool operator==(const PeerID& o) const { return memcmp(b, o.b, 8) == 0; }
  bool operator>(const PeerID& o) const { return memcmp(b, o.b, 8) > 0; }
  bool broadcast() const { for (uint8_t x : b) if (x != 0xFF) return false; return true; }
};

struct Packet {
  uint8_t type = 0, ttl = 0, flags = 0;
  uint64_t time = 0;                      // ms since 1970
  PeerID from = {}, to = {};
  bool directed = false;                  // to one person
  const uint8_t* payload = nullptr;       // in the frame, or unpacked into owned
  size_t len = 0;
  const uint8_t* signature = nullptr;
  const uint8_t* frame = nullptr;         // as received, without the padding
  size_t size = 0;
  uint8_t* owned = nullptr;

  Packet() { }
  Packet(const Packet&) = delete;
  Packet& operator=(const Packet&) = delete;
  ~Packet();

  bool parse(const uint8_t* data, size_t n);              // data has to stay in memory. Once per object
  void id(uint8_t dest[16]) const;                        // the same on all devices
  bool verify(const uint8_t public_key[32]) const;
};

// \param sign_key  secret Ed25519 key (64 bytes), or null
// \returns length, 0 if it does not fit
size_t build(uint8_t* dest, size_t cap, uint8_t type, uint8_t ttl, uint64_t time, const PeerID& from, const PeerID* to,
             const uint8_t* payload, size_t len, const uint8_t* sign_key);

size_t wireSize(size_t n);                                // padded: the size of a packet does not tell how long the text is
void pad(uint8_t* data, size_t n, size_t padded);

// a picture or recording
struct File {
  char name[128] = "", mime[40] = "";
  const uint8_t* data = nullptr;
  size_t len = 0;
  bool parse(const uint8_t* payload, size_t n);           // payload has to stay in memory
  size_t size() const { return 18 + strlen(name) + strlen(mime) + len; }
  size_t build(uint8_t* dest) const;                      // size() bytes
  bool image() const { return strncmp(mime, "image/", 6) == 0; }
  bool audio() const { return strncmp(mime, "audio/", 6) == 0; }
};
// Both sides work out the same ID for a private file from its name, if that is unique. For receipts
bool fileID(char dest[40], const PeerID& from, const PeerID& to, const char* name);

enum Capability : uint32_t { CAN_PRIVATE_FILES = 1 << 8 };

struct Announcement {
  char nick[64];                          // UTF-8
  uint8_t noise_key[32], sign_key[32];
  bool parse(const uint8_t* data, size_t n);
};
size_t buildAnnouncement(uint8_t* dest, const char* nick, const uint8_t noise_key[32], const uint8_t sign_key[32]);   // up to 255 + 70 bytes

PeerID peerOf(const uint8_t noise_key[32]);

struct Fragment {
  static const int HEADER = 13;
  uint8_t id[8];
  uint16_t index, total;
  uint8_t type;                           // of the whole packet
  const uint8_t* data;
  size_t len;
  bool parse(const uint8_t* payload, size_t n);
};

// a compressed list of the packets somebody has already
struct SyncRequest {
  uint8_t p;
  uint32_t m;
  uint32_t types;                         // bits
  const uint8_t* data;
  size_t len;
  bool parse(const uint8_t* payload, size_t n);
  uint64_t bucket(const uint8_t packet_id[16]) const;     // to compare with those in the list
  template <typename F> void each(F found) const;         // found(bucket), in rising order
};
size_t buildSyncRequest(uint8_t* dest, uint8_t types);    // for everything, 18 bytes

template <typename F> void SyncRequest::each(F found) const {
  if (p < 1 || p > 32 || m <= 1) return;
  size_t bit = 0, bits = len * 8;
  uint64_t acc = 0;
  auto next = [&]() { bool b = data[bit >> 3] >> (7 - (bit & 7)) & 1; bit++; return b; };
  while (bit < bits) {
    uint64_t q = 0, r = 0;
    bool ended = false;
    while (bit < bits) { if (next()) q++; else { ended = true; break; } }
    if (!ended || bit + p > bits) return;
    for (int i = 0; i < p; i++) r = r << 1 | next();
    acc += (q << p) + r + 1;
    if (acc >= m) return;
    found(acc);
  }
}

}
