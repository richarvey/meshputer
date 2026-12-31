#include "BleLinks.h"
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <esp_gap_ble_api.h>
#include <esp_gattc_api.h>
#include <esp_gatts_api.h>

#define APP_ID            0x56
#define COMPANION_MTU     176      // as set by SerialBLEInterface
#define MAX_PACKET        512      // longest value Bluetooth allows
#define MAX_FLYING        4
// WiFi, scanning and all links share one radio. The timeout of phones and PCs is often below a second, too short for that
#define CONN_MIN          12       // 15 ms, in 1.25 ms
#define CONN_MAX          24
#define CONN_TIMEOUT      500      // 5 s, in 10 ms
#define SCAN_ON           4000     // ms
#define SCAN_OFF          14000
#define GRACE             12000    // for a phone to connect to us, before we connect to it
#define SUBSCRIBE_TIMEOUT 30000    // somebody who connects for something else has to go
#define STEP_TIMEOUT      8000
#define NOT_AGAIN         (15 * 60000UL)

using namespace bitchat;

BleLinks* BleLinks::_self = nullptr;

// F47B5E2D-4A9E-4C5A-9B3F-8E1D2C3A4B5C and A1B2C3D4-E5F6-4A5B-8C9D-0E1F2A3B4C5D, last byte first
static const uint8_t SERVICE[16] = { 0x5C, 0x4B, 0x3A, 0x2C, 0x1D, 0x8E, 0x3F, 0x9B, 0x5A, 0x4C, 0x9E, 0x4A, 0x2D, 0x5E, 0x7B, 0xF4 };
static const uint8_t PACKETS[16] = { 0x5D, 0x4C, 0x3B, 0x2A, 0x1F, 0x0E, 0x9D, 0x8C, 0x5B, 0x4A, 0xF6, 0xE5, 0xD4, 0xC3, 0xB2, 0xA1 };

static esp_bt_uuid_t uuid128(const uint8_t* b) {
  esp_bt_uuid_t u;
  u.len = ESP_UUID_LEN_128;
  memcpy(u.uuid.uuid128, b, 16);
  return u;
}

enum : uint8_t { SERVER, CLIENT, FOUND, ADVERTISING };

// ------------------------------------------------ called by the Bluetooth stack ------------------------------------------------

void BleLinks::post(uint8_t source, uint8_t type, uint8_t status, uint16_t conn, uint16_t handle, uint16_t value, const uint8_t* addr, const uint8_t* data, size_t len) {
  auto e = (Event*)ps_malloc(sizeof(Event) + len);
  if (e == nullptr) { _dropped++; return; }
  e->source = source;
  e->type = type;
  e->status = status;
  e->conn = conn;
  e->handle = handle;
  e->value = value;
  e->len = len;
  if (addr) memcpy(e->addr, addr, 6);
  if (len) memcpy(e->data, data, len);
  if (xQueueSend(_events, &e, source == FOUND ? 0 : pdMS_TO_TICKS(20)) != pdTRUE) { ::free(e); _dropped++; }
}

void BleLinks::gatts(int event, uint8_t gatts_if, void* param) {
  BleLinks* b = _self;
  auto p = (esp_ble_gatts_cb_param_t*)param;
  if (event == ESP_GATTS_CREATE_EVT) b->_server_if = gatts_if;
  if (b->_state == OFF) return;
  switch (event) {
    case ESP_GATTS_CONNECT_EVT:    b->post(SERVER, event, 0, p->connect.conn_id, 0, 0, p->connect.remote_bda); break;
    case ESP_GATTS_DISCONNECT_EVT: b->post(SERVER, event, p->disconnect.reason, p->disconnect.conn_id, 0, 0, p->disconnect.remote_bda); break;
    case ESP_GATTS_MTU_EVT:        b->post(SERVER, event, 0, p->mtu.conn_id, 0, p->mtu.mtu, nullptr); break;
    case ESP_GATTS_CONF_EVT:       b->post(SERVER, event, p->conf.status, p->conf.conn_id, p->conf.handle, 0, nullptr); break;
    case ESP_GATTS_CONGEST_EVT:    b->post(SERVER, event, 0, p->congest.conn_id, 0, p->congest.congested, nullptr); break;
    case ESP_GATTS_EXEC_WRITE_EVT: b->post(SERVER, event, p->exec_write.exec_write_flag, p->exec_write.conn_id, 0, 0, p->exec_write.bda); break;
    case ESP_GATTS_WRITE_EVT:
      if (p->write.handle == b->_handle || p->write.handle == b->_cccd)
        b->post(SERVER, event, p->write.is_prep, p->write.conn_id, p->write.handle, p->write.offset, p->write.bda, p->write.value, p->write.len);
      break;
    default: break;
  }
}

