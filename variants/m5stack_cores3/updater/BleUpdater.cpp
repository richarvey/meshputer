#include "BleUpdater.h"
#include <BLEDevice.h>
#include <esp_coexist.h>
#include <esp_gap_ble_api.h>
#include <esp_gattc_api.h>

#define APP_ID           0x55
#define WINDOW           8       // packets between two receipts, as recommended for this bootloader
#define DEVICE_TIMEOUT   12000   // forget a node that has not been heard for so long

BleUpdater* BleUpdater::_self = nullptr;

// 00001530-1212-EFDE-1523-785FEABCD123, the third and fourth last byte make the difference
static const uint8_t DFU_UUID[16] = { 0x23, 0xD1, 0xBC, 0xEA, 0x5F, 0x78, 0x23, 0x15, 0xDE, 0xEF, 0x12, 0x12, 0x30, 0x15, 0x00, 0x00 };
enum : uint8_t { DFU_SERVICE = 0x30, DFU_CONTROL = 0x31, DFU_PACKET = 0x32, DFU_REVISION = 0x34 };

static esp_bt_uuid_t uuidOf(uint8_t which) {
  esp_bt_uuid_t u;
  u.len = ESP_UUID_LEN_128;
  memcpy(u.uuid.uuid128, DFU_UUID, 16);
  u.uuid.uuid128[12] = which;
  return u;
}

// ------------------------------------------------ called by the Bluetooth stack ------------------------------------------------

void BleUpdater::gattc(int event, uint8_t gattc_if, void* param) {
  BleUpdater* u = _self;
  auto p = (esp_ble_gattc_cb_param_t*)param;
  if (event == ESP_GATTC_REG_EVT) {
    if (p->reg.app_id != APP_ID) return;
    if (p->reg.status == ESP_GATT_OK) u->_if = gattc_if;
  } else if (gattc_if != u->_if || !u->working()) {   // it is also told about phones that come and go
    return;
  }
  Event e = {};
  e.type = event;
  switch (event) {
    case ESP_GATTC_REG_EVT:            e.status = p->reg.status; break;
    case ESP_GATTC_OPEN_EVT:
      e.status = p->open.status;
      if (e.status == ESP_GATT_OK) { u->_conn = p->open.conn_id; u->_connected = true; }
      break;
    case ESP_GATTC_DISCONNECT_EVT:
      if (u->_connected && p->disconnect.conn_id != u->_conn) return;
      u->_connected = false;
      e.status = p->disconnect.reason;
      break;
    case ESP_GATTC_CFG_MTU_EVT:        e.status = p->cfg_mtu.status; if (e.status == ESP_GATT_OK) u->_mtu = p->cfg_mtu.mtu; break;
    case ESP_GATTC_SEARCH_RES_EVT:     u->_first = p->search_res.start_handle; u->_last = p->search_res.end_handle; return;
    case ESP_GATTC_SEARCH_CMPL_EVT:    e.status = p->search_cmpl.status; break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT: e.status = p->reg_for_notify.status; break;
    case ESP_GATTC_WRITE_DESCR_EVT:    e.status = p->write.status; break;
    case ESP_GATTC_CONGEST_EVT:        u->_congested = p->congest.congested; return;
    case ESP_GATTC_WRITE_CHAR_EVT:
      if (p->write.handle != u->_control) return;   // packets are counted by the receipts
      e.status = p->write.status;
      break;
    case ESP_GATTC_READ_CHAR_EVT:
      e.status = p->read.status;
      if (e.status == ESP_GATT_OK) { e.len = min<int>(p->read.value_len, sizeof(e.data)); memcpy(e.data, p->read.value, e.len); }
      break;
    case ESP_GATTC_NOTIFY_EVT:
      e.handle = p->notify.handle;
      e.len = min<int>(p->notify.value_len, sizeof(e.data));
      memcpy(e.data, p->notify.value, e.len);
      break;
    default: return;
  }
  xQueueSend(u->_events, &e, pdMS_TO_TICKS(50));
}

void BleUpdater::gap(int event, void* param) {
  auto p = (esp_ble_gap_cb_param_t*)param;
  if (event != ESP_GAP_BLE_SCAN_RESULT_EVT || p->scan_rst.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) return;
  if (_self->_phase == OFF || _self->_phase >= DONE) return;
  _self->seen(p->scan_rst.bda, p->scan_rst.ble_addr_type, p->scan_rst.rssi, p->scan_rst.ble_adv, p->scan_rst.adv_data_len + p->scan_rst.scan_rsp_len);
}

