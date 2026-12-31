#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bitchat {

/**
 *  An encrypted connection between two people: Noise_XX_25519_ChaChaPoly_SHA256.
 *  Three messages are exchanged first, then both sides know each other's keys. Who a key belongs to is for the caller to check.
 */
class NoiseSession {
public:
  static const int MAX_HANDSHAKE = 96;    // bytes, of the longest message without a payload
  static const int OVERHEAD = 20;         // of an encrypted message

  enum State : uint8_t { NONE, HANDSHAKE, READY };

  void start(bool initiator, const uint8_t secret[32], const uint8_t pub[32]);
  void clear();
  State state() const { return _state; }
  bool initiator() const { return _initiator; }
  bool myTurn() const { return _state == HANDSHAKE && (_step & 1) == (_initiator ? 0 : 1); }
  const uint8_t* remoteKey() const { return _rs; }

  size_t writeHandshake(uint8_t* dest);                         // 0 = failed
  bool readHandshake(const uint8_t* data, size_t n);

  size_t encrypt(uint8_t* dest, const uint8_t* text, size_t n);  // 0 = failed. n + OVERHEAD bytes
  int decrypt(uint8_t* dest, const uint8_t* data, size_t n);     // length or -1. n - OVERHEAD bytes
  uint32_t sent() const { return _tx_n; }

  void setEphemeral(const uint8_t secret[32]);                  // for tests with known answers, after start()

private:
  State _state = NONE;
  bool _initiator = false, _has_key = false;
  uint8_t _step = 0;
  uint8_t _s[32], _spub[32], _e[32], _epub[32], _rs[32], _re[32];
  uint8_t _h[32], _ck[32], _k[32];
  uint64_t _n = 0;
  uint8_t _tx[32], _rx[32];
  uint32_t _tx_n = 0, _rx_top = 0;
  bool _rx_any = false;
  uint8_t _seen[128];                     // the last 1024 numbers below _rx_top

  void mixHash(const uint8_t* data, size_t n);
  void mixKey(const uint8_t* secret);
  bool dh(const uint8_t sk[32], const uint8_t pk[32]);
  size_t seal(uint8_t* dest, const uint8_t* text, size_t n);
  bool open(uint8_t* dest, const uint8_t* data, size_t n);
  void finish();
};

}
