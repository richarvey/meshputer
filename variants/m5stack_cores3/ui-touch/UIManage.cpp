#include "UITask.h"
#include <MyMesh.h>   // needs -I examples/companion_radio
#include "target.h"
#include "UIStyle.h"

// Managing repeaters, room servers and sensors over the mesh: log in, see the status, change settings, run commands.
// One request at a time. Commands carry a tag ("1F|get name") that the node repeats in its reply.

extern MyMesh the_mesh;

#define ROW          38
#define LOG_GAP      5

struct ManagedSetting {
  const char *key, *label, *hint;
  uint8_t size;          // of the edit buffer
  bool secret;           // not shown in the list or the console
};
enum { MS_NAME, MS_REPEAT, MS_RADIO, MS_TX, MS_ADVERT, MS_ADVERT_FLOOD, MS_FLOOD_MAX, MS_LAT, MS_LON, MS_GUEST, MS_ADMIN };
static const ManagedSetting SETTINGS[] = {
  {"name", "Name", "How others see this node", 32, false},
  {"repeat", "Repeating", "", 4, false},
  {"radio", "Radio", "MHz,BW,SF,CR. Wrong values cut the node off!", 32, false},
  {"tx", "Transmit power", "dBm. Mind the limits of the hardware and the law", 5, false},
  {"advert.interval", "Advert nearby", "Minutes between adverts to neighbours. 0 = off", 5, false},
  {"flood.advert.interval", "Advert to whole mesh", "Hours between adverts, 3-168. 0 = off", 5, false},
  {"flood.max", "Flood limit", "Most hops a flood is passed on for, 0-64", 4, false},
  {"lat", "Latitude", "In degrees, for example 51.8763", 14, false},
  {"lon", "Longitude", "In degrees, for example 0.9410", 14, false},
  {"guest.password", "Guest password", "Up to 15 characters. Empty = none needed", 16, true},
  {nullptr, "Admin password", "Type the new password, up to 15 characters", 16, true},
};
static const int NUM_SETTINGS = sizeof(SETTINGS) / sizeof(SETTINGS[0]);
static_assert(NUM_SETTINGS <= sizeof(ManagedNode::values) / sizeof(ManagedNode::values[0]), "one value per setting");

// arguments of A_MANAGE: 0.. = setting, and these
enum { M_LOGIN = 100, M_STATUS, M_NEIGHBOURS, M_ADVERT, M_CLOCK, M_VERSION, M_CONSOLE, M_REBOOT, M_OTA };

// ------------------------------------------------ requests ------------------------------------------------

void UITask::openManage(const Conv& c) {
  if (!(c == _mg.node)) {
    _mg = {};
    _mg.node = c;
    _mg.item = -1;
    _num_log = 0;
    _command[0] = 0;
  }
  _manage_scroll = 0;
  go(Screen::MANAGE);
  if (_mg.in && !_mg.waiting) manageStatus();
}

ContactInfo* UITask::managedContact() {
  ContactInfo* live = the_mesh.lookupContactByPubKey(_mg.node.key, sizeof(_mg.node.key));
  if (live == nullptr) toast(C_RED, _mg.node.name, "No longer in your list of nodes");
  return live;
}

bool UITask::manageBusy() {
  if (_mg.waiting == ManagedNode::IDLE) return false;
  toast(C_AMBER, "One moment", "Still waiting for the last reply");
  return true;
}

void UITask::manageWait(uint8_t what, int result, uint32_t est_timeout) {
  _dirty = true;
  if (result == MSG_SEND_FAILED) {
    toast(C_RED, "Not sent", "Radio queue is full, try again");
    return;
  }
  _mg.waiting = (decltype(_mg.waiting))what;
  _mg.until = millis() + max<uint32_t>(est_timeout, 4000) + 5000;   // the node takes a moment too
  _mg.note[0] = 0;
}

void UITask::manageLogin(const char* password) {
  ContactInfo* live = managedContact();
  if (live == nullptr || manageBusy()) return;
  uint32_t timeout = 0;
  int result = the_mesh.loginTo(*live, password, timeout);
  manageWait(ManagedNode::LOGIN, result, timeout);
}