void BleLinks::gattc(int event, uint8_t gattc_if, void* param) {
  BleLinks* b = _self;
  auto p = (esp_ble_gattc_cb_param_t*)param;
  if (event == ESP_GATTC_REG_EVT) {
    if (p->reg.app_id == APP_ID && p->reg.status == ESP_GATT_OK) b->_client_if = gattc_if;
    return;
  }
  if (gattc_if != b->_client_if || b->_state == OFF) return;
  switch (event) {
    case ESP_GATTC_OPEN_EVT:           b->post(CLIENT, event, p->open.status, p->open.conn_id, 0, 0, p->open.remote_bda); break;
    case ESP_GATTC_DISCONNECT_EVT:     b->post(CLIENT, event, p->disconnect.reason, p->disconnect.conn_id, 0, 0, p->disconnect.remote_bda); break;
    case ESP_GATTC_CFG_MTU_EVT:        b->post(CLIENT, event, p->cfg_mtu.status, p->cfg_mtu.conn_id, 0, p->cfg_mtu.mtu, nullptr); break;
    case ESP_GATTC_SEARCH_RES_EVT:     b->post(CLIENT, event, 0, p->search_res.conn_id, p->search_res.start_handle, p->search_res.end_handle, nullptr); break;
    case ESP_GATTC_SEARCH_CMPL_EVT:    b->post(CLIENT, event, p->search_cmpl.status, p->search_cmpl.conn_id, 0, 0, nullptr); break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT: b->post(CLIENT, event, p->reg_for_notify.status, 0, p->reg_for_notify.handle, 0, nullptr); break;
    case ESP_GATTC_WRITE_DESCR_EVT:    b->post(CLIENT, event, p->write.status, p->write.conn_id, p->write.handle, 0, nullptr); break;
    case ESP_GATTC_WRITE_CHAR_EVT:     b->post(CLIENT, event, p->write.status, p->write.conn_id, p->write.handle, 0, nullptr); break;
    case ESP_GATTC_CONGEST_EVT:        b->post(CLIENT, event, 0, p->congest.conn_id, 0, p->congest.congested, nullptr); break;
    case ESP_GATTC_NOTIFY_EVT:         b->post(CLIENT, event, 0, p->notify.conn_id, p->notify.handle, 0, nullptr, p->notify.value, p->notify.value_len); break;
    default: break;
  }
}

void BleLinks::gap(int event, void* param) {
  BleLinks* b = _self;
  auto p = (esp_ble_gap_cb_param_t*)param;
  if (b->_state == OFF) return;
  if (event == ESP_GAP_BLE_ADV_START_COMPLETE_EVT) {
    b->post(ADVERTISING, 0, p->adv_start_cmpl.status, 0, 0, 0, nullptr);
    return;
  }
  if (event != ESP_GAP_BLE_SCAN_RESULT_EVT || p->scan_rst.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) return;
  const uint8_t* adv = p->scan_rst.ble_adv;
  int len = p->scan_rst.adv_data_len + p->scan_rst.scan_rsp_len;
  bool ours = false;
  const uint8_t* id = nullptr;
  for (int i = 0; i + 1 < len; ) {              // what they announce, and what they answer
    int n = adv[i];
    if (n == 0) { i++; continue; }
    if (i + 1 + n > len) break;
    uint8_t t = adv[i + 1];
    const uint8_t* v = adv + i + 2;
    if (t == 0x06 || t == 0x07) for (int k = 0; k + 16 <= n - 1; k += 16) ours |= memcmp(v + k, SERVICE, 16) == 0;
    if (t == 0x21 && n >= 17 && memcmp(v, SERVICE, 16) == 0) { ours = true; if (n == 25) id = v + 16; }
    i += 1 + n;
  }
  if (ours) b->post(FOUND, 0, p->scan_rst.ble_addr_type, 0, 0, (uint16_t)p->scan_rst.rssi, p->scan_rst.bda, id, id ? 8 : 0);
}