void BleUpdater::seen(const uint8_t* addr, uint8_t type, int rssi, const uint8_t* adv, int len) {
  Device d = {};
  memcpy(d.addr, addr, 6);
  d.addr_type = type;
  d.rssi = rssi;
  d.seen = millis();
  for (int i = 0; i + 1 < len && adv[i]; i += adv[i] + 1) {
    int n = adv[i] - 1;
    const uint8_t* v = adv + i + 2;
    if (i + 1 + adv[i] > len) break;
    if ((adv[i + 1] == 0x06 || adv[i + 1] == 0x07)) {          // 128-bit services
      for (int k = 0; k + 16 <= n; k += 16) if (memcmp(v + k, DFU_UUID, 16) == 0) d.bootloader = true;
    } else if (adv[i + 1] == 0x08 || adv[i + 1] == 0x09) {      // name
      n = min<int>(n, sizeof(d.name) - 1);
      for (int k = 0; k < n; k++) d.name[k] = v[k] >= ' ' && v[k] < 0x7F ? v[k] : '?';
      d.name[n] = 0;
    }
  }
  size_t nl = strlen(d.name);
  if (!d.bootloader && !(nl > 4 && strcmp(d.name + nl - 4, "_OTA") == 0)) return;

  xSemaphoreTake(_lock, portMAX_DELAY);
  int slot = -1, oldest = 0;
  for (int i = 0; i < _num_devices; i++) {
    if (memcmp(_devices[i].addr, d.addr, 6) == 0) slot = i;
    if (_devices[i].seen < _devices[oldest].seen) oldest = i;
  }
  if (slot < 0) slot = _num_devices < MAX_DEVICES ? _num_devices++ : oldest;
  else if (d.name[0] == 0) memcpy(d.name, _devices[slot].name, sizeof(d.name));
  _devices[slot] = d;
  xSemaphoreGive(_lock);
}

// ------------------------------------------------ for the user interface ------------------------------------------------

int BleUpdater::devices(Device* dest, int max) {
  if (_lock == nullptr) return 0;
  xSemaphoreTake(_lock, portMAX_DELAY);
  int n = 0;
  for (int i = 0; i < _num_devices && n < max; i++) {
    if (millis() - _devices[i].seen < DEVICE_TIMEOUT) dest[n++] = _devices[i];
  }
  xSemaphoreGive(_lock);
  return n;
}

bool BleUpdater::start() {
  if (!BLEDevice::getInitialized()) return false;   // main.cpp does that, also when Bluetooth is switched off in the settings
  _self = this;
  // each time: bitchat uses them too
  BLEDevice::setCustomGapHandler([](esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t* p) { gap(e, p); });
  BLEDevice::setCustomGattcHandler([](esp_gattc_cb_event_t e, esp_gatt_if_t i, esp_ble_gattc_cb_param_t* p) { gattc(e, i, p); });
  if (_task) return true;
  if (_events == nullptr) _events = xQueueCreate(24, sizeof(Event));
  if (_lock == nullptr) _lock = xSemaphoreCreateMutex();
  if (_events == nullptr || _lock == nullptr) return false;
  return xTaskCreatePinnedToCore([](void* u) { ((BleUpdater*)u)->run(); }, "updater", 6144, this, 2, &_task, 0) == pdPASS;
}

bool BleUpdater::scan() {
  if (working() || _phase == SCANNING) return _phase == SCANNING;
  if (!start()) return false;
  xSemaphoreTake(_lock, portMAX_DELAY);
  _num_devices = 0;
  xSemaphoreGive(_lock);
  _phase = SCANNING;
  xTaskNotifyGive(_task);
  return true;
}

void BleUpdater::stop() {
  if (_phase != SCANNING) return;   // DONE and FAILED stay, to be shown
  _phase = OFF;
  xTaskNotifyGive(_task);
}

bool BleUpdater::update(const Device& target, const DfuPackage& package) {
  if (working() || !start()) return false;
  _target = target;
  _package = package;
  _sent = 0;
  _erased = target.bootloader;   // may have no firmware as it is
  _error = "";
  _started = millis();
  _phase = CONNECTING;
  xTaskNotifyGive(_task);
  return true;
}

// ------------------------------------------------ the task ------------------------------------------------

void BleUpdater::run() {
  bool scanning = false;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (_phase == SCANNING && !scanning) scanning = startScan();
    if (_phase != SCANNING && scanning) { stopScan(); scanning = false; }
    if (_phase == CONNECTING) {
      esp_coex_preference_set(ESP_COEX_PREFER_BT);
      runUpdate();
      disconnect();
      esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
      _ended = millis();
      _phase = _error[0] ? FAILED : DONE;
    }
  }
}