void UITask::manageStatus() {
  ContactInfo* live = managedContact();
  if (live == nullptr || manageBusy()) return;
  uint32_t timeout = 0;
  int result = the_mesh.requestStatus(*live, timeout);
  manageWait(ManagedNode::STATUS, result, timeout);
}

bool UITask::manageSend(const char* command, int item, bool setting) {
  ContactInfo* live = managedContact();
  if (live == nullptr || manageBusy()) return false;
  char line[UI_TEXT_LEN];
  uint8_t tag = _mg.tag + 1;
  snprintf(line, sizeof(line), "%02X|%s", tag, command);
  uint32_t timeout = 0;
  int result = the_mesh.sendCommandData(*live, the_mesh.getRTCClock()->getCurrentTimeUnique(), 0, TXT_TYPE_CLI_DATA, line, timeout);
  manageWait(ManagedNode::COMMAND, result, timeout);
  memset(line, 0, sizeof(line));
  if (result == MSG_SEND_FAILED) return false;
  _mg.tag = tag;
  _mg.tag_open = true;
  _mg.item = item;
  _mg.setting = setting;
  bool secret = (item >= 0 && SETTINGS[item].secret && setting) || strncmp(command, "password ", 9) == 0 || strstr(command, ".password ") != nullptr;
  log(secret ? "(new password)" : command, true);
  return true;
}

void UITask::manageLoop(uint32_t now) {
  if (_mg.waiting == ManagedNode::IDLE) return;
  int32_t left = _mg.until - now;
  if (left > 0) {
    if (left / 1000 != (int32_t)_mg.shown) { _mg.shown = left / 1000; _dirty = true; }
    return;
  }
  bool login = _mg.waiting == ManagedNode::LOGIN;
  _mg.waiting = ManagedNode::IDLE;
  strcpy(_mg.note, login ? "No reply: wrong password, or out of range" : "No reply. Try again");
  if (!login) toast(C_AMBER, _mg.node.name, _mg.note);
  _dirty = true;
}

// ------------------------------------------------ answers ------------------------------------------------

void UITask::onLoginResult(const ContactInfo& contact, bool ok, bool is_admin) {
  if (_display == nullptr || !(convOf(contact) == _mg.node)) return;
  if (_mg.waiting == ManagedNode::LOGIN) _mg.waiting = ManagedNode::IDLE;
  _mg.in = ok;
  _mg.admin = ok && is_admin;
  _dirty = true;
  if (!ok) { strcpy(_mg.note, "The node refused this login"); return; }
  _mg.note[0] = 0;
  if (_screen == Screen::MANAGE && !_mg.waiting) manageStatus();
}

void UITask::onStatusRecv(const ContactInfo& contact, const uint8_t* data, uint8_t len) {
  if (_display == nullptr || !(convOf(contact) == _mg.node) || len < 44) return;
  if (_mg.waiting == ManagedNode::STATUS) _mg.waiting = ManagedNode::IDLE;
  // struct RepeaterStats; what is used here is the same in a room server
  memcpy(&_mg.batt_mv, data, 2);
  memcpy(&_mg.noise, data + 4, 2);
  memcpy(&_mg.rssi, data + 6, 2);
  memcpy(&_mg.recv, data + 8, 4);
  memcpy(&_mg.sent, data + 12, 4);
  memcpy(&_mg.air_secs, data + 16, 4);
  memcpy(&_mg.up_secs, data + 20, 4);
  memcpy(&_mg.snr4, data + 42, 2);
  _mg.has_status = true;
  _mg.status_at = the_mesh.getRTCClock()->getCurrentTime();
  _dirty = true;
}