// ------------------------------------------------ on and off ------------------------------------------------

bool BleLinks::start(Mesh& mesh, BLEServer* server) {
  if (_state == ON) return true;
  if (_state == STOPPING || server == nullptr) return false;
  if (_events == nullptr) _events = xQueueCreate(64, sizeof(Event*));
  if (_connected == nullptr) _connected = (uint8_t(*)[8])calloc(8, 8);
  if (_events == nullptr || _connected == nullptr) return false;
  _self = this;
  _mesh = &mesh;
  BLEDevice::setCustomGapHandler([](esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t* p) { gap(e, p); });
  BLEDevice::setCustomGattcHandler([](esp_gattc_cb_event_t e, esp_gatt_if_t i, esp_ble_gattc_cb_param_t* p) { gattc(e, i, p); });
  BLEDevice::setCustomGattsHandler([](esp_gatts_cb_event_t e, esp_gatt_if_t i, esp_ble_gatts_cb_param_t* p) { gatts(e, i, p); });
  BLEDevice::setMTU(MAX_PACKET + 5);
  if (_service == nullptr) {
    _service = server->createService(BLEUUID((uint8_t*)SERVICE, 16, false), 8);
    _char = _service->createCharacteristic(BLEUUID((uint8_t*)PACKETS, 16, false),
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR | BLECharacteristic::PROPERTY_NOTIFY);
    _char->addDescriptor(new BLE2902());
  }
  _service->start();
  _handle = _char->getHandle();
  _cccd = _char->getDescriptorByUUID((uint16_t)0x2902)->getHandle();
  if (_client_if == 0xFF) esp_ble_gattc_app_register(APP_ID);

  static const uint8_t flags_uuid[5] = { 2, 0x01, 0x06, 17, 0x07 };
  uint8_t adv[21], rsp[26] = { 25, 0x21 };
  memcpy(adv, flags_uuid, 5);
  memcpy(adv + 5, SERVICE, 16);
  memcpy(rsp + 2, SERVICE, 16);
  memcpy(rsp + 18, mesh.id().b, 8);
  esp_ble_gap_config_adv_data_raw(adv, sizeof(adv));
  esp_ble_gap_config_scan_rsp_data_raw(rsp, sizeof(rsp));

  memset(_found, 0, sizeof(_found));
  _num_connected = 0;
  _step = IDLE;
  _opening = -1;
  _advertising = _scanning = false;
  _advertise_at = millis() + 300;
  _scan_at = millis() + 3000;
  _state = ON;
  return true;
}

void BleLinks::stop() {
  if (_state != ON) return;
  _mesh->leave();
  _state = STOPPING;
  _closing = false;
  _stop_at = _now;
  esp_ble_gap_stop_advertising();
  scan(false);
}

void BleLinks::loop(uint32_t now) {
  _now = now;
  if (_state == OFF) return;
  Event* e;
  for (int i = 0; i < 64 && xQueueReceive(_events, &e, 0) == pdTRUE; i++) {
#ifdef UI_REMOTE
    if (e->source == SERVER ? e->type == ESP_GATTS_DISCONNECT_EVT : e->type == ESP_GATTC_DISCONNECT_EVT) Serial.printf("%u: link gone, %s conn %d reason %x\n", (unsigned)now, e->source == SERVER ? "theirs" : "ours", e->conn, e->status);
#endif
    onEvent(*e);
    ::free(e);
  }
  for (int i = 0; i < MAX_LINKS; i++) if (_links[i].used) pump(i);

  if (_state == STOPPING) {
    uint32_t t = now - _stop_at;
    int left = 0;
    for (auto& l : _links) left += l.used;
    if (t > 400 && t < 2500 && (left || _num_connected)) {   // time to say goodbye
      if (!_closing) for (int i = 0; i < MAX_LINKS; i++) if (_links[i].used) close(i);
      _closing = true;
      return;
    }
    if (t <= 400) return;
    for (int i = 0; i < MAX_LINKS; i++) if (_links[i].used) free(i);
    _state = OFF;
    while (xQueueReceive(_events, &e, 0) == pdTRUE) ::free(e);
    _service->stop();
    BLEDevice::setMTU(COMPANION_MTU);
    return;
  }

  if (_step != IDLE && now - _step_at > (_step == OPENING ? 20000 : STEP_TIMEOUT)) giveUp();
  for (int i = 0; i < MAX_LINKS; i++) {
    if (_links[i].used && !_links[i].up && i != _opening && now - _links[i].since > SUBSCRIBE_TIMEOUT) close(i);
  }
  if (!_advertising && _num_connected < MAX_DEVICES && (int32_t)(now - _advertise_at) >= 0) advertise();
  bool busy = false;
  for (auto& l : _links) busy = busy || (l.used && l.count > 2);
  if (busy && _scanning) _scan_at = now;       // a file is on its way, that needs the radio
  if ((int32_t)(now - _scan_at) >= 0 && _step == IDLE) {
    bool on = !busy && !_scanning && _num_connected < MAX_DEVICES - 1;   // the last place is for a phone
    scan(on);
    _scan_at = now + (on ? SCAN_ON : SCAN_OFF);
  }
  if (_step == IDLE && _num_connected < MAX_DEVICES - 1) connectNext();
}