bool BleUpdater::startScan() {
  esp_ble_scan_params_t s = {};
  s.scan_type = BLE_SCAN_TYPE_ACTIVE;
  s.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
  s.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
  s.scan_interval = 160;   // 100 ms, listening for half of it: WiFi needs the antenna too
  s.scan_window = 80;
  s.scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE;
  if (esp_ble_gap_set_scan_params(&s) != ESP_OK) return false;
  delay(100);              // there is an event for it, but nothing to do if it fails
  return esp_ble_gap_start_scanning(0) == ESP_OK;
}

void BleUpdater::stopScan() {
  esp_ble_gap_stop_scanning();
  delay(150);
}

// \returns false on a timeout, a lost connection, or when it did not work out
bool BleUpdater::wait(uint8_t type, uint32_t timeout, Event* event) {
  uint32_t from = millis();
  Event e;
  while (millis() - from < timeout) {
    if (xQueueReceive(_events, &e, pdMS_TO_TICKS(50)) != pdTRUE) continue;
    if (e.type == type) {
      if (event) *event = e;
      return type == ESP_GATTC_DISCONNECT_EVT || e.status == ESP_GATT_OK;
    }
    if (e.type == ESP_GATTC_DISCONNECT_EVT && type != ESP_GATTC_OPEN_EVT) return false;
  }
  return false;
}

bool BleUpdater::send(uint16_t handle, const uint8_t* data, size_t len, bool confirmed) {
  if (!_connected) return false;
  return esp_ble_gattc_write_char(_if, _conn, handle, len, (uint8_t*)data, confirmed ? ESP_GATT_WRITE_TYPE_RSP : ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE) == ESP_OK;
}

bool BleUpdater::control(const uint8_t* data, size_t len) { return send(_control, data, len, true); }
bool BleUpdater::packet(const uint8_t* data, size_t len) { return !_congested && send(_packet, data, len, false); }

void BleUpdater::disconnect() {
  if (!_connected) return;
  esp_ble_gattc_close(_if, _conn);
  wait(ESP_GATTC_DISCONNECT_EVT, 3000);
  _connected = false;
}

bool BleUpdater::connect(const Device& d) {
  Event e;
  if (_if == 0xFF) {
    xQueueReset(_events);
    esp_ble_gattc_app_register(APP_ID);
    if (!wait(ESP_GATTC_REG_EVT, 3000)) return false;
  }
  esp_bd_addr_t addr;
  memcpy(addr, d.addr, 6);
  for (int attempt = 0; attempt < 3; attempt++) {
    disconnect();
    if (attempt) delay(700);
    xQueueReset(_events);
    _mtu = 23;
    _first = _last = _control = _packet = 0;
    _congested = false;
    esp_ble_gattc_cache_refresh(addr);   // bootloader and firmware can have the same address, but not the same services
    esp_ble_gap_set_prefer_conn_params(addr, 6, 12, 0, 600);   // 7.5-15 ms, give up after 6 s
    if (esp_ble_gattc_open(_if, addr, (esp_ble_addr_type_t)d.addr_type, true) != ESP_OK) continue;
    if (!wait(ESP_GATTC_OPEN_EVT, 35000)) continue;   // the stack itself gives up after 30 s

    if (esp_ble_gattc_send_mtu_req(_if, _conn) == ESP_OK) wait(ESP_GATTC_CFG_MTU_EVT, 5000);   // stays 23 if refused
    esp_bt_uuid_t service = uuidOf(DFU_SERVICE);
    if (esp_ble_gattc_search_service(_if, _conn, &service) != ESP_OK || !wait(ESP_GATTC_SEARCH_CMPL_EVT, 20000) || !_first) continue;

    auto find = [&](uint8_t which) -> uint16_t {
      esp_gattc_char_elem_t c;
      uint16_t n = 1;
      return esp_ble_gattc_get_char_by_uuid(_if, _conn, _first, _last, uuidOf(which), &c, &n) == ESP_GATT_OK && n ? c.char_handle : 0;
    };
    uint16_t revision = find(DFU_REVISION);
    _packet = find(DFU_PACKET);
    _control = find(DFU_CONTROL);
    if (!_control || !_packet) continue;
    _app_mode = !d.bootloader;
    if (revision && esp_ble_gattc_read_char(_if, _conn, revision, ESP_GATT_AUTH_REQ_NONE) == ESP_OK
        && wait(ESP_GATTC_READ_CHAR_EVT, 5000, &e) && e.len >= 2) _app_mode = e.data[0] == 1 && e.data[1] == 0;

    esp_bt_uuid_t cccd;
    cccd.len = ESP_UUID_LEN_16;
    cccd.uuid.uuid16 = ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
    esp_gattc_descr_elem_t descr;
    uint16_t n = 1;
    if (esp_ble_gattc_register_for_notify(_if, addr, _control) != ESP_OK || !wait(ESP_GATTC_REG_FOR_NOTIFY_EVT, 5000)) continue;
    if (esp_ble_gattc_get_descr_by_char_handle(_if, _conn, _control, cccd, &descr, &n) != ESP_GATT_OK || n == 0) continue;
    uint8_t on[2] = { 1, 0 };
    if (esp_ble_gattc_write_char_descr(_if, _conn, descr.handle, 2, on, ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE) != ESP_OK) continue;
    if (wait(ESP_GATTC_WRITE_DESCR_EVT, 5000) && _connected) return true;
  }
  return false;
}