bool UITask::onCommandReply(const ContactInfo& contact, const char* text) {
  if (_display == nullptr || !(convOf(contact) == _mg.node) || !_mg.tag_open) return false;
  char tag[4];
  snprintf(tag, sizeof(tag), "%02X|", _mg.tag);
  if (strncmp(text, tag, 3) == 0) text += 3;
  else if (_mg.waiting != ManagedNode::COMMAND || (strlen(text) > 2 && text[2] == '|')) return false;   // very old firmware sends no tag
  _mg.tag_open = false;   // from here on the reply is ours, also when it came late
  if (_mg.waiting == ManagedNode::COMMAND) _mg.waiting = ManagedNode::IDLE;
  _mg.note[0] = 0;
  _dirty = true;

  int item = _mg.item;
  if (item < 0) {
    if (strncmp(text, "password now", 12) == 0) text = "OK - password changed";
    log(text, false);
    updateNodeReady(text);
    if (_screen == Screen::UPDATE && strstr(text, "http")) {
      toast(C_RED, _mg.node.name, "It has no nRF52 and is updated over its own WiFi");
      return true;
    }
    if (_screen == Screen::CONSOLE) return true;
    char line[UI_TEXT_LEN];
    plainText(line, sizeof(line), text);
    toast(C_TEAL, _mg.node.name, line);
    return true;
  }

  const ManagedSetting& s = SETTINGS[item];
  if (_mg.setting) {
    bool ok = strncasecmp(text, "ok", 2) == 0 || (item == MS_ADMIN && strncmp(text, "password now", 12) == 0);
    log(s.secret && ok ? "OK" : text, false);
    if (ok) StrHelper::strncpy(_mg.values[item], _mg.new_value, sizeof(_mg.values[item]));
    memset(_mg.new_value, 0, sizeof(_mg.new_value));
    toast(ok ? rgb(40, 170, 80) : C_RED, ok ? "Saved" : "Not changed", !ok || (strlen(text) > 2 && !s.secret) ? text : s.label);   // such as "OK - reboot to apply"
    return true;
  }
  if (strncmp(text, "> ", 2) != 0) {   // not known to this node
    log(text, false);
    toast(C_RED, s.label, text);
    return true;
  }
  text += 2;
  log(s.secret ? "****" : text, false);
  StrHelper::strncpy(_mg.values[item], text, sizeof(_mg.values[item]));
  if (_screen == Screen::MANAGE && _modal == Modal::NONE && item != MS_REPEAT) manageTap(item);   // carry on with what was tapped
  if (_mg.values[item][0] == 0) strcpy(_mg.values[item], " ");   // known to be empty
  return true;
}

// a reply can have several lines, each gets its own entry
void UITask::log(const char* text, bool ours) {
  do {
    const char* end = strchr(text, '\n');
    size_t n = end ? end - text : strlen(text);
    if (_num_log == UI_MAX_LOG) {
      memmove(&_log[0], &_log[1], (UI_MAX_LOG - 1) * sizeof(LogLine));
      _num_log--;
    }
    char raw[UI_TEXT_LEN];
    n = min(n, sizeof(raw) - 1);
    memcpy(raw, text, n);
    raw[n] = 0;

    // neighbours come as "<start of public key>:<seconds ago>:<SNR x 4>"
    unsigned key, secs;
    int snr4, used = 0;
    if (!ours && n > 10 && raw[8] == ':' && sscanf(raw, "%8x:%u:%d%n", &key, &secs, &snr4, &used) == 3 && used == (int)n) {
      uint8_t prefix[4] = { (uint8_t)(key >> 24), (uint8_t)(key >> 16), (uint8_t)(key >> 8), (uint8_t)key };
      ContactInfo* c = the_mesh.lookupContactByPubKey(prefix, 4);
      char name[32], ago[24];
      if (c) StrHelper::strncpy(name, c->name, sizeof(name)); else snprintf(name, sizeof(name), "%08X", key);
      uint32_t now = the_mesh.getRTCClock()->getCurrentTime();
      agoText(ago, sizeof(ago), now > secs ? now - secs : 0);
      snprintf(raw, sizeof(raw), "%s: %s, %.1f dB", name, ago, snr4 / 4.0f);
    }
    LogLine& l = _log[_num_log++];
    plainText(l.text, sizeof(l.text), raw);
    l.ours = ours;
    text = end ? end + 1 : nullptr;
  } while (text);
  _dirty = true;
}

// ------------------------------------------------ actions ------------------------------------------------