void BleLinks::advertise() {
  esp_ble_adv_params_t p = {};
  p.adv_int_min = 0xA0;    // 100-150 ms
  p.adv_int_max = 0xF0;
  p.adv_type = ADV_TYPE_IND;
  p.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
  p.channel_map = ADV_CHNL_ALL;
  p.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
  _advertising = esp_ble_gap_start_advertising(&p) == ESP_OK;
  _advertise_at = _now + 2000;
}

void BleLinks::scan(bool on) {
  if (on == _scanning) return;
  if (on) {
    esp_ble_scan_params_t s = {};
    s.scan_type = BLE_SCAN_TYPE_ACTIVE;
    s.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
    s.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
    s.scan_interval = 160;
    s.scan_window = 80;      // WiFi needs the antenna too
    s.scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE;
    esp_ble_gap_set_scan_params(&s);
    esp_ble_gap_start_scanning(0);
  } else {
    esp_ble_gap_stop_scanning();
  }
  _scanning = on;
}

// ------------------------------------------------ links ------------------------------------------------

int BleLinks::numLinks() const {
  int n = 0;
  for (auto& l : _links) n += l.used && l.up;
  return n;
}

bool BleLinks::info(int i, Info& d) const {
  if (i < 0 || i >= MAX_LINKS || !_links[i].used || !_links[i].up) return false;
  d.client = _links[i].client;
  d.mtu = _links[i].mtu;
  d.queued = _links[i].count;
  memcpy(d.addr, _links[i].addr, 6);
  return true;
}

int BleLinks::find(bool client, uint16_t conn) const {
  for (int i = 0; i < MAX_LINKS; i++) if (_links[i].used && _links[i].client == client && _links[i].conn == conn && i != (_step == OPENING ? _opening : -1)) return i;
  return -1;
}

int BleLinks::add(bool client, uint16_t conn, const uint8_t* addr) {
  for (int i = 0; i < MAX_LINKS; i++) {
    Link& l = _links[i];
    if (l.used) continue;
    memset(&l, 0, sizeof(l));
    l.used = true;
    l.client = client;
    l.conn = conn;
    l.mtu = 23;
    l.since = _now;
    memcpy(l.addr, addr, 6);
    return i;
  }
  return -1;
}

void BleLinks::free(int i) {
  Link& l = _links[i];
  if (l.up) _mesh->linkDown(i);
  for (; l.count; l.count--, l.first = (l.first + 1) % QUEUE) ::free(l.out[l.first].data);
  ::free(l.part);
  l.part = nullptr;
  l.used = l.up = false;
  if (i == _opening) { _opening = -1; _step = IDLE; }
}

// the stack tells when it is done
void BleLinks::close(int i) {
  Link& l = _links[i];
  l.since = _now;            // try again later if nothing happens
  if (l.client) esp_ble_gattc_close(_client_if, l.conn);
  else esp_ble_gatts_close(_server_if, l.conn);
}

void BleLinks::up(int i) {
  Link& l = _links[i];
  if (l.up) return;
  l.up = true;
  esp_ble_conn_update_params_t c = {};   // not any earlier: iPhones do not finish the setup then
  memcpy(c.bda, l.addr, 6);
  c.min_int = CONN_MIN;
  c.max_int = CONN_MAX;
  c.timeout = CONN_TIMEOUT;
  esp_ble_gap_update_conn_params(&c);
  esp_ble_gap_set_pkt_data_len(l.addr, 251);
  _mesh->linkUp(i, min<int>(l.mtu - 3, MAX_PACKET));
}

