#include "DfuTransfer.h"
#include <string.h>

enum : uint8_t { OP_START = 1, OP_INIT = 2, OP_RECEIVE = 3, OP_VALIDATE = 4, OP_ACTIVATE = 5, OP_RECEIVED = 7, OP_WINDOW = 8, OP_RESPONSE = 16, OP_RECEIPT = 17 };
enum : uint8_t { R_SUCCESS = 1, R_INVALID_STATE = 2, R_NOT_SUPPORTED = 3, R_DATA_SIZE = 4, R_CRC_ERROR = 5 };

#define ERASE_TIMEOUT    60000   // up to 206 pages of 85 ms, and slower while the radio is busy
#define REPLY_TIMEOUT    15000

void DfuTransfer::fail(const char* why) {
  _state = FAILED;
  _error = why;
}

void DfuTransfer::command(Step step, State state, const uint8_t* data, size_t len, uint32_t now, uint32_t timeout) {
  _step = step;
  _state = state;
  _written = _replied = false;
  _data_pos = 0;
  _deadline = now + timeout;
  if (!_link->control(data, len)) fail("Bluetooth refused to send");
}

void DfuTransfer::begin(Link& link, const uint8_t* init, size_t init_len, const uint8_t* fw, size_t fw_len, size_t chunk, int window, uint32_t now) {
  _link = &link;
  _init = init;
  _init_len = init_len;
  _fw = fw;
  _fw_len = fw_len;
  _chunk = chunk & ~3;   // the bootloader only takes whole words
  if (_chunk < 4) _chunk = 20;
  _window = window;
  _in_flight = 0;
  _pos = _acked = 0;
  _erased = _needs_reset = _lost = false;
  _error = "";
  memset(_sizes, 0, sizeof(_sizes));   // SoftDevice, bootloader, application
  for (int i = 0; i < 4; i++) _sizes[8 + i] = fw_len >> 8 * i;
  const uint8_t cmd[] = { OP_START, 4 };   // 4 = application
  command(START, ERASING, cmd, sizeof(cmd), now, ERASE_TIMEOUT);
}

void DfuTransfer::resume(Link& link, size_t chunk, int window, uint32_t now) {
  _link = &link;
  if (chunk >= 4) _chunk = chunk & ~3;
  _window = window;
  _in_flight = 0;
  _lost = false;
  _error = "";
  const uint8_t cmd[] = { OP_RECEIVED };
  command(ASK, SENDING, cmd, 1, now, REPLY_TIMEOUT);
}

// the current step is complete
void DfuTransfer::next(uint32_t now) {
  switch (_step) {
    case START:      { const uint8_t c[] = { OP_INIT, 0 }; command(INIT_BEGIN, PREPARING, c, 2, now, REPLY_TIMEOUT); break; }
    case INIT_BEGIN: { const uint8_t c[] = { OP_INIT, 1 }; command(INIT_END, PREPARING, c, 2, now, REPLY_TIMEOUT); break; }
    case INIT_END:   { const uint8_t c[] = { OP_WINDOW, (uint8_t)_window, 0 }; command(WINDOW, PREPARING, c, 3, now, REPLY_TIMEOUT); break; }
    case WINDOW:     { const uint8_t c[] = { OP_RECEIVE }; command(RECEIVE, SENDING, c, 1, now, REPLY_TIMEOUT); break; }
    case RECEIVE:    { const uint8_t c[] = { OP_VALIDATE }; command(VALIDATE, CHECKING, c, 1, now, REPLY_TIMEOUT); break; }
    case VALIDATE:   { const uint8_t c[] = { OP_ACTIVATE }; command(ACTIVATE, ACTIVATING, c, 1, now, 5000); break; }
    case ACTIVATE:   _state = DONE; break;
    case ASK:
      if (_pos == _fw_len) { _step = RECEIVE; next(now); }   // only the confirmation got lost
      else { _step = INIT_END; next(now); }
      break;
  }
}