void UITask::manageTap(int id) {
  switch (id) {
    case M_LOGIN:   onSetting(S_M_PASSWORD); return;
    case M_STATUS:  manageStatus(); return;
    case M_ADVERT:  manageSend("advert"); return;
    case M_CLOCK:   manageSend("clock sync"); return;
    case M_VERSION: manageSend("ver"); return;
    case M_CONSOLE: go(Screen::CONSOLE); return;
    case M_REBOOT:  onSetting(S_M_REBOOT); return;
    case M_OTA:     onSetting(S_M_OTA); return;
    case M_NEIGHBOURS:
      if (manageSend("neighbors")) go(Screen::CONSOLE);
      return;
  }
  if (id < 0 || id >= NUM_SETTINGS) return;
  const ManagedSetting& s = SETTINGS[id];
  if (s.key && _mg.values[id][0] == 0 && !(_mg.item == id && !_mg.tag_open && !_mg.setting)) {   // ask what it is now
    char cmd[40];
    snprintf(cmd, sizeof(cmd), "get %s", s.key);
    manageSend(cmd, id);
    return;
  }
  if (manageBusy()) return;
  _mg.item = id;
  if (id == MS_REPEAT) { onSetting(S_M_REPEAT); return; }
  _edit = S_M_VALUE;
  StrHelper::strncpy(_edit_text, s.key && strcmp(_mg.values[id], " ") != 0 ? _mg.values[id] : "", sizeof(_edit_text));
  go(Screen::EDIT);
}

void UITask::manageSaveValue() {
  int id = _mg.item;
  const ManagedSetting& s = SETTINGS[id];
  if (_edit_text[0] == 0 && id != MS_GUEST) { toast(C_RED, "Empty", "Type a value first"); return; }
  char cmd[100];
  if (s.key) snprintf(cmd, sizeof(cmd), "set %s %s", s.key, _edit_text);
  else snprintf(cmd, sizeof(cmd), "password %s", _edit_text);
  StrHelper::strncpy(_mg.new_value, _edit_text[0] ? _edit_text : " ", sizeof(_mg.new_value));
  bool sent = manageSend(cmd, id, true);
  memset(cmd, 0, sizeof(cmd));
  if (!sent) return;   // stay, nothing typed is lost
  memset(_edit_text, 0, sizeof(_edit_text));
  go(Screen::MANAGE);
}

void UITask::manageConfirmed() {
  if (_confirm == S_M_REPEAT) {
    bool on = strcmp(_mg.values[MS_REPEAT], "on") == 0;
    strcpy(_mg.new_value, on ? "off" : "on");
    manageSend(on ? "set repeat off" : "set repeat on", MS_REPEAT, true);
  } else if (_confirm == S_M_OTA) {
    if (!manageSend("start ota")) return;
    if (_up.zip) go(Screen::UPDATE);   // firmware is chosen already: it appears there
    else go(Screen::CONSOLE);
  } else if (manageSend("reboot")) {
    _mg.waiting = ManagedNode::IDLE;   // it restarts without a reply
    _mg.tag_open = false;
    _mg.has_status = false;
    toast(C_TEAL, "Reboot sent", "Give it a minute, then refresh");
  }
}

void UITask::manageConfirmText(char* q, size_t size, const char*& detail, const char*& yes) const {
  if (_confirm == S_M_REBOOT) {
    snprintf(q, size, "Reboot %s?", _mg.node.name);
    detail = "It does not repeat until it is back";
    yes = "Reboot";
  } else if (_confirm == S_M_OTA) {
    snprintf(q, size, "Update mode?");
    detail = "It stops repeating until it is updated or restarted";
    yes = "Start";
  } else {
    bool on = strcmp(_mg.values[MS_REPEAT], "on") == 0;
    snprintf(q, size, on ? "Stop repeating?" : "Start repeating?");
    detail = on ? "Others may lose their connection through it" : "It passes on messages of others again";
    yes = on ? "Stop" : "Start";
  }
}

size_t UITask::manageEditSize() const { return _edit == S_M_PASSWORD ? 16 : SETTINGS[_mg.item].size; }

void UITask::manageEditText(const char*& title, const char*& hint) const {
  if (_edit == S_M_PASSWORD) {
    title = "Password";
    hint = "Leave empty if this device is on its admin list";
  } else {
    title = SETTINGS[_mg.item].label;
    hint = SETTINGS[_mg.item].hint;
  }
}

// ------------------------------------------------ screens ------------------------------------------------

static void durationText(char* dest, size_t size, uint32_t s) {
  if (s >= 86400) snprintf(dest, size, "%ud %uh", (unsigned)(s / 86400), (unsigned)(s / 3600 % 24));
  else snprintf(dest, size, "%uh %um", (unsigned)(s / 3600), (unsigned)(s / 60 % 60));
}