bool BleLinks::send(int i, const uint8_t* data, size_t n) {
  Link& l = _links[i];
  if (!l.used || !l.up || l.count >= QUEUE) { _dropped++; return false; }
  auto copy = (uint8_t*)ps_malloc(n);
  if (copy == nullptr) { _dropped++; return false; }
  memcpy(copy, data, n);
  l.out[(l.first + l.count) % QUEUE] = { copy, (uint16_t)n };
  l.count++;
  return true;
}

void BleLinks::pump(int i) {
  Link& l = _links[i];
  if (l.flying && _now - l.sent_at > (l.confirming ? 31000 : 3000)) l.flying = l.confirming = 0;   // was not told
  while (l.count && !l.congested && l.flying < MAX_FLYING && !l.confirming) {
    Out& o = l.out[l.first];
    // iPhones drop some of the packets that arrive while they are busy. A text is repeated, but a file needs every
    // fragment, so these are written with a response. Nothing else can be written until that is there
    bool confirm = l.client && o.data[1] == FRAGMENT;
    if (confirm && l.flying) break;
    esp_err_t r = l.client
      ? esp_ble_gattc_write_char(_client_if, l.conn, l.handle, o.len, o.data, confirm ? ESP_GATT_WRITE_TYPE_RSP : ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE)
      : esp_ble_gatts_send_indicate(_server_if, l.conn, _handle, o.len, o.data, false);
    l.sent_at = _now;
    if (r != ESP_OK) break;
    ::free(o.data);
    l.first = (l.first + 1) % QUEUE;
    l.count--;
    l.flying++;
    l.confirming = confirm;
  }
}

void BleLinks::received(int i, const uint8_t* data, size_t n) {
  if (_state != ON) return;
  Link& l = _links[i];
  if (!l.up) return;
  _mesh->receive(i, data, n);
  if (!l.used || !l.up || !l.client) return;

  // We connected to somebody who is connected already: one of both is enough
  const Mesh::Peer* p = _mesh->peer(_mesh->linkedPeer(i));
  if (p == nullptr) return;
  if (Found* f = found(l.addr)) { f->id = p->id; f->known = true; f->fails = 0; }
  for (int k = 0; k < MAX_LINKS; k++) {
    if (k == i || !_links[k].used || !_links[k].up || _mesh->linkedPeer(k) != _mesh->linkedPeer(i)) continue;
    if (Found* f = found(l.addr)) f->not_before = _now + NOT_AGAIN;
    if (_now - l.since > 3000) close(i);
    break;
  }
}

// ------------------------------------------------ events ------------------------------------------------

void BleLinks::onEvent(const Event& e) {
  switch (e.source) {
    case SERVER: onServer(e); break;
    case CLIENT: onClient(e); break;
    case FOUND:  onFound(e); break;
    case ADVERTISING: _advertising = e.status == ESP_BT_STATUS_SUCCESS && _state == ON; break;
  }
}

