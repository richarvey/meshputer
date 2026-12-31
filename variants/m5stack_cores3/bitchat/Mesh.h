#pragma once

#include "Noise.h"
#include "Packet.h"

namespace bitchat {

/**
 *  A member of the bitchat mesh: knows who is around, passes on what others send, public and encrypted private messages.
 *  Connections ("links") are the business of Port. Everything is called from one task. About 150 KB, so not for the stack.
 */
class Mesh {
public:
  static const int MAX_LINKS = 8;

  struct Port {
    virtual bool send(int link, const uint8_t* data, size_t n) = 0;   // false = no room, the packet is lost
    virtual int waiting(int) { return 0; }                            // packets not on the air yet
  };

  enum Delivery : uint8_t { WAITING, SENT, DELIVERED, READ, FAILED };

  struct Listener {
    virtual void onText(const PeerID& from, const char* nick, const char* text, uint64_t time, bool is_private, bool old) = 0;
    virtual void onFile(const PeerID& from, const char* nick, const File& file, uint64_t time, bool is_private) = 0;
    virtual void onDelivery(uint32_t ref, Delivery state) = 0;        // of a private message, or a file
    virtual void onPeers() = 0;
  };

  struct Peer {
    PeerID id;
    char nick[64];            // UTF-8
    uint8_t noise_key[32], sign_key[32];
    bool used, near;          // near: heard from in the last minutes
    int8_t link;              // connected to directly, or -1
    uint32_t seen;            // ms
    bool secure() const { return noise.state() == NoiseSession::READY; }

  private:
    friend class Mesh;
    uint64_t announced;
    uint8_t frame[256];       // the announcement, for others who ask
    uint16_t frame_len;
    NoiseSession noise, next; // next: being set up, the old one stays in use meanwhile
    uint32_t next_at, noise_at, tried_at, synced_at, asked_at;
    uint8_t tries, bad;
    bool proven;              // told us over the encrypted connection what it can do
    uint8_t proofs;           // times we did so
    uint32_t can;             // Capability bits
    char unread[8][40];       // messages to confirm as read
    uint8_t num_unread;
  };

  // \param noise_key, sign_seed  32 secret bytes each, the identity
  void begin(Port& port, Listener& listener, const uint8_t noise_key[32], const uint8_t sign_seed[32], const char* nick);
  void setNick(const char* nick, uint32_t ms);
  const char* nick() const { return _nick; }
  const PeerID& id() const { return _id; }
  const uint8_t* noiseKey() const { return _noise_pk; }

  void loop(uint32_t ms, uint64_t utc);                      // utc: our clock in ms, need not be right
  void linkUp(int link, size_t max_packet);
  void linkSize(int link, size_t max_packet) { if (link >= 0 && link < MAX_LINKS) _links[link].max = max_packet; }
  void linkDown(int link);
  void receive(int link, const uint8_t* data, size_t n);
  void leave();                                              // tells the others

  void say(const char* text);
  uint32_t tell(const PeerID& to, const char* text);         // privately. \returns ref for onDelivery(), 0 = not possible
  uint32_t say(const File& file);                            // to everybody. \returns ref, 0 = nobody there
  uint32_t tell(const PeerID& to, const File& file);
  int progress(uint32_t ref) const;                          // percent of a file being sent, or -1
  void read(const PeerID& from);                             // all from them has been read

  uint64_t time() const { return _utc + _offset; }           // as the others have it
  int numNear() const;
  const Peer* peer(int i) const { return i >= 0 && i < MAX_PEERS && _peers[i].used ? &_peers[i] : nullptr; }
  const Peer* find(const PeerID& id) const;
  int linkedPeer(int link) const;                            // index, or -1

  static const int MAX_PEERS = 40;
  static const size_t MAX_TEXT = 255;
  static const size_t MAX_SEND = 110 * 1024;                 // of a file. More than 256 fragments are not accepted

private:
  static const int MAX_STORED = 50, MAX_OUT = 16, MAX_ASSEMBLIES = 6, MAX_PIECES = 1200, MAX_TRANSFERS = 4, RECENT = 2048;

