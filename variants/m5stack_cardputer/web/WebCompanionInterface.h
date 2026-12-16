#pragma once

// Web UI for the companion radio: serves a single-page web app over WiFi and carries
// companion protocol frames over a WebSocket (one binary WebSocket message = one frame).
//
// A browser must first authenticate by sending the text message "auth:<pin>", where <pin> is the
// device PIN shown on the Cardputer screen (same PIN as Bluetooth pairing).

#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <helpers/BaseSerialInterface.h>

#define WEB_RECV_QUEUE_SIZE     8
#define WEB_MAX_AUTH_FAILS      5
#define WEB_AUTH_LOCKOUT_MILLIS 60000

class WebCompanionInterface : public BaseSerialInterface {
  AsyncWebServer _server;
  AsyncWebSocket _ws;
  bool _isEnabled;
  uint32_t _pin;
  volatile uint32_t _client_id;   // id of the authenticated WebSocket client, 0 = none
  uint8_t _auth_fails;
  unsigned long _lockout_until;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };
  Frame _recv_queue[WEB_RECV_QUEUE_SIZE];
  volatile int _recv_queue_len;
  portMUX_TYPE _mux = portMUX_INITIALIZER_UNLOCKED;

  void onWsEvent(AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data, size_t len);
  void handleText(AsyncWebSocketClient* client, const char* text, size_t len);

public:
  WebCompanionInterface(uint16_t port = 80) : _server(port), _ws("/ws") {
    _isEnabled = false;
    _pin = 0;
    _client_id = 0;
    _auth_fails = 0;
    _lockout_until = 0;
    _recv_queue_len = 0;
  }

  void begin(uint32_t pin);

  // BaseSerialInterface methods
  void enable() override { _isEnabled = true; }
  void disable() override;
  bool isEnabled() const override { return _isEnabled; }
  bool isConnected() const override { return _isEnabled && _client_id != 0; }
  bool isWriteBusy() const override;
  size_t writeFrame(const uint8_t src[], size_t len) override;
  size_t checkRecvFrame(uint8_t dest[]) override;
};