void BleLinks::onServer(const Event& e) {
  int i = find(false, e.conn);
  switch (e.type) {
    case ESP_GATTS_CONNECT_EVT:                 // of anybody, also when we connected to them
      if (_num_connected < 8) memcpy(_connected[_num_connected++], e.addr, 6);
      if (_state != ON) { esp_ble_gatts_close(_server_if, e.conn); return; }
      _advertising = false;                     // it stops with every connection
      _advertise_at = _now + 300;
      if (_opening >= 0 && memcmp(_links[_opening].addr, e.addr, 6) == 0) return;
      if (i >= 0) free(i);
      if (add(false, e.conn, e.addr) < 0) esp_ble_gatts_close(_server_if, e.conn);
      return;
    case ESP_GATTS_DISCONNECT_EVT:
      for (int k = 0; k < _num_connected; k++) {
        if (memcmp(_connected[k], e.addr, 6)) continue;
        memcpy(_connected[k], _connected[--_num_connected], 6);
        break;
      }
      if (!_advertising) _advertise_at = _now + 300;
      if (i >= 0) free(i);
      return;
    case ESP_GATTS_MTU_EVT:
      if (i < 0) return;
      _links[i].mtu = e.value;
      if (_links[i].up) _mesh->linkSize(i, min<int>(e.value - 3, MAX_PACKET));
      return;
    case ESP_GATTS_CONF_EVT:
      if (i >= 0 && _links[i].flying) _links[i].flying--;
      return;
    case ESP_GATTS_CONGEST_EVT:
      if (i >= 0) _links[i].congested = e.value;
      return;
    case ESP_GATTS_WRITE_EVT:
      if (i < 0) {                              // we connected to them, and they use the connection too
        if (_state != ON || (i = add(false, e.conn, e.addr)) < 0) return;
        for (auto& l : _links) if (l.used && l.client && memcmp(l.addr, e.addr, 6) == 0) _links[i].mtu = l.mtu;
      }
      if (e.handle == _cccd) {
        if (e.len >= 1 && (e.data[0] & 3)) up(i);
        else if (_links[i].up) { _links[i].up = false; _links[i].since = _now; _mesh->linkDown(i); }
      } else if (e.status == 0) {
        received(i, e.data, e.len);
      } else {                                  // part of a long one
        Link& l = _links[i];
        if (l.part == nullptr) l.part = (uint8_t*)ps_malloc(2 * MAX_PACKET);
        if (l.part && e.value + e.len <= 2 * MAX_PACKET) { memcpy(l.part + e.value, e.data, e.len); l.part_len = max<int>(l.part_len, e.value + e.len); }
      }
      return;
    case ESP_GATTS_EXEC_WRITE_EVT:
      if (i < 0) return;
      if (e.status == ESP_GATT_PREP_WRITE_EXEC && _links[i].part_len) received(i, _links[i].part, _links[i].part_len);
      _links[i].part_len = 0;
      return;
  }
}

// ------------------------------------------------ connecting to others ------------------------------------------------

BleLinks::Found* BleLinks::found(const uint8_t* addr) {
  for (auto& f : _found) if (f.used && memcmp(f.addr, addr, 6) == 0) return &f;
  return nullptr;
}

void BleLinks::onFound(const Event& e) {
  Found* f = found(e.addr);
  if (f == nullptr) {
    f = &_found[0];
    for (auto& x : _found) if (f->used && (!x.used || (int32_t)(x.last - f->last) < 0)) f = &x;
    memset(f, 0, sizeof(*f));
    f->used = true;
    f->first = _now;
    f->not_before = _now;
    memcpy(f->addr, e.addr, 6);
  }
  if (_now - f->last > 60000) f->first = _now;   // was away
  f->last = _now;
  f->addr_type = e.status;
  f->rssi = (int8_t)e.value;
  if (e.len == 8) { memcpy(f->id.b, e.data, 8); f->known = true; }
}

void BleLinks::connectNext() {
  if (_client_if == 0xFF) return;
  Found* best = nullptr;
  for (auto& f : _found) {
    if (!f.used || _now - f.last > 6000 || f.rssi < -92 || (int32_t)(_now - f.not_before) < 0) continue;
    bool first = f.known && f.id > _mesh->id();                  // one of both connects at once
    if (!first && _now - f.first < GRACE) continue;
    bool linked = false;
    for (int k = 0; k < _num_connected; k++) linked |= memcmp(_connected[k], f.addr, 6) == 0;
    const Mesh::Peer* p = f.known ? _mesh->find(f.id) : nullptr;
    if (linked || (p && p->link >= 0) || (f.known && f.id == _mesh->id())) continue;
    if (best == nullptr || f.rssi > best->rssi) best = &f;
  }
  if (best == nullptr) return;
  int i = add(true, 0xFFFF, best->addr);
  if (i < 0) return;
  scan(false);
  _scan_at = _now + SCAN_OFF;
  _opening = i;
  _step = OPENING;
  _step_at = _now;
  best->not_before = _now + 30000;
  _first = _last = 0;
  esp_bd_addr_t addr;
  memcpy(addr, best->addr, 6);
  if (esp_ble_gattc_open(_client_if, addr, (esp_ble_addr_type_t)best->addr_type, true) != ESP_OK) giveUp();
}

void BleLinks::giveUp() {
  if (_opening < 0) { _step = IDLE; return; }
  int i = _opening;
  if (Found* f = found(_links[i].addr)) {
    if (f->fails < 5) f->fails++;
    f->not_before = _now + (30000UL << f->fails);
  }
  if (_step == OPENING) {
    esp_ble_gap_disconnect(_links[i].addr);       // also stops trying
  } else {
    esp_ble_gattc_close(_client_if, _links[i].conn);
  }
  free(i);
}

