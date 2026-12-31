#if defined(USE_KISS_MODEM) && defined(ESP32)

#include "KissModemRadio.h"

// see docs/kiss_modem_protocol.md in the MeshCore repo
#define FEND   0xC0
#define FESC   0xDB
#define TFEND  0xDC
#define TFESC  0xDD

#define CMD_DATA         0x00
#define CMD_TXDELAY      0x01
#define CMD_FULLDUPLEX   0x05
#define CMD_SETHARDWARE  0x06

#define HW_GET_RANDOM       0x02
#define HW_SET_RADIO        0x09
#define HW_SET_TX_POWER     0x0A
#define HW_CHANNEL_BUSY     0x0E
#define HW_GET_NOISE_FLOOR  0x10
#define HW_PING             0x17
#define HW_SET_RX_BOOST     0x20
#define HW_REPLY(cmd)       ((cmd) | 0x80)
#define HW_OK               0xF0
#define HW_ERROR            0xF1
#define HW_TX_DONE          0xF8
#define HW_RX_META          0xF9
#define HW_ERR_TX_BUSY      0x07

#define POLL_INTERVAL      5000    // noise floor poll, doubles as a check that the modem is still there
#define MODEM_LOST_MILLIS  20000

bool KissModemRadio::init() {
  pinMode(_pin_reset, OUTPUT_OPEN_DRAIN);   // the module has its own pull-up
  digitalWrite(_pin_reset, HIGH);
  _serial.end();
  _serial.setRxBufferSize(4096);   // the UI can keep loop() busy for a while
  _serial.begin(115200, SERIAL_8N1, _pin_rx, _pin_tx);
  return resetModem();
}

bool KissModemRadio::resetModem() {
  digitalWrite(_pin_reset, LOW);
  delay(20);
  while (_serial.available()) _serial.read();
  _frame_len = 0;
  _escape = _overrun = false;
  digitalWrite(_pin_reset, HIGH);

  uint32_t start = millis();
  while (millis() - start < 4000) {
    if (request(HW_PING, HW_REPLY(HW_PING), NULL, 0, 150)) {
      _last_heard = millis();
      applyConfig();
      return true;
    }
  }
  return false;
}

void KissModemRadio::applyConfig() {
  uint8_t on = 1, none = 0;
  sendFrame(CMD_FULLDUPLEX, &on, 1);   // no CSMA in the modem: Dispatcher already checks isReceiving() before sending
  sendFrame(CMD_TXDELAY, &none, 1);
  if (!_configured) return;

  uint32_t freq_hz = (uint32_t)lroundf(_freq * 1000.0f) * 1000;   // float MHz only has ~kHz precision at 869 MHz
  uint32_t bw_hz = (uint32_t)lroundf(_bw * 1000.0f);
  uint8_t p[10];
  memcpy(p, &freq_hz, 4);
  memcpy(&p[4], &bw_hz, 4);
  p[8] = _sf;
  p[9] = _cr;
  for (int i = 0; i < 3 && !request(HW_SET_RADIO, HW_OK, p, sizeof(p), 300); i++) { }
  uint8_t dbm = _tx_power < 0 ? 0 : _tx_power;
  for (int i = 0; i < 3 && !request(HW_SET_TX_POWER, HW_OK, &dbm, 1, 300); i++) { }
  uint8_t boost = _rx_boost;
  request(HW_SET_RX_BOOST, HW_REPLY(HW_SET_RX_BOOST), &boost, 1, 300);
}

// ------------------------------------------------ framing ------------------------------------------------

void KissModemRadio::sendFrame(uint8_t type, const uint8_t* data, int len, int sub_cmd) {
  uint8_t buf[2 * (MAX_PACKET + 2) + 2];
  int n = 0;
  auto put = [&](uint8_t b) {
    if (b == FEND)      { buf[n++] = FESC; buf[n++] = TFEND; }
    else if (b == FESC) { buf[n++] = FESC; buf[n++] = TFESC; }
    else buf[n++] = b;
  };
  if (len > MAX_PACKET) return;
  buf[n++] = FEND;
  put(type);
  if (sub_cmd >= 0) put((uint8_t)sub_cmd);
  for (int i = 0; i < len; i++) put(data[i]);
  buf[n++] = FEND;
  _serial.write(buf, n);
}