void DfuTransfer::onWritten(bool ok, uint32_t now) {
  if (!active() || _written) return;
  if (!ok) {
    if (_step == ACTIVATE) _state = DONE;   // it restarted before it could confirm
    else fail("The repeater refused a command");
    return;
  }
  _written = true;
  if (_step == START) _erased = true;      // from the start packet on, to be on the safe side
  if (_step == WINDOW || _step == ACTIVATE) next(now);
  else if (_replied) next(now);
}

void DfuTransfer::onNotify(const uint8_t* d, size_t len, uint32_t now) {
  if (!active() || len < 1) return;
  if (d[0] == OP_RECEIPT && len >= 5) {
    if (_step != RECEIVE) return;
    uint32_t n = d[1] | d[2] << 8 | d[3] << 16 | (uint32_t)d[4] << 24;
    if (n != _pos) { fail("Some data was lost on the way"); return; }
    _acked = n;
    _in_flight = 0;
    _deadline = now + REPLY_TIMEOUT;
    return;
  }
  if (d[0] != OP_RESPONSE || len < 3) return;
  static const uint8_t expected[] = { OP_START, 0, OP_INIT, 0, OP_RECEIVE, OP_VALIDATE, 0, OP_RECEIVED };
  uint8_t op = d[1], result = d[2];
  if (result != R_SUCCESS) {
    if (op == OP_START && result == R_INVALID_STATE) { _needs_reset = true; fail("It is stuck in an earlier update"); }
    else if (result == R_CRC_ERROR) fail("The firmware arrived damaged");
    else if (result == R_DATA_SIZE) fail("The firmware is too big for it");
    else if (op == OP_INIT) fail("It does not accept this firmware");
    else if (op == OP_START) fail("It does not accept the update");
    else if (op == OP_VALIDATE) fail("The firmware did not pass its check");
    else fail("The repeater reported an error");
    return;
  }
  if (op != expected[_step]) return;
  if (_step == ASK) {
    if (len < 7) { fail("The repeater reported an error"); return; }
    uint32_t n = d[3] | d[4] << 8 | d[5] << 16 | (uint32_t)d[6] << 24;
    if (n < _acked || n > _pos || n % 4) { fail("It cannot go on where it stopped"); return; }
    _pos = _acked = n;
  }
  if (_step == RECEIVE) {
    if (_pos != _fw_len) { fail("The repeater stopped too early"); return; }
    _acked = _fw_len;
  }
  _replied = true;
  if (_written) next(now);
}

void DfuTransfer::onDisconnect() {
  if (!active()) return;
  if (_step == ACTIVATE) _state = DONE;    // it restarts with the new firmware
  else {
    _lost = true;
    if (_step == ASK || _step == WINDOW) _step = RECEIVE;   // lost again before it got going
    fail("The connection was lost");
  }
}

void DfuTransfer::loop(uint32_t now) {
  if (!active()) return;
  if ((int32_t)(now - _deadline) >= 0) {
    if (_step == ACTIVATE) _state = DONE;
    else fail(_step == START ? "It did not get ready in time" : "The repeater stopped answering");
    return;
  }
  if (!_written) return;

  if (_step == START || _step == INIT_BEGIN) {   // the command is followed by a packet
    const uint8_t* data = _step == START ? _sizes : _init;
    size_t len = _step == START ? sizeof(_sizes) : _init_len;
    while (_data_pos < len) {
      size_t n = len - _data_pos;
      if (n > 20) n = 20;
      if (!_link->packet(data + _data_pos, n)) return;
      _data_pos += n;
      if (_data_pos == len && _step == INIT_BEGIN) { next(now); return; }
    }
  } else if (_step == RECEIVE) {
    while (_pos < _fw_len && _in_flight < _window) {
      size_t n = _fw_len - _pos;
      if (n > _chunk) n = _chunk;
      if (!_link->packet(_fw + _pos, n)) return;
      _pos += n;
      _in_flight++;
    }
  }
}
