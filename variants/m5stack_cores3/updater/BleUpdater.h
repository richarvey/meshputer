#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include "DfuPackage.h"
#include "DfuTransfer.h"

/**
 *  Finds nRF52 nodes in update mode over Bluetooth and puts new firmware on them.
 *
 *  A node gets into update mode with the command "start ota". It then waits as "<board>_OTA" with its firmware still
 *  running. Told to begin, it restarts into its bootloader ("AdaDFU"), which is looked up again and given the firmware.
 *
 *  All the work is done in a task of its own. The companion's Bluetooth connection has to be off meanwhile.
 */
class BleUpdater : DfuTransfer::Link {
public:
  struct Device {
    uint8_t addr[6];
    uint8_t addr_type;
    int8_t rssi;
    bool bootloader;       // waiting for firmware already, perhaps without any of its own
    char name[32];
    uint32_t seen;         // millis()
  };
  static const int MAX_DEVICES = 12;

  enum Phase : uint8_t { OFF, SCANNING, CONNECTING, RESTARTING, ERASING, SENDING, RECONNECTING, CHECKING, DONE, FAILED };

  bool scan();                                                  // look for nodes until stop() or update()
  void stop();                                                  // looking for nodes. An update cannot be stopped
  bool update(const Device& target, const DfuPackage& package);  // the package has to stay in memory until DONE or FAILED

  Phase phase() const { return _phase; }
  bool working() const { return _phase >= CONNECTING && _phase <= CHECKING; }
  int devices(Device* dest, int max);
  uint32_t sent() const { return _sent; }
  uint32_t seconds() const { return ((working() ? millis() : _ended) - _started) / 1000; }
  bool erased() const { return _erased; }                       // the node lost its old firmware
  const char* error() const { return _error; }

private:
  struct Event { uint8_t type; uint8_t status; uint8_t len; uint16_t handle; uint8_t data[20]; };
  QueueHandle_t _events = nullptr;
  SemaphoreHandle_t _lock = nullptr;
  TaskHandle_t _task = nullptr;

  Device _devices[MAX_DEVICES];
  int _num_devices = 0;
  Device _target;
  DfuPackage _package;
  DfuTransfer _transfer;
  volatile Phase _phase = OFF;
  volatile uint32_t _sent = 0, _started = 0, _ended = 0;
  volatile bool _erased = false, _connected = false, _congested = false;
  const char* volatile _error = "";

  uint8_t _if = 0xFF;      // of our Bluetooth client, 0xFF = not registered
  uint16_t _conn = 0, _mtu = 23, _control = 0, _packet = 0, _first = 0, _last = 0;
  bool _app_mode = false;

  bool start();
  void run();
  void runUpdate();
  bool connect(const Device& d);
  void disconnect();
  bool enter(const Device& from, uint32_t timeout);              // finds the bootloader and connects to it
  bool wait(uint8_t type, uint32_t timeout, Event* event = nullptr);
  bool send(uint16_t handle, const uint8_t* data, size_t len, bool confirmed);
  void transfer();
  bool startScan();
  void stopScan();
  bool control(const uint8_t* data, size_t len) override;
  bool packet(const uint8_t* data, size_t len) override;
  void seen(const uint8_t* addr, uint8_t type, int rssi, const uint8_t* adv, int len);

  static void gattc(int event, uint8_t gattc_if, void* param);
  static void gap(int event, void* param);
  static BleUpdater* _self;
};
