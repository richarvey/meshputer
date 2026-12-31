#include "UITask.h"
#include <MyMesh.h>   // needs -I examples/companion_radio
#include "target.h"
#include "UIStyle.h"

// The app menu, and the app that puts firmware from the SD card on nRF52 repeaters over Bluetooth.
// MeshCore itself always runs, whichever app is on the screen.

extern MyMesh the_mesh;

#define ROW          44
#define MIN_BATTERY  20      // percent, to start an update

enum { APP_MESHCORE, APP_BITCHAT, APP_UPDATER, NUM_APPS };

// arguments of A_UPDATE. Files and nodes are counted from 0
enum { U_FOLDER_UP = 200, U_RELOAD, U_NODE_MODE, U_FIND_NODE, U_START, U_AGAIN, U_CLOSE };

// ------------------------------------------------ app menu ------------------------------------------------

void UITask::openApp(int app) {
  _app = app;
  if (app == APP_MESHCORE) {
    setTab(Tab::CHATS);
  } else if (app == APP_BITCHAT) {
    go(Screen::BITCHAT);
  } else {
    go(Screen::UPDATE);
    if (_up.step == FirmwareUpdate::FILES) updateReadCard();   // otherwise go on where it was left
  }
}

void UITask::renderApps() {
  static const char* const names[NUM_APPS] = { "MeshCore", "bitchat", "Updater" };
  static const char* const about[NUM_APPS] = { "Far, by LoRa", "Phones nearby", "For repeaters" };
  const uint16_t colors[NUM_APPS] = { C_BLUE, rgb(30, 160, 80), C_ORANGE };
  clampScroll(0, 1);
  const int cw = 97, ch = 160, y = HEADER_H + 24;
  for (int i = 0; i < NUM_APPS; i++) {
    int x = 8 + i * (cw + 7), cx = x + cw / 2;
    _g->fillSmoothRoundRect(x, y, cw, ch, 14, pressed(A_APP, i) ? C_RAISED : C_SURFACE);
    if (_app == i) _g->drawRoundRect(x, y, cw, ch, 14, mix(C_SURFACE, C_WHITE, 70));   // for the arrow keys
    int iy = y + 56;
    _g->fillSmoothRoundRect(cx - 38, iy - 38, 77, 77, 18, colors[i]);
    if (i == APP_MESHCORE) {   // a small mesh, as on the start screen
      static const int8_t n[5][2] = { {0, -21}, {-23, -4}, {23, -4}, {-13, 20}, {13, 20} };
      static const uint8_t link[7][2] = { {0,1}, {0,2}, {1,3}, {2,4}, {3,4}, {0,3}, {0,4} };
      for (auto& l : link) _g->drawWideLine(cx + n[l[0]][0], iy + n[l[0]][1], cx + n[l[1]][0], iy + n[l[1]][1], 1.2f, mix(colors[i], C_WHITE, 140));
      for (int k = 0; k < 5; k++) _g->fillSmoothCircle(cx + n[k][0], iy + n[k][1], k ? 6 : 8, C_WHITE);
    } else if (i == APP_BITCHAT) {   // a speech bubble with a prompt, it looks like a terminal
      _g->fillSmoothRoundRect(cx - 25, iy - 23, 51, 37, 9, C_WHITE);
      _g->fillTriangle(cx - 15, iy + 12, cx + 1, iy + 12, cx - 15, iy + 26, C_WHITE);
      _g->drawWideLine(cx - 14, iy - 13, cx - 6, iy - 5, 1.6f, colors[i]);
      _g->drawWideLine(cx - 6, iy - 5, cx - 14, iy + 3, 1.6f, colors[i]);
      _g->fillRect(cx, iy + 2, 14, 4, colors[i]);
    } else {                   // an arrow into a chip
      _g->fillRect(cx - 4, iy - 26, 9, 22, C_WHITE);
      _g->fillTriangle(cx - 14, iy - 6, cx + 14, iy - 6, cx, iy + 9, C_WHITE);
      _g->fillSmoothRoundRect(cx - 24, iy + 14, 49, 13, 4, C_WHITE);
      for (int k = -1; k <= 1; k++) _g->fillSmoothCircle(cx + k * 13, iy + 20, 2, colors[i]);
    }
    int unread = i == APP_MESHCORE ? countUnread() : i == APP_BITCHAT ? bitchatUnread() : 0;
    if (unread) {
      char s[8];
      snprintf(s, sizeof(s), unread > 99 ? "99+" : "%d", unread);
      int bw = 24 + 9 * (strlen(s) - 1);
      _g->fillSmoothRoundRect(cx + 34 - bw / 2, iy - 48, bw, 24, 12, C_RED);
      text(cx + 35, iy - 35, s, C_WHITE, BODY, 0, textdatum_t::middle_center);
    }
    text(cx, y + 115, names[i], TXT, BODY, cw - 8, textdatum_t::middle_center);
    text(cx, y + 136, about[i], MUTED, SMALL, cw - 8, textdatum_t::middle_center);
    zone(x, y, cw, ch, A_APP, i);
  }
  renderHeader("Apps", nullptr, false);
}