void UITask::renderManage() {
  char sub[64];
  if (_mg.waiting) snprintf(sub, sizeof(sub), "%s %d s", _mg.waiting == ManagedNode::LOGIN ? "Logging in..." : "Waiting for a reply...", max(0, (int)(_mg.until - millis()) / 1000));
  else strcpy(sub, _mg.admin ? "Logged in as admin" : _mg.in ? "Logged in as guest" : "Not logged in");

  if (!_mg.in) {
    clampScroll(0, 1);
    avatar(W / 2, 74, 22, _mg.node);
    text(W / 2, 112, _mg.node.name, TXT, BODY, W - 40, textdatum_t::middle_center);
    text(W / 2, 134, _mg.note[0] ? _mg.note : "Log in to see its status and change settings", _mg.note[0] ? C_AMBER : MUTED, SMALL, W - 20, textdatum_t::middle_center);
    if (!_mg.waiting) button(60, 156, W - 120, 40, "Log in", accent(), A_MANAGE, M_LOGIN);
    renderHeader("Manage", sub, true);
    return;
  }

  const int top = HEADER_H, visible = H - HEADER_H;
  int y = top - _scroll;
  _g->setClipRect(0, top, W, visible);

  // status
  char v[6][24];
  const char* const labels[] = { "Battery", "Running for", "Noise floor", "Last signal", "Received / sent", "Sending time" };
  if (_mg.has_status) {
    snprintf(v[0], sizeof(v[0]), "%.2f V", _mg.batt_mv / 1000.0f);
    durationText(v[1], sizeof(v[1]), _mg.up_secs);
    snprintf(v[2], sizeof(v[2]), "%d dBm", _mg.noise);
    snprintf(v[3], sizeof(v[3]), "%d dBm, %.1f dB", _mg.rssi, _mg.snr4 / 4.0f);
    snprintf(v[4], sizeof(v[4]), "%u / %u", (unsigned)_mg.recv, (unsigned)_mg.sent);
    snprintf(v[5], sizeof(v[5]), "%.1f %%", _mg.up_secs ? _mg.air_secs * 100.0f / _mg.up_secs : 0.0f);
  }
  for (int i = 0; i < 6; i++) {
    int x = i & 1 ? W / 2 + 3 : 8, ty = y + 8 + i / 2 * 42;
    _g->fillSmoothRoundRect(x, ty, W / 2 - 11, 38, 7, C_SURFACE);
    text(x + 9, ty + 11, labels[i], MUTED, SMALL);
    text(x + 9, ty + 27, _mg.has_status ? v[i] : "-", TXT, BODY, W / 2 - 26);
  }
  y += 8 + 3 * 42 + 4;

  auto section = [&](const char* name) {
    text(12, y + 15, name, mix(accent(), C_WHITE, 90), SMALL);
    y += 25;
  };
  auto row = [&](int id, const char* label, const char* value, uint16_t color = TXT) {
    int ry = y;
    y += ROW;
    if (ry >= H || ry + ROW <= top) return;
    _g->fillRect(0, ry, W, ROW, pressed(A_MANAGE, id) ? C_RAISED : C_SURFACE);
    _g->drawFastHLine(14, ry + ROW - 1, W - 14, C_LINE);
    text(14, ry + ROW / 2 + 1, label, color, BODY);
    int lw = _g->textWidth(label);
    if (value[0]) text(W - 12, ry + ROW / 2 + 1, value, MUTED, BODY, W - 46 - lw, textdatum_t::middle_right);
    int zy = max(ry, top);
    zone(0, zy, W, min(ry + ROW, H) - zy, A_MANAGE, id);
  };

  char ago[24] = "";
  if (_mg.has_status) agoText(ago, sizeof(ago), _mg.status_at);
  row(M_STATUS, "Refresh status", ago);
  if (_mg.admin) {
    section("ACTIONS");
    if (_mg.node.type == ADV_TYPE_REPEATER) row(M_NEIGHBOURS, "Neighbours", ">");
    row(M_ADVERT, "Send advert", "");
    row(M_CLOCK, "Set its clock", "from this device");
    row(M_VERSION, "Firmware version", "");
    row(M_CONSOLE, "Command console", ">");
    section("SETTINGS OF THE NODE");
    for (int i = 0; i < NUM_SETTINGS; i++) {
      if (i == MS_REPEAT && _mg.node.type != ADV_TYPE_REPEATER) continue;
      const char* val = _mg.values[i];
      bool known = val[0] && val[0] != ' ';
      row(i, SETTINGS[i].label, SETTINGS[i].key == nullptr ? "change" : SETTINGS[i].secret && known ? "****" : known ? val : val[0] ? "none" : "tap to read");
    }
    section("MAINTENANCE");
    row(M_REBOOT, "Reboot", "", C_AMBER);
    row(M_OTA, "Firmware update mode", "", C_RED);
  } else {
    text(W / 2, y + 22, "Log in as admin to change settings", MUTED, SMALL, 0, textdatum_t::middle_center);
    y += 36;
    row(M_LOGIN, "Log in as admin", ">");
  }
  int content = y + _scroll - top + 8;
  scrollbar(top, visible, content);
  clampScroll(content, visible);
  _g->clearClipRect();
  renderHeader(_mg.node.name, sub, true);
}