void BleLinks::onClient(const Event& e) {
  if (e.type == ESP_GATTC_OPEN_EVT) {
    if (_step != OPENING || _opening < 0 || memcmp(_links[_opening].addr, e.addr, 6)) {   // too late
      if (e.status == ESP_GATT_OK) esp_ble_gattc_close(_client_if, e.conn);
      return;
    }
    if (e.status != ESP_GATT_OK) { giveUp(); return; }
    Link& l = _links[_opening];
    l.conn = e.conn;
    l.since = _step_at = _now;
    _step = MTU;
    if (esp_ble_gattc_send_mtu_req(_client_if, l.conn) != ESP_OK) giveUp();
    return;
  }
  if (_step >= MTU) {
    if (_opening >= 0 && (e.type == ESP_GATTC_REG_FOR_NOTIFY_EVT || e.conn == _links[_opening].conn)) {
      if (e.type == ESP_GATTC_DISCONNECT_EVT) giveUp(); else clientStep(e);
      return;
    }
  }
  int i = find(true, e.conn);
  if (i < 0) return;
  Link& l = _links[i];
  switch (e.type) {
    case ESP_GATTC_DISCONNECT_EVT: free(i); break;
    case ESP_GATTC_CONGEST_EVT:    l.congested = e.value; break;
    case ESP_GATTC_WRITE_CHAR_EVT:
      if (l.flying) l.flying--;
      l.confirming = false;
      if (l.count) pump(i);
      break;
    case ESP_GATTC_NOTIFY_EVT:     if (e.handle == l.handle) received(i, e.data, e.len); break;
    case ESP_GATTC_CFG_MTU_EVT:    if (e.status == ESP_GATT_OK) { l.mtu = e.value; _mesh->linkSize(i, min<int>(l.mtu - 3, MAX_PACKET)); } break;
  }
}

void BleLinks::clientStep(const Event& e) {
  Link& l = _links[_opening];
  bool ok = e.status == ESP_GATT_OK;
  auto next = [&](Step s, esp_err_t r) { _step = s; _step_at = _now; if (r != ESP_OK) giveUp(); };

  if (_step == MTU && e.type == ESP_GATTC_CFG_MTU_EVT) {
    if (ok) l.mtu = e.value;
    esp_bt_uuid_t u = uuid128(SERVICE);
    next(SEARCHING, esp_ble_gattc_search_service(_client_if, l.conn, &u));
  } else if (_step == SEARCHING && e.type == ESP_GATTC_SEARCH_RES_EVT) {
    _first = e.handle;
    _last = e.value;
  } else if (_step == SEARCHING && e.type == ESP_GATTC_SEARCH_CMPL_EVT) {
    esp_gattc_char_elem_t c;
    uint16_t n = 1;
    if (!ok || !_first || esp_ble_gattc_get_char_by_uuid(_client_if, l.conn, _first, _last, uuid128(PACKETS), &c, &n) != ESP_GATT_OK || n == 0) { giveUp(); return; }
    l.handle = c.char_handle;
    next(REGISTERING, esp_ble_gattc_register_for_notify(_client_if, l.addr, l.handle));
  } else if (_step == REGISTERING && e.type == ESP_GATTC_REG_FOR_NOTIFY_EVT) {
    esp_bt_uuid_t cccd;
    cccd.len = ESP_UUID_LEN_16;
    cccd.uuid.uuid16 = ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
    esp_gattc_descr_elem_t d;
    uint16_t n = 1;
    uint8_t on[2] = { 1, 0 };
    if (!ok || esp_ble_gattc_get_descr_by_char_handle(_client_if, l.conn, l.handle, cccd, &d, &n) != ESP_GATT_OK || n == 0) { giveUp(); return; }
    next(SUBSCRIBING, esp_ble_gattc_write_char_descr(_client_if, l.conn, d.handle, 2, on, ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE));
  } else if (_step == SUBSCRIBING && e.type == ESP_GATTC_WRITE_DESCR_EVT) {
    if (!ok) { giveUp(); return; }
    int i = _opening;
    _opening = -1;
    _step = IDLE;
    l.since = _now;
    up(i);
  }
}