// ------------------------------------------------ updater: files ------------------------------------------------

void UITask::updateFree() {
  if (_ble.working()) return;
  free(_up.zip);
  free(_up.package.owned[0]);
  free(_up.package.owned[1]);
  _up.zip = nullptr;
  _up.package = DfuPackage();
}

// "Reading..." is on the screen first: nothing can be drawn while the card is used
void UITask::updateReadCard() {
  strcpy(_up.note, "Reading the SD card...");
  render();
  if (_up.files == nullptr) _up.files = (SdCard::Entry*)ps_calloc(FirmwareUpdate::MAX_FILES, sizeof(SdCard::Entry));
  if (_up.folder[0] == 0) strcpy(_up.folder, "/");
  int n = _up.files ? SdCard::list(_up.folder, _up.files, FirmwareUpdate::MAX_FILES) : 0;
  if (n < 0) strcpy(_up.folder, "/");   // perhaps another card next time
  _up.no_card = n < 0;
  _up.num_files = max(n, 0);
  _up.note[0] = 0;
  _scroll = 0;
  _sel = -1;
  _last_active = millis();
  _dirty = true;
}

void UITask::updateOpenFile(int i) {
  if (i < 0 || i >= _up.num_files) return;
  const SdCard::Entry& f = _up.files[i];
  size_t used = strlen(_up.folder);
  if (used + strlen(f.name) + 2 > sizeof(_up.folder)) { toast(C_RED, "Not opened", "Too many folders inside each other"); return; }
  char path[sizeof(_up.folder)];
  snprintf(path, sizeof(path), "%s%s%s", _up.folder, used > 1 ? "/" : "", f.name);
  if (f.folder) {
    strcpy(_up.folder, path);
    updateReadCard();
    return;
  }

  updateFree();
  strcpy(_up.note, "Checking the file...");
  render();
  const char* error = SdCard::load(path, _up.zip, _up.package);
  _up.note[0] = 0;
  _last_active = millis();
  _dirty = true;
  if (error) {
    updateFree();
    toast(C_RED, "Not usable", error);
    return;
  }
  StrHelper::strncpy(_up.file, f.name, sizeof(_up.file));
  DfuPackage::parseName(f.name, _up.board, _up.role, _up.version, sizeof(_up.board));
  updateStep(FirmwareUpdate::NODES);
}

void UITask::updateStep(uint8_t step) {
  _up.step = (decltype(_up.step))step;
  _scroll = 0;
  _max_scroll = INT16_MAX;
  _fling = 0;
  _sel = -1;
  _dirty = true;
}

// ------------------------------------------------ updater: nodes ------------------------------------------------