  struct Link { bool up; size_t max; int8_t peer; };
  struct Outgoing { bool used; Delivery state; PeerID to; uint32_t ref, next, made; uint8_t tries; char id[40]; char text[MAX_TEXT + 1]; uint8_t* file; size_t file_len; bool sending; };
  // a long packet on its way in fragments
  struct Transfer { bool used, directed; PeerID to; uint32_t ref; uint8_t type, id[8]; uint8_t* frame; size_t size, step; uint64_t time; uint16_t total, next[MAX_LINKS]; bool on[MAX_LINKS]; uint32_t due[MAX_LINKS]; };
  struct Stored { uint64_t time; uint16_t len; uint8_t id[16]; uint8_t frame[BC_MAX_FRAME]; };
  struct Assembly { bool used; uint8_t id[8]; PeerID from; uint8_t type; uint16_t total, have; size_t bytes; uint32_t at; uint8_t* piece[MAX_PIECES]; uint16_t len[MAX_PIECES]; };

  Port* _port = nullptr;
  Listener* _listener = nullptr;
  uint8_t _noise_sk[32], _noise_pk[32], _sign_sk[64], _sign_pk[32];
  PeerID _id;
  char _nick[32];
  uint32_t _ms;
  uint64_t _utc;
  int64_t _offset;
  uint32_t _agreed;           // when somebody's clock last agreed with ours, 0 = never
  uint32_t _differs;          // since when it does not, 0 = it does
  uint32_t _next_announce;
  uint64_t _last_time;        // of our last packet

  Link _links[MAX_LINKS];
  Peer _peers[MAX_PEERS];
  Outgoing _out[MAX_OUT];
  uint32_t _last_ref;
  Stored _stored[MAX_STORED];
  int _next_stored;
  Assembly _parts[MAX_ASSEMBLIES];
  Transfer _transfers[MAX_TRANSFERS];
  uint8_t _recent[RECENT][8];    // packets seen
  int _next_recent;
  uint8_t _recent_msg[64][8]; // private messages seen, they are repeated when a receipt is lost
  int _next_msg;
  uint8_t _tx[BC_MAX_FRAME], _relay[BC_MAX_FRAME], _part[512], _frag[512];

  void handle(const Packet& p, int link, bool whole);
  bool onAnnounce(const Packet& p, int link);
  bool onMessage(const Packet& p);
  void onHandshake(const Packet& p);
  void onEncrypted(const Packet& p);
  void onSyncRequest(const Packet& p, int link);
  void onFragment(const Packet& p, int link);
  void drop(Assembly& a);
  bool seenBefore(const Packet& p);
  static bool remember(uint8_t (*list)[8], int size, int& next, const uint8_t* id);   // false = was on it

  Peer* get(const PeerID& id);
  Peer* add(const PeerID& id);
  void bind(Peer& p, int link);
  uint64_t stamp();
  void announce(int link = -1);
  void requestSync(Peer& p, int link);
  void store(const Packet& p);
  void sendTo(Peer& p, uint8_t type, const uint8_t* payload, size_t n);
  bool sendSecret(Peer& p, uint8_t kind, const uint8_t* data, size_t n);
  void emit(uint8_t* frame, size_t n, int only, int except, bool padded);
  void relay(const Packet& p, int from);
  void shake(Peer& p);
  void shaken(Peer& p);
  void outbox();
  void release(Outgoing& o);
  void sendFile(Outgoing& o, Peer& p);
  bool start(uint32_t ref, uint8_t* frame, size_t n, const Peer* to);
  void end(Transfer& t, bool ok);
  void transfers();
  void prove(Peer& p);
  void onSecretFile(Peer& p, const uint8_t* data, size_t n, uint64_t time);
  void onPublicFile(const Packet& p, bool& pass);
  void report(Outgoing& o, Delivery state);
  int32_t since(uint32_t at) const { return _ms - at; }
  bool due(uint32_t at) const { return (int32_t)(_ms - at) >= 0; }
};

}