void KissModemRadio::pump() {
  while (_serial.available()) {
    uint8_t b = _serial.read();
    if (b == FEND) {
      if (_frame_len > 0 && !_overrun) onFrame();
      _frame_len = 0;
      _escape = _overrun = false;
      continue;
    }
    if (b == FESC) { _escape = true; continue; }
    if (_escape) {
      _escape = false;
      b = b == TFEND ? FEND : b == TFESC ? FESC : b;
    }
    if (_frame_len < (int)sizeof(_frame)) _frame[_frame_len++] = b; else _overrun = true;
  }
}

void KissModemRadio::onFrame() {
  if (_frame[0] == CMD_DATA) {
    int len = _frame_len - 1;
    if (len < 1 || len > MAX_PACKET) return;
    _last_heard = millis();
    if (_q_count >= RX_QUEUE) { n_recv_errors++; return; }
    RxPacket& p = _queue[(_q_head + _q_count) % RX_QUEUE];
    p.len = len;
    p.has_meta = false;
    p.snr_x4 = p.rssi = 0;
    p.at = millis();
    memcpy(p.data, &_frame[1], len);
    _q_count++;
    return;
  }
  if (_frame[0] != CMD_SETHARDWARE || _frame_len < 2) return;

  uint8_t sub = _frame[1];
  const uint8_t* d = &_frame[2];
  int len = _frame_len - 2;
  _last_heard = millis();

  if (sub == HW_RX_META && len >= 2) {   // follows the packet it belongs to
    if (_q_count > 0) {
      RxPacket& p = _queue[(_q_head + _q_count - 1) % RX_QUEUE];
      if (!p.has_meta) { p.snr_x4 = (int8_t)d[0]; p.rssi = (int8_t)d[1]; p.has_meta = true; }
    }
  } else if (sub == HW_TX_DONE && len >= 1) {
    if (_tx_state == TX_PENDING) _tx_state = d[0] ? TX_SENT : TX_FAILED;
  } else if (sub == HW_REPLY(HW_GET_NOISE_FLOOR) && len >= 2) {
    _noise_floor = (int16_t)(d[0] | (d[1] << 8));
  }
  if (_want != 0 && sub == _want) {
    _reply_len = min(len, (int)sizeof(_reply));
    memcpy(_reply, d, _reply_len);
    _got = true;
  }
}

// sends a request and waits for its reply. Packets that arrive meanwhile are queued as usual.
bool KissModemRadio::request(uint8_t cmd, uint8_t want, const uint8_t* data, int len, uint32_t timeout) {
  pump();
  _want = want;
  _got = false;
  sendFrame(CMD_SETHARDWARE, data, len, cmd);
  uint32_t start = millis();
  while (!_got && millis() - start < timeout) {
    pump();
    if (!_got) delay(1);
  }
  _want = 0;
  return _got;
}

// ---------------------------------------------- mesh::Radio ----------------------------------------------

int KissModemRadio::recvRaw(uint8_t* bytes, int sz) {
  pump();
  if (_q_count == 0) return 0;
  RxPacket& p = _queue[_q_head];
  if (!p.has_meta && millis() - p.at < 30) return 0;   // signal report is still on its way

  int len = min((int)p.len, sz);
  memcpy(bytes, p.data, len);
  _last_snr = p.snr_x4 / 4.0f;
  _last_rssi = p.rssi;
  _q_head = (_q_head + 1) % RX_QUEUE;
  _q_count--;
  n_recv++;
  return len;
}