// Bluetooth is lent to the updater while it looks for nodes or is at work: the companion app is cut off meanwhile
void UITask::updateLoop(uint32_t now) {
  if (_up.fake) return;   // test pictures
  bool working = _ble.working();
  bool look = _screen == Screen::UPDATE && (_up.step == FirmwareUpdate::NODES || _up.step == FirmwareUpdate::READY);
  if (look || working) {
    if (_bc.bluetooth) return;   // bitchat is asked to let go of it
    if (!_up.bluetooth) {
      _up.bluetooth = true;
      if (_bt_enabled) disableBluetooth();
      _up.next = now + 300;   // let go of the connection first
    }
  } else if (_up.bluetooth) {
    _up.bluetooth = false;
    _ble.stop();
    if (_bt_enabled) enableBluetooth();
  }
  if ((int32_t)(now - _up.next) < 0) return;
  _up.next = now + 250;

  if (look && !working && _ble.phase() != BleUpdater::SCANNING) _up.no_radio = !_ble.scan();
  if (look) {
    BleUpdater::Device found[BleUpdater::MAX_DEVICES];
    int n = _ble.devices(found, BleUpdater::MAX_DEVICES);
    // in the order they were found, rows must not jump about under the finger
    if (n != _up.num_nodes || now - _up.drawn > 1000) {
      memcpy(_up.nodes, found, sizeof(found));
      _up.num_nodes = n;
      _up.drawn = now;
      _dirty = true;
    }
  }

  if (_up.step == FirmwareUpdate::RUN) {
    auto before = _up.phase;
    _up.phase = _ble.phase();
    _up.sent = _ble.sent();
    _up.seconds = _ble.seconds();
    _up.erased = _ble.erased();
    _up.error = _ble.error();
    if (working) _last_active = now;   // keeps the screen on
    if (working || before != _up.phase) _dirty = true;
    if (before != _up.phase && _up.phase >= BleUpdater::DONE) {
      wake();
      beep(_up.phase == BleUpdater::DONE ? 2 : 1);
      if (_up.phase == BleUpdater::DONE) _up.known = false;
    }
  }
}

