#include "WebCompanionInterface.h"
#include "web_ui_gz.h"   // generated at build time from web/index.html (see embed_web.py)

// companion commands which are NOT accepted from the web UI (HTTP on the local network is not encrypted)
#define CMD_EXPORT_PRIVATE_KEY   23
#define CMD_IMPORT_PRIVATE_KEY   24

void WebCompanionInterface::begin(uint32_t pin) {
  _pin = pin;

  _ws.onEvent([this](AsyncWebSocket* server, AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data, size_t len) {
    onWsEvent(client, type, arg, data, len);
  });
  _server.addHandler(&_ws);

  _server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
    AsyncWebServerResponse* response = request->beginResponse(200, "text/html", WEB_UI_GZ, WEB_UI_GZ_LEN);
    response->addHeader("Content-Encoding", "gzip");
    response->addHeader("Cache-Control", "no-cache");
    request->send(response);
  });
  _server.onNotFound([](AsyncWebServerRequest* request) {
    request->send(404, "text/plain", "Not found");
  });

  _server.begin();
}

void WebCompanionInterface::disable() {
  _isEnabled = false;
  _client_id = 0;
  _ws.closeAll();
}

void WebCompanionInterface::handleText(AsyncWebSocketClient* client, const char* text, size_t len) {
  if (len < 6 || memcmp(text, "auth:", 5) != 0) return;

  if (_lockout_until && (long)(millis() - _lockout_until) < 0) {
    client->text("locked");
    return;
  }

  char pin_str[12];
  snprintf(pin_str, sizeof(pin_str), "%lu", (unsigned long)_pin);
  bool ok = _isEnabled && _pin != 0 && (len - 5) == strlen(pin_str) && memcmp(&text[5], pin_str, len - 5) == 0;

  if (ok) {
    _auth_fails = 0;
    _lockout_until = 0;
    uint32_t prev = _client_id;
    if (prev != 0 && prev != client->id()) {
      _ws.close(prev);    // only one web client at a time
    }
    portENTER_CRITICAL(&_mux);
    _recv_queue_len = 0;
    portEXIT_CRITICAL(&_mux);
    _client_id = client->id();
    client->text("ok");
  } else {
    if (++_auth_fails >= WEB_MAX_AUTH_FAILS) {
      _auth_fails = 0;
      _lockout_until = millis() + WEB_AUTH_LOCKOUT_MILLIS;
      if (_lockout_until == 0) _lockout_until = 1;
    }
    client->text("denied");
  }
}

void WebCompanionInterface::onWsEvent(AsyncWebSocketClient* client, AwsEventType type, void* arg, uint8_t* data, size_t len) {
  if (type == WS_EVT_DISCONNECT) {
    if (client->id() == _client_id) _client_id = 0;
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    if (!info->final || info->index != 0 || info->len != len) return;   // only whole, unfragmented messages

    if (info->opcode == WS_TEXT) {
      handleText(client, (const char*)data, len);
    } else if (info->opcode == WS_BINARY && client->id() == _client_id && len > 0 && len <= MAX_FRAME_SIZE) {
      if (data[0] == CMD_EXPORT_PRIVATE_KEY || data[0] == CMD_IMPORT_PRIVATE_KEY) return;

      portENTER_CRITICAL(&_mux);
      if (_recv_queue_len < WEB_RECV_QUEUE_SIZE) {
        _recv_queue[_recv_queue_len].len = len;
        memcpy(_recv_queue[_recv_queue_len].buf, data, len);
        _recv_queue_len++;
      }
      portEXIT_CRITICAL(&_mux);
    }
  }
}

bool WebCompanionInterface::isWriteBusy() const {
  return false;
}

size_t WebCompanionInterface::writeFrame(const uint8_t src[], size_t len) {
  if (len > MAX_FRAME_SIZE) return 0;

  uint32_t id = _client_id;
  if (!_isEnabled || id == 0 || len == 0) return 0;

  AsyncWebSocketClient* client = _ws.client(id);
  if (client == NULL || !client->canSend()) return 0;

  client->binary(src, len);
  return len;
}

size_t WebCompanionInterface::checkRecvFrame(uint8_t dest[]) {
  static unsigned long next_cleanup = 0;
  if ((long)(millis() - next_cleanup) > 0) {
    _ws.cleanupClients();
    next_cleanup = millis() + 2000;
  }

  size_t len = 0;
  portENTER_CRITICAL(&_mux);
  if (_isEnabled && _recv_queue_len > 0) {
    len = _recv_queue[0].len;
    memcpy(dest, _recv_queue[0].buf, len);
    _recv_queue_len--;
    for (int i = 0; i < _recv_queue_len; i++) {   // delete top item from queue
      _recv_queue[i] = _recv_queue[i + 1];
    }
  }
  portEXIT_CRITICAL(&_mux);
  return len;
}
