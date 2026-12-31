#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 *  Nordic's "legacy" Bluetooth update protocol, as spoken by the Adafruit nRF52 bootloader. This is the side that sends.
 *
 *  Commands go to the control characteristic, one at a time, and each is confirmed by onWritten(). Data goes to the packet
 *  characteristic unconfirmed; after every 'window' packets the node says how much it has got, and only then the next
 *  ones follow. The node writes to its flash meanwhile and loses data if it is sent more.
 *
 *  Knows nothing about Bluetooth or Arduino, so that it can be tested on a computer.
 */
class DfuTransfer {
public:
  struct Link {
    virtual bool control(const uint8_t* data, size_t len) = 0;   // confirmed by onWritten()
    virtual bool packet(const uint8_t* data, size_t len) = 0;    // false: busy, try again later
  };

  enum State : uint8_t { IDLE, ERASING, PREPARING, SENDING, CHECKING, ACTIVATING, DONE, FAILED };

  void begin(Link& link, const uint8_t* init, size_t init_len, const uint8_t* fw, size_t fw_len, size_t chunk, int window, uint32_t now);

  // After a lost connection: asks the node how much it has got and goes on from there. Only once resumable()
  void resume(Link& link, size_t chunk, int window, uint32_t now);
  bool resumable() const { return _state == FAILED && _lost && _step == RECEIVE; }

  void onWritten(bool ok, uint32_t now);                       // the control write was confirmed
  void onNotify(const uint8_t* data, size_t len, uint32_t now);
  void onDisconnect();
  void loop(uint32_t now);                                     // sends what can be sent, watches the clock

  State state() const { return _state; }
  bool active() const { return _state != IDLE && _state < DONE; }
  bool erased() const { return _erased; }                      // the node has lost its old firmware
  bool needsReset() const { return _needs_reset; }             // left over from an earlier attempt: restart it, then try again
  uint32_t sent() const { return _acked; }                     // bytes the node has confirmed
  const char* error() const { return _error; }

private:
  enum Step : uint8_t { START, INIT_BEGIN, INIT_END, WINDOW, RECEIVE, VALIDATE, ACTIVATE, ASK };
  Link* _link = nullptr;
  const uint8_t *_init = nullptr, *_fw = nullptr;
  size_t _init_len = 0, _fw_len = 0, _chunk = 20, _pos = 0;
  int _window = 8, _in_flight = 0;
  uint32_t _acked = 0, _deadline = 0;
  State _state = IDLE;
  Step _step = START;
  bool _written = false, _replied = false, _lost = false;
  bool _erased = false, _needs_reset = false;
  size_t _data_pos = 0;                                        // of the start or init packet
  uint8_t _sizes[12];
  const char* _error = "";

  void command(Step step, State state, const uint8_t* data, size_t len, uint32_t now, uint32_t timeout);
  void next(uint32_t now);
  void fail(const char* why);
};