// The answer to "start ota" has the Bluetooth address: "OK - mac: C0:FF:EE:01:02:03"
void UITask::updateNodeReady(const char* reply) {
  const char* p = strstr(reply, "mac:");
  unsigned m[6];
  if (p == nullptr || sscanf(p + 4, " %x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6) return;
  for (int i = 0; i < 6; i++) _up.mac[i] = m[i];
  StrHelper::strncpy(_up.mac_name, _mg.node.name, sizeof(_up.mac_name));
  _up.known = true;
}

// name in MeshCore, if it was put in update mode from here. Its bootloader can have the address one above
const char* UITask::updateNodeName(const BleUpdater::Device& d) const {
  uint8_t up = d.addr[5] - _up.mac[5];
  if (_up.known && memcmp(d.addr, _up.mac, 5) == 0 && (up == 0 || (up == 1 && d.bootloader))) return _up.mac_name;
  return d.name[0] ? d.name : "Unnamed";
}

bool UITask::updateBusy() const { return _screen == Screen::UPDATE && _up.step == FirmwareUpdate::RUN && _up.phase < BleUpdater::DONE; }

void UITask::updateBack() {
  switch (_up.step) {
    case FirmwareUpdate::FILES:
      if (strlen(_up.folder) > 1) updateTap(U_FOLDER_UP); else go(Screen::APPS);
      break;
    case FirmwareUpdate::NODES: updateStep(FirmwareUpdate::FILES); updateReadCard(); break;
    case FirmwareUpdate::READY: updateStep(FirmwareUpdate::NODES); break;
    case FirmwareUpdate::RUN:
      if (updateBusy()) toast(C_AMBER, "Update under way", "Please wait until it is finished");
      else updateTap(U_CLOSE);
      break;
  }
}

void UITask::updateTap(int id) {
  switch (id) {
    case U_RELOAD: updateReadCard(); return;
    case U_FOLDER_UP: {
      char* slash = strrchr(_up.folder, '/');
      if (slash) slash[slash == _up.folder ? 1 : 0] = 0;
      updateReadCard();
      return;
    }
    case U_NODE_MODE: if (!manageBusy()) onSetting(S_M_OTA); return;
    case U_FIND_NODE: setTab(Tab::NODES); return;
    case U_START:
      if (_batt >= 0 && _batt < MIN_BATTERY && _power == CoreS3Board::ON_BATTERY) { toast(C_RED, "Battery low", "Charge this device first"); return; }
      onSetting(S_U_START);
      return;
    case U_AGAIN: updateStep(FirmwareUpdate::NODES); return;
    case U_CLOSE:
      updateStep(FirmwareUpdate::FILES);
      updateFree();
      go(Screen::APPS);
      return;
  }
  if (_up.step == FirmwareUpdate::FILES) {
    updateOpenFile(id);
  } else if (_up.step == FirmwareUpdate::NODES && id < _up.num_nodes) {
    _up.target = _up.nodes[id];
    updateStep(FirmwareUpdate::READY);
  }
}

void UITask::updateConfirmed() {
  if (_up.package.firmware == nullptr || !_ble.update(_up.target, _up.package)) {
    toast(C_RED, "Not started", "Bluetooth is not available");
    return;
  }
  _up.phase = BleUpdater::CONNECTING;
  _up.sent = _up.seconds = 0;
  _up.erased = false;
  _up.error = "";
  _up.next = millis();
  updateStep(FirmwareUpdate::RUN);
}

void UITask::updateKey(uint8_t key) {
  if (key == KB_LEFT) { updateBack(); return; }
  bool list = _up.step == FirmwareUpdate::FILES || _up.step == FirmwareUpdate::NODES;
  int rows = _up.step == FirmwareUpdate::FILES ? _up.num_files : _up.num_nodes;
  if (list && rows && (key == KB_UP || key == KB_DOWN)) {
    _sel = constrain(_sel + (key == KB_DOWN ? 1 : -1), 0, rows - 1);
    const int visible = H - HEADER_H - 24;
    if (_sel * ROW < _scroll) _scroll = _sel * ROW;
    if ((_sel + 1) * ROW > _scroll + visible) _scroll = (_sel + 1) * ROW - visible;
  } else if (key == KB_ENTER) {
    if (list && rows) updateTap(constrain(_sel, 0, rows - 1));
    else if (_up.step == FirmwareUpdate::FILES) updateTap(U_RELOAD);
    else if (_up.step == FirmwareUpdate::READY) updateTap(U_START);
    else if (_up.step == FirmwareUpdate::RUN && !updateBusy()) updateTap(_up.phase == BleUpdater::DONE ? U_CLOSE : U_AGAIN);
  }
}

// ------------------------------------------------ updater: screens ------------------------------------------------

static void spaces(char* s) { for (; *s; s++) if (*s == '_') *s = ' '; }

void UITask::updateFileTitle(char* dest, size_t size) const {
  snprintf(dest, size, "%s%s%s", _up.board, _up.role[0] ? " " : "", _up.role);
  spaces(dest);
}

void UITask::renderUpdate() {
  const int top = HEADER_H;
  if (_up.note[0]) {
    text(W / 2, H / 2, _up.note, TXT, BODY, 0, textdatum_t::middle_center);
    renderHeader("Firmware Updater", nullptr, true);
    return;
  }

  char line[128], title[96];
  auto row = [&](int i, int y, const char* name, const char* sub, uint16_t sub_color, int right) {
    _g->fillRect(0, y, W, ROW, pressed(A_UPDATE, i) || _sel == i ? C_RAISED : C_SURFACE);
    _g->drawFastHLine(48, y + ROW - 1, W - 48, C_LINE);
    text(48, y + (sub[0] ? 15 : ROW / 2 + 1), name, TXT, BODY, W - 56 - right);
    if (sub[0]) text(48, y + 32, sub, sub_color, SMALL, W - 56 - right);
    int zy = max(y, top);
    zone(0, zy, W, min(y + ROW, H) - zy, A_UPDATE, i);
  };

  if (_up.step == FirmwareUpdate::FILES) {
    if (_up.num_files == 0) {
      clampScroll(0, 1);
      bool inside = !_up.no_card && strlen(_up.folder) > 1;
      text(W / 2, 78, _up.no_card ? "No SD card found" : "No firmware here", TXT, TITLE, 0, textdatum_t::middle_center);
      text(W / 2, 106, _up.no_card ? "Put in a microSD card (FAT32)" : "Copy the .zip file for your repeater to the card", MUTED, SMALL, W - 16, textdatum_t::middle_center);
      text(W / 2, 122, _up.no_card ? "with the .zip file for your repeater" : "from flasher.meshcore.io or the MeshCore releases", MUTED, SMALL, W - 16, textdatum_t::middle_center);
      button(60, 150, W - 120, 42, inside ? "Back" : "Try again", accent(), A_UPDATE, inside ? U_FOLDER_UP : U_RELOAD);
    } else {
      _g->setClipRect(0, top, W, H - top);
      int content = _up.num_files * ROW + 24;
      clampScroll(content, H - top);
      text(12, top + 13 - _scroll, "CHOOSE THE NEW FIRMWARE", mix(accent(), C_WHITE, 90), SMALL);
      for (int i = 0; i < _up.num_files; i++) {
        int y = top + 24 + i * ROW - _scroll;
        if (y >= H || y + ROW <= top) continue;
        const SdCard::Entry& f = _up.files[i];
        char board[48], role[48], version[48];
        DfuPackage::parseName(f.name, board, role, version, sizeof(board));
        if (f.folder) {
          row(i, y, f.name, "", MUTED, 0);
          _g->fillSmoothRoundRect(13, y + 13, 11, 6, 2, C_AMBER);
          _g->fillSmoothRoundRect(13, y + 16, 23, 15, 3, C_AMBER);
        } else {
          snprintf(title, sizeof(title), "%s%s%s", board, role[0] ? " " : "", role);
          spaces(title);
          row(i, y, title, version[0] ? version : f.name, MUTED, 0);
          _g->fillSmoothRoundRect(15, y + 11, 20, 22, 4, C_ORANGE);
          for (int k = 0; k < 3; k++) { _g->drawFastHLine(11, y + 15 + k * 6, 4, C_ORANGE); _g->drawFastHLine(35, y + 15 + k * 6, 4, C_ORANGE); }
        }
      }
      scrollbar(top, H - top, content);
      _g->clearClipRect();
    }
    renderHeader("Firmware Updater", strlen(_up.folder) > 1 ? _up.folder : "SD card", true);
    return;
  }

  updateFileTitle(title, sizeof(title));

  if (_up.step == FirmwareUpdate::NODES) {
    bool can_send = _mg.in && _mg.admin && _mg.node.type != ADV_TYPE_CHAT;
    int foot = 74, bottom = H - foot;
    _g->setClipRect(0, top, W, bottom - top);
    if (_up.num_nodes == 0) {
      clampScroll(0, 1);
      snprintf(line, sizeof(line), "Looking for repeaters%.*s", (int)(millis() / 1000 % 3) + 1, "...");
      text(W / 2 - 92, 74, _up.no_radio ? "Bluetooth is not available" : line, TXT, BODY);
      text(W / 2, 100, "It has to be in update mode, within a few metres,", MUTED, SMALL, W - 12, textdatum_t::middle_center);
      text(W / 2, 115, "and have an nRF52 (such as RAK4631 or T114)", MUTED, SMALL, W - 12, textdatum_t::middle_center);
    } else {
      int content = _up.num_nodes * ROW + 24;
      clampScroll(content, bottom - top);
      text(12, top + 13 - _scroll, "CHOOSE THE REPEATER TO UPDATE", mix(accent(), C_WHITE, 90), SMALL);
      for (int i = 0; i < _up.num_nodes; i++) {
        int y = top + 24 + i * ROW - _scroll;
        if (y >= bottom || y + ROW <= top) continue;
        const BleUpdater::Device& d = _up.nodes[i];
        auto match = DfuPackage::matchBoard(_up.board, d.name);
        snprintf(line, sizeof(line), "%s  %02X:%02X", match == DfuPackage::DIFFERENT ? "Looks like another board" : d.bootloader ? "Waiting for firmware" : d.name, d.addr[4], d.addr[5]);
        row(i, y, updateNodeName(d), line, match == DfuPackage::DIFFERENT ? C_AMBER : MUTED, 34);
        icon(24, y + ROW / 2, IC_NODE, match == DfuPackage::DIFFERENT ? C_AMBER : C_TEAL);
        int bars = d.rssi > -60 ? 4 : d.rssi > -72 ? 3 : d.rssi > -84 ? 2 : 1;
        for (int k = 0; k < 4; k++) _g->fillRect(W - 32 + k * 6, y + 28 - k * 4, 4, 4 + k * 4, k < bars ? (bars > 1 ? C_GREEN : C_AMBER) : C_LINE);
      }
      scrollbar(top, bottom - top, content);
    }
    _g->clearClipRect();
    // zones of rows must not reach into the footer
    zone(0, bottom, W, foot, A_NONE);
    _g->fillRect(0, bottom, W, foot, BG);
    _g->drawFastHLine(0, bottom, W, C_LINE);
    if (_mg.waiting == ManagedNode::COMMAND) snprintf(line, sizeof(line), "Waiting for %s...", _mg.node.name);
    else if (can_send) snprintf(line, sizeof(line), "Not in the list? Put it in update mode over the mesh");
    else snprintf(line, sizeof(line), "Not in update mode yet? Log in to it from Nodes");
    text(W / 2, bottom + 14, line, MUTED, SMALL, W - 12, textdatum_t::middle_center);
    if (can_send) {
      snprintf(line, sizeof(line), "Update mode: %s", _mg.node.name);
      button(8, bottom + 27, 208, 40, line, C_RAISED, A_UPDATE, U_NODE_MODE);
      button(222, bottom + 27, 90, 40, "Other", C_RAISED, A_UPDATE, U_FIND_NODE);
    } else {
      button(60, bottom + 27, W - 120, 40, "Open Nodes", C_RAISED, A_UPDATE, U_FIND_NODE);
    }
    renderHeader("Firmware Updater", title, true);
    return;
  }

  clampScroll(0, 1);
  const char* name = updateNodeName(_up.target);
  auto match = DfuPackage::matchBoard(_up.board, _up.target.name);
  bool other = match == DfuPackage::DIFFERENT;
  bool not_repeater = _up.role[0] && strcmp(_up.role, "repeater") != 0;

  if (_up.step == FirmwareUpdate::READY) {
    auto card = [&](int y, const char* label, const char* what, const char* sub) {
      _g->fillSmoothRoundRect(8, y, W - 16, 52, 8, C_SURFACE);
      text(18, y + 11, label, MUTED, SMALL);
      text(18, y + 26, what, TXT, BODY, W - 36);
      text(18, y + 42, sub, MUTED, SMALL, W - 36);
    };
    snprintf(line, sizeof(line), "%s%s%u KB, file checked", _up.version, _up.version[0] ? ", " : "", (unsigned)(_up.package.firmware_len / 1024));
    card(top + 6, "NEW FIRMWARE", title, line);
    snprintf(line, sizeof(line), "%s  %02X:%02X:%02X:%02X:%02X:%02X", _up.target.name, _up.target.addr[0], _up.target.addr[1], _up.target.addr[2],
             _up.target.addr[3], _up.target.addr[4], _up.target.addr[5]);
    card(top + 62, "REPEATER", name, line);
    const char* w1 = other ? "These do not seem to belong together!" : not_repeater ? "This is not repeater firmware!"
                   : match == DfuPackage::UNKNOWN ? "Make sure that the file is for this board" : "The file is for this board";
    text(W / 2, top + 126, w1, other || not_repeater ? C_RED : match == DfuPackage::UNKNOWN ? C_AMBER : C_GREEN, BODY, W - 16, textdatum_t::middle_center);
    text(W / 2, top + 144, "Wrong firmware can only be repaired by USB", MUTED, SMALL, W - 12, textdatum_t::middle_center);
    button(8, H - 50, 100, 42, "Back", C_RAISED, A_BACK);
    button(116, H - 50, W - 124, 42, other || not_repeater ? "Update anyway" : "Update", other || not_repeater ? C_RED : accent(), A_UPDATE, U_START);
    renderHeader("Ready to update", nullptr, true);
    return;
  }

  // under way, or finished
  bool done = _up.phase == BleUpdater::DONE, failed = _up.phase == BleUpdater::FAILED;
  if (done || failed) {
    uint16_t c = done ? C_GREEN : C_RED;
    _g->fillSmoothCircle(W / 2, 72, 26, c);
    for (int i = 0; i < 2; i++) {
      if (done) { _g->drawWideLine(W / 2 - 12, 73, W / 2 - 3, 82, 2.5f, C_WHITE); _g->drawWideLine(W / 2 - 3, 82, W / 2 + 13, 63, 2.5f, C_WHITE); }
      else { _g->drawWideLine(W / 2, 58, W / 2, 75, 2.5f, C_WHITE); _g->fillSmoothCircle(W / 2, 84, 3, C_WHITE); }
    }
    text(W / 2, 116, done ? "Update complete" : _up.error, TXT, done ? TITLE : BODY, W - 16, textdatum_t::middle_center);
    if (done) {
      snprintf(line, sizeof(line), "Finished in %u:%02u min, %s is restarting", (unsigned)(_up.seconds / 60), (unsigned)(_up.seconds % 60), name);
      text(W / 2, 142, line, MUTED, SMALL, W - 12, textdatum_t::middle_center);
      button(60, H - 58, W - 120, 44, "Done", accent(), A_UPDATE, U_CLOSE);
    } else {
      text(W / 2, 140, _up.erased ? "It cannot work until an update succeeds." : "It still has its old firmware.", _up.erased ? C_AMBER : MUTED, SMALL, W - 12, textdatum_t::middle_center);
      text(W / 2, 156, _up.erased ? "It waits for the next try, go closer to it" : "Restart it to use it again, or try again", MUTED, SMALL, W - 12, textdatum_t::middle_center);
      button(8, H - 58, 100, 44, "Close", C_RAISED, A_UPDATE, U_CLOSE);
      button(116, H - 58, W - 124, 44, "Try again", accent(), A_UPDATE, U_AGAIN);
    }
    renderHeader("Firmware Updater", name, false);
    return;
  }

  static const char* const phases[] = { "", "", "Connecting...", "Restarting it for the update...", "Erasing the old firmware...", "Sending the new firmware",
                                        "Connection lost, going on...", "Checking the new firmware...", "", "" };
  uint32_t total = max<uint32_t>(_up.package.firmware_len, 1);
  int percent = min<uint32_t>((uint64_t)_up.sent * 100 / total, 100);
  snprintf(line, sizeof(line), "%d%%", percent);
  _g->setFont(&fonts::DejaVu24);
  text(W / 2, 80, line, C_WHITE, &fonts::DejaVu24, 0, textdatum_t::middle_center);
  _g->fillSmoothRoundRect(20, 104, W - 40, 16, 8, C_SURFACE);
  int len = (W - 40) * percent / 100;
  if (len >= 16) _g->fillSmoothRoundRect(20, 104, len, 16, 8, accent());
  text(W / 2, 142, phases[_up.phase], TXT, BODY, W - 16, textdatum_t::middle_center);
  snprintf(line, sizeof(line), "%u of %u KB, %u:%02u min", (unsigned)(_up.sent / 1024), (unsigned)(total / 1024), (unsigned)(_up.seconds / 60), (unsigned)(_up.seconds % 60));
  text(W / 2, 162, line, MUTED, SMALL, 0, textdatum_t::middle_center);
  text(W / 2, 198, "Stay close and keep both devices on.", C_AMBER, SMALL, 0, textdatum_t::middle_center);
  text(W / 2, 214, "Messages still arrive in the meantime", MUTED, SMALL, W - 12, textdatum_t::middle_center);
  renderHeader("Updating", name, false);
}
