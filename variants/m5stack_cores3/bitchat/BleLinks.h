#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "Mesh.h"

class BLEServer;
class BLEService;
class BLECharacteristic;

/**
 *  Bluetooth connections of the bitchat mesh. Phones look for us and connect; if one does not, we connect to it.
 *
 *  Everything happens in loop(): the Bluetooth stack only leaves its events in a queue. The companion's Bluetooth
 *  connection and the updater have to be off meanwhile. The service is an extra one of the companion's server.
 */
class BleLinks : public bitchat::Mesh::Port {
public:
  bool start(bitchat::Mesh& mesh, BLEServer* server);
  void stop();                                  // says goodbye first, done when !running()
  bool running() const { return _state != OFF; }
  void loop(uint32_t now);
  bool send(int link, const uint8_t* data, size_t n) override;
  int waiting(int link) override { return _links[link].count; }

  int numLinks() const;
  uint32_t dropped() const { return _dropped; }

  struct Info { bool client; int mtu; int queued; uint8_t addr[6]; };
  bool info(int link, Info& dest) const;

private:
  static const int MAX_LINKS = 6;               // to 4 devices: two can be connected both ways for a moment
  static const int MAX_DEVICES = 4;         // limit of the Bluetooth stack
  static const int QUEUE = 100;                 // packets waiting, per link: a picture passing by is about that many
  static const int MAX_FOUND = 16;

  enum State : uint8_t { OFF, ON, STOPPING };
  enum Step : uint8_t { IDLE, OPENING, MTU, SEARCHING, REGISTERING, SUBSCRIBING };

  struct Event {
    uint8_t source, type;                       // server or client, and what the stack calls it
    uint8_t status;
    uint16_t conn, handle, value, len;
    uint8_t addr[6];
    uint8_t data[];
  };
  struct Out { uint8_t* data; uint16_t len; };
  struct Link {
    bool used, up, client, congested, confirming;
    uint16_t conn, handle, mtu;
    uint8_t addr[6];
    uint32_t since, sent_at;
    uint8_t flying;                             // given to the stack, but not on the air yet
    Out out[QUEUE];
    uint8_t first, count;
    uint8_t* part;                              // of a long write
    uint16_t part_len;
  };
  struct Found { bool used, known; uint8_t addr[6], addr_type; int8_t rssi; bitchat::PeerID id; uint32_t first, last, not_before; uint8_t fails; };

  bitchat::Mesh* _mesh = nullptr;
  BLEService* _service = nullptr;
  BLECharacteristic* _char = nullptr;
  QueueHandle_t _events = nullptr;
  State _state = OFF;
  uint32_t _now = 0, _stop_at = 0;
  uint8_t _server_if = 0xFF, _client_if = 0xFF;
  uint16_t _handle = 0, _cccd = 0;
  uint8_t (*_connected)[8] = nullptr;           // address and number, of all connections
  int _num_connected = 0;
  bool _advertising = false, _scanning = false, _closing = false;
  uint32_t _advertise_at = 0, _scan_at = 0;
  volatile uint32_t _dropped = 0;

  Link _links[MAX_LINKS] = {};
  Found _found[MAX_FOUND] = {};
  Step _step = IDLE;
  int _opening = -1;                            // link
  uint32_t _step_at = 0;
  uint16_t _first = 0, _last = 0;

  void onEvent(const Event& e);
  void onServer(const Event& e);
  void onClient(const Event& e);
  void onFound(const Event& e);
  void advertise();
  void scan(bool on);
  void connectNext();
  void clientStep(const Event& e);
  void giveUp();
  int find(bool client, uint16_t conn) const;
  int add(bool client, uint16_t conn, const uint8_t* addr);
  void free(int link);
  void close(int link);
  void up(int link);
  void pump(int link);
  void received(int link, const uint8_t* data, size_t n);
  Found* found(const uint8_t* addr);

  void post(uint8_t source, uint8_t type, uint8_t status, uint16_t conn, uint16_t handle, uint16_t value, const uint8_t* addr, const uint8_t* data = nullptr, size_t len = 0);
  static void gatts(int event, uint8_t gatts_if, void* param);
  static void gattc(int event, uint8_t gattc_if, void* param);
  static void gap(int event, void* param);
  static BleLinks* _self;
};