// Semtech's time-on-air formula: explicit header, CRC on, and the preamble length the modem firmware uses
uint32_t KissModemRadio::getEstAirtimeFor(int len_bytes) {
  if (_bw <= 0) return 0;
  float t_sym = (float)(1UL << _sf) / _bw;   // millis
  bool low_rate = t_sym >= 16.0f;
  int preamble = _sf <= 8 ? 32 : 16;
  float bits, per_block, base;
  if (_sf <= 6) {
    base = preamble + 6.25f + 8;
    bits = 8.0f * len_bytes + 16 - 4 * _sf + 20;
    per_block = 4.0f * _sf;
  } else {
    base = preamble + 4.25f + 8;
    bits = 8.0f * len_bytes + 16 - 4 * _sf + 8 + 20;
    per_block = 4.0f * (_sf - (low_rate ? 2 : 0));
  }
  float symbols = base + (bits > 0 ? ceilf(bits / per_block) * _cr : 0);
  return (uint32_t)ceilf(symbols * t_sym);
}

float KissModemRadio::packetScore(float snr, int packet_len) {
  const float threshold = -15;   // RadioLibWrapper scores every packet as SF10
  if (snr < threshold) return 0.0f;
  float score = (snr - threshold) / 10.0f * (1 - packet_len / 256.0f);
  return constrain(score, 0.0f, 1.0f);
}

bool KissModemRadio::isReceiving() {
  // no answer counts as a free channel, otherwise a lost reply would hold up sending
  return request(HW_CHANNEL_BUSY, HW_REPLY(HW_CHANNEL_BUSY), NULL, 0, 30) && _reply_len > 0 && _reply[0] != 0;
}

bool KissModemRadio::startSendRaw(const uint8_t* bytes, int len) {
  if (len < 1 || len > MAX_PACKET) return false;
  pump();
  sendFrame(CMD_DATA, bytes, len);
  _tx_state = TX_PENDING;
  return true;
}

bool KissModemRadio::isSendComplete() {
  pump();
  if (_tx_state != TX_SENT) return false;   // after TX_FAILED, Dispatcher runs into its timeout
  n_sent++;
  _tx_state = TX_NONE;
  return true;
}

void KissModemRadio::onSendFinished() {
  _tx_state = TX_NONE;
}

void KissModemRadio::loop() {
  pump();
  uint32_t now = millis();
  if (_tx_state == TX_NONE && (int32_t)(now - _next_poll) >= 0) {
    _next_poll = now + POLL_INTERVAL;
    sendFrame(CMD_SETHARDWARE, NULL, 0, HW_GET_NOISE_FLOOR);
  }
  if (now - _last_heard > MODEM_LOST_MILLIS) {   // modem hung or lost power: restart it and restore its settings
    n_restarts++;
    _tx_state = TX_NONE;
    if (!resetModem()) _last_heard = millis();   // try again later
  }
}

// ------------------------------------------------ settings ------------------------------------------------

void KissModemRadio::setParams(float freq, float bw, uint8_t sf, uint8_t cr) {
  _freq = freq;
  _bw = bw;
  _sf = sf;
  _cr = cr;
  _configured = true;
  applyConfig();
}

void KissModemRadio::setTxPower(int8_t dbm) {
  _tx_power = dbm;
  if (_configured) applyConfig();
}

bool KissModemRadio::setRxBoostedGainMode(bool enable) {
  uint8_t v = enable;
  if (!request(HW_SET_RX_BOOST, HW_REPLY(HW_SET_RX_BOOST), &v, 1, 300) || _reply_len < 1) return false;
  _rx_boost = _reply[0] != 0;
  return _rx_boost == enable;
}

bool KissModemRadio::getRandom(uint8_t* dest, uint8_t len) {
  if (len < 1 || len > 64 || !request(HW_GET_RANDOM, HW_REPLY(HW_GET_RANDOM), &len, 1, 300) || _reply_len != len) return false;
  memcpy(dest, _reply, len);
  return true;
}

uint32_t KissModemRadio::getRngSeed() {
  uint32_t seed = 0;
  getRandom((uint8_t*)&seed, sizeof(seed));
  return seed ^ esp_random();
}

void KissModemRadio::powerOff() {
  digitalWrite(_pin_reset, LOW);   // hold the modem in reset
}

#endif