// The bootloader answers at the address of the node, or one above it (only the last byte counts up)
bool BleUpdater::enter(const Device& from, uint32_t timeout) {
  xSemaphoreTake(_lock, portMAX_DELAY);
  _num_devices = 0;
  xSemaphoreGive(_lock);
  if (!startScan()) return false;
  Device found;
  bool ok = false;
  for (uint32_t t = millis(); !ok && millis() - t < timeout; delay(100)) {
    Device d[MAX_DEVICES];
    int n = devices(d, MAX_DEVICES);
    for (int i = 0; i < n && !ok; i++) {
      uint8_t up = d[i].addr[5] - from.addr[5];
      if (d[i].bootloader && memcmp(d[i].addr, from.addr, 5) == 0 && (up == 0 || (up == 1 && !from.bootloader))) { found = d[i]; ok = true; }
    }
  }
  stopScan();
  if (!ok || !connect(found) || _app_mode) return false;
  _target = found;
  return true;
}

void BleUpdater::transfer() {
  Event e;
  while (_transfer.active()) {
    if (xQueueReceive(_events, &e, pdMS_TO_TICKS(5)) == pdTRUE) {
      if (e.type == ESP_GATTC_DISCONNECT_EVT) _transfer.onDisconnect();
      else if (e.type == ESP_GATTC_WRITE_CHAR_EVT) _transfer.onWritten(e.status == ESP_GATT_OK, millis());
      else if (e.type == ESP_GATTC_NOTIFY_EVT && e.handle == _control) _transfer.onNotify(e.data, e.len, millis());
    }
    _transfer.loop(millis());
    _sent = _transfer.sent();
    if (_transfer.erased()) _erased = true;
    switch (_transfer.state()) {
      case DfuTransfer::ERASING: _phase = ERASING; break;
      case DfuTransfer::PREPARING: case DfuTransfer::SENDING: _phase = SENDING; break;
      case DfuTransfer::CHECKING: case DfuTransfer::ACTIVATING: _phase = CHECKING; break;
      default: break;
    }
  }
}

void BleUpdater::runUpdate() {
  delay(200);   // after scanning
  if (!connect(_target)) { _error = "Could not connect to it"; return; }

  if (_app_mode) {   // its firmware is still running
    _phase = RESTARTING;
    const uint8_t cmd[] = { 1, 4 };
    if (!control(cmd, sizeof(cmd))) { _error = "It did not accept the update"; return; }
    if (!wait(ESP_GATTC_DISCONNECT_EVT, 8000)) { _error = "It did not restart for the update"; return; }
    _connected = false;
    if (!enter(_target, 40000)) { _error = "Its bootloader was not found"; return; }
  }

  // Once erased it has to work out, so do not give up easily. A node stuck in an earlier update is restarted first
  int careful = 0;   // 1 = wait for receipts more often, 2 = smallest packets
  for (int attempt = 0; ; attempt++) {
    size_t chunk = careful > 1 ? 20 : constrain(_mtu - 3, 20, 244);
    int window = careful == 1 ? WINDOW / 2 : WINDOW;
    _transfer.begin(*this, _package.init, _package.init_len, _package.firmware, _package.firmware_len, chunk, window, millis());
    transfer();
    for (int again = 0; again < 5 && _transfer.resumable(); again++) {   // it keeps what it has got
      _phase = RECONNECTING;
      if (!enter(_target, 20000)) continue;
      chunk = min<size_t>(chunk, max(_mtu - 3, 20));
      _transfer.resume(*this, chunk, window, millis());
      transfer();
    }
    if (_transfer.state() == DfuTransfer::DONE) return;
    if (attempt == 3 || !(_erased || _transfer.needsReset())) break;
    if (!_transfer.needsReset()) careful++;

    _phase = RESTARTING;
    if (_connected) {
      const uint8_t reset[] = { 6 };
      if (control(reset, 1)) wait(ESP_GATTC_DISCONNECT_EVT, 8000);
      disconnect();
    }
    if (!enter(_target, 40000)) break;
  }
  _error = _transfer.error();
}