void UITask::renderConsole() {
  const int bar_h = 36;
  int bottom = (_osk ? H - OSK_H : H) - bar_h, visible = bottom - HEADER_H;
  uint8_t start[24], len[24];
  int content = 8;
  for (int i = 0; i < _num_log; i++) content += wrap(_log[i].text, W - 24, start, len, 24) * LINE_H + LOG_GAP;
  clampScroll(content, visible);

  _g->setClipRect(0, HEADER_H, W, visible);
  int y = bottom + _scroll - 4;
  for (int i = _num_log - 1; i >= 0 && y > HEADER_H; i--) {
    const LogLine& l = _log[i];
    int n = wrap(l.text, W - 24, start, len, 24);
    y -= n * LINE_H + LOG_GAP;
    if (y >= bottom) continue;
    if (l.ours) _g->fillRect(4, y, 3, n * LINE_H, accent());
    for (int k = 0; k < n; k++) {
      char line[UI_TEXT_LEN];
      memcpy(line, l.text + start[k], len[k]);
      line[len[k]] = 0;
      text(12, y + k * LINE_H + 7, line, l.ours ? mix(accent(), C_WHITE, 120) : TXT, BODY);
    }
  }
  if (_num_log == 0) {
    text(W / 2, HEADER_H + visible / 2 - 8, "Commands go to the node as typed", TXT, BODY, 0, textdatum_t::middle_center);
    text(W / 2, HEADER_H + visible / 2 + 12, "For example: get name, neighbors, ver", MUTED, SMALL, 0, textdatum_t::middle_center);
  }
  scrollbar(HEADER_H, visible, content);
  _g->clearClipRect();

  char sub[40] = "Console";
  if (_mg.waiting) snprintf(sub, sizeof(sub), "Waiting for a reply... %d s", max(0, (int)(_mg.until - millis()) / 1000));
  renderHeader(_mg.node.name, sub, true);

  _g->fillRect(0, bottom, W, bar_h, C_SURFACE);
  _g->fillSmoothRoundRect(6, bottom + 5, W - 58, bar_h - 10, 10, _osk ? mix(C_RAISED, accent(), 60) : C_RAISED);
  const char* s = _command;   // the end of a long command is what matters
  _g->setFont(BODY);
  while (_g->textWidth(s) > W - 84) s++;
  text(16, bottom + bar_h / 2 + 1, _command[0] ? s : "Command", _command[0] ? C_WHITE : MUTED, BODY);
  if (_command[0]) _g->fillRect(17 + _g->textWidth(s), bottom + 11, 2, 14, mix(accent(), C_WHITE, 90));
  zone(0, bottom, W - 50, bar_h, A_FIELD);
  bool ready = _command[0] && !_mg.waiting;
  uint16_t send = ready ? accent() : C_RAISED;
  _g->fillSmoothCircle(W - 26, bottom + bar_h / 2, 15, pressed(A_SEND) ? mix(send, C_WHITE, 80) : send);
  icon(W - 26, bottom + bar_h / 2, IC_SEND, ready ? C_WHITE : MUTED);
  zone(W - 50, bottom, 50, bar_h, A_SEND);
  if (_osk) renderKeyboard(H - OSK_H);
}
