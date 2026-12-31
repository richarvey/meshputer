#pragma once

#include <Arduino.h>
#include <Mesh.h>

/**
 * \brief  a mesh::Radio for a LoRa module running MeshCore's KISS modem firmware (examples/kiss_modem in the
 *         MeshCore repo) on a serial port, instead of a radio chip on SPI.
 *
 *  The host (Dispatcher) decides when the channel is free, so the modem's own CSMA is switched off.
 *  Offers the same extra methods as RadioLibWrapper that the companion firmware uses.
 */
class KissModemRadio : public mesh::Radio {
public:
  KissModemRadio(HardwareSerial& serial, int8_t rx, int8_t tx, int8_t reset)
    : _serial(serial), _pin_rx(rx), _pin_tx(tx), _pin_reset(reset) { }

  /** opens the port, resets the modem and waits for it to answer. \returns false if there is no modem */
  bool init();

  // mesh::Radio
  int recvRaw(uint8_t* bytes, int sz) override;
  uint32_t getEstAirtimeFor(int len_bytes) override;
  float packetScore(float snr, int packet_len) override;
  bool startSendRaw(const uint8_t* bytes, int len) override;
  bool isSendComplete() override;
  void onSendFinished() override;
  void loop() override;
  int getNoiseFloor() const override { return _noise_floor; }
  bool isInRecvMode() const override { return _tx_state == TX_NONE; }
  bool isReceiving() override;
  float getLastRSSI() const override { return _last_rssi; }
  float getLastSNR() const override { return _last_snr; }

  // as in RadioLibWrapper
  void setParams(float freq, float bw, uint8_t sf, uint8_t cr);
  void setTxPower(int8_t dbm);
  bool setRxBoostedGainMode(bool enable);
  bool getRxBoostedGainMode() const { return _rx_boost; }
  bool supportsRxBoostedGain() const { return true; }
  uint8_t getSpreadingFactor() const { return _sf; }
  uint32_t getRngSeed();
  bool getRandom(uint8_t* dest, uint8_t len);   // len: 1..64
  void powerOff();
  uint32_t getPacketsRecv() const { return n_recv; }
  uint32_t getPacketsSent() const { return n_sent; }
  uint32_t getPacketsRecvErrors() const { return n_recv_errors; }
  uint32_t getModemRestarts() const { return n_restarts; }

private:
  static const int MAX_PACKET = 255;
  static const int RX_QUEUE = 6;
  enum TxState : uint8_t { TX_NONE, TX_PENDING, TX_SENT, TX_FAILED };

  struct RxPacket {
    uint8_t len;
    bool has_meta;
    int8_t snr_x4, rssi;
    uint32_t at;
    uint8_t data[MAX_PACKET];
  };

  HardwareSerial& _serial;
  int8_t _pin_rx, _pin_tx, _pin_reset;

  // frame decoder
  uint8_t _frame[600];
  int _frame_len = 0;
  bool _escape = false, _overrun = false;

  RxPacket _queue[RX_QUEUE];
  uint8_t _q_head = 0, _q_count = 0;

  // the reply a blocking request is waiting for
  uint8_t _want = 0;
  bool _got = false;
  uint8_t _reply[64];
  int _reply_len = 0;

  TxState _tx_state = TX_NONE;
  float _freq = 0, _bw = 0;
  uint8_t _sf = 8, _cr = 8;
  int8_t _tx_power = 0;
  bool _configured = false, _rx_boost = false;
  float _last_rssi = 0, _last_snr = 0;
  int _noise_floor = 0;
  uint32_t _next_poll = 0, _last_heard = 0;
  uint32_t n_recv = 0, n_sent = 0, n_recv_errors = 0, n_restarts = 0;

  void sendFrame(uint8_t type, const uint8_t* data, int len, int sub_cmd = -1);
  void pump();
  void onFrame();
  bool request(uint8_t cmd, uint8_t want, const uint8_t* data = NULL, int len = 0, uint32_t timeout = 100);
  bool resetModem();
  void applyConfig();
};
