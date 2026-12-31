#include "UITask.h"
#include <MyMesh.h>   // needs -I examples/companion_radio
#include "target.h"
#include <WiFi.h>
#include "../../m5stack_cardputer/ui-keyboard/RadioPresets.h"

extern MyMesh the_mesh;
extern volatile uint8_t wifi_disconnect_reason;   // main.cpp: last wifi_err_reason_t while not connected

#include "UIStyle.h"

// ------------------------------------------------ building blocks ------------------------------------------------

void UITask::zone(int x, int y, int w, int h, Act act, int arg) {
  if (_num_zones < (int)(sizeof(_zones) / sizeof(_zones[0])))
    _zones[_num_zones++] = { (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, (uint8_t)act, (int16_t)arg };
}

bool UITask::pressed(Act act, int arg) const {
  return _touch.down && !_touch.ignore && !_touch.drag && _touch.zone.act == act && _touch.zone.arg == arg;
}

uint16_t UITask::accent() const { return ACCENTS[_accent].color; }

uint16_t UITask::mix(uint16_t a, uint16_t b, uint8_t part) {
  auto ch = [part](int x, int y) { return x + (y - x) * part / 255; };
  return ch(a >> 11, b >> 11) << 11 | ch(a >> 5 & 63, b >> 5 & 63) << 5 | ch(a & 31, b & 31);
}

// the same name always gets the same colour
uint16_t UITask::nameColor(const char* name) {
  static const uint16_t c[] = { C_BLUE, C_TEAL, rgb(40, 160, 76), rgb(222, 110, 20), C_RED, C_PINK, C_PURPLE, rgb(20, 150, 200), rgb(176, 130, 10) };
  uint32_t h = 2166136261u;
  while (*name) h = (h ^ (uint8_t)*name++) * 16777619u;
  return c[(h ^ h >> 15) % (sizeof(c) / sizeof(c[0]))];
}

void UITask::text(int x, int y, const char* s, uint16_t color, const lgfx::IFont* font, int max_w, textdatum_t datum) {
  _g->setFont(font);
  _g->setTextColor(color);
  _g->setTextDatum(datum);
  if (max_w > 0 && _g->textWidth(s) > max_w) {
    char cut[UI_TEXT_LEN + 4];
    int n = min(strlen(s), sizeof(cut) - 4);
    memcpy(cut, s, n);
    do { strcpy(&cut[--n], "..."); } while (n > 0 && _g->textWidth(cut) > max_w);
    _g->drawString(cut, x, y);
  } else {
    _g->drawString(s, x, y);
  }
}

// word wrap in the BODY font. \returns number of lines (at least 1)
int UITask::wrap(const char* s, int max_w, uint8_t* start, uint8_t* len, int max_lines) const {
  int lines = 0, i = 0, n = strlen(s);
  do {
    int w = 0, j = i, space = -1;
    while (j < n) {
      w += _char_w[constrain(s[j] - ' ', 0, 94)];
      if (w > max_w && j > i) break;
      if (s[j] == ' ') space = j;
      j++;
    }
    int end = j;
    if (j < n && s[j] != ' ' && space > i) { end = space; j = space; }
    start[lines] = i;
    len[lines] = end - i;
    lines++;
    i = j;
    while (i < n && s[i] == ' ') i++;
  } while (i < n && lines < max_lines);
  return lines;
}

void UITask::icon(int x, int y, int which, uint16_t c) {
  switch (which) {
    case IC_CHAT:
      _g->fillSmoothRoundRect(x - 9, y - 8, 19, 13, 4, c);
      _g->fillTriangle(x - 5, y + 4, x + 1, y + 4, x - 5, y + 9, c);
      break;
    case IC_PERSON:
      _g->fillSmoothCircle(x, y - 4, 4, c);
      _g->fillSmoothRoundRect(x - 8, y + 2, 17, 12, 6, c);
      _g->fillRect(x - 8, y + 9, 17, 6, C_SURFACE);
      break;
    case IC_NODE:
      _g->drawWideLine(x, y - 3, x - 5, y + 8, 1, c);
      _g->drawWideLine(x, y - 3, x + 5, y + 8, 1, c);
      _g->fillSmoothCircle(x, y - 4, 2, c);
      _g->drawArc(x, y - 4, 7, 6, 310, 50, c);
      _g->drawArc(x, y - 4, 7, 6, 130, 230, c);
      break;
    case IC_GEAR:
      for (int a = 0; a < 8; a++) {
        float r = a * PI / 4;
        _g->drawWideLine(x, y, x + cosf(r) * 8, y + sinf(r) * 8, 1.6f, c);
      }
      _g->fillSmoothCircle(x, y, 6, c);
      _g->fillSmoothCircle(x, y, 2, C_SURFACE);
      break;
    case IC_BACK:
      _g->drawWideLine(x + 3, y - 6, x - 3, y, 1.4f, c);
      _g->drawWideLine(x - 3, y, x + 3, y + 6, 1.4f, c);
      break;
    case IC_SEND:
      _g->fillTriangle(x - 7, y - 7, x + 9, y, x - 7, y + 7, c);
      break;
    case IC_SEARCH:
      _g->drawCircle(x - 1, y - 1, 5, c);
      _g->drawCircle(x - 1, y - 1, 4, c);
      _g->drawWideLine(x + 3, y + 3, x + 6, y + 6, 1.2f, c);
      break;
    case IC_MORE:
      for (int i = -1; i <= 1; i++) _g->fillSmoothCircle(x, y + i * 6, 1, c);
      break;
    case IC_CLOSE:
      _g->drawWideLine(x - 4, y - 4, x + 4, y + 4, 1.2f, c);
      _g->drawWideLine(x - 4, y + 4, x + 4, y - 4, 1.2f, c);
      break;
    case IC_PLUS:
      _g->drawWideLine(x - 6, y, x + 6, y, 1.2f, c);
      _g->drawWideLine(x, y - 6, x, y + 6, 1.2f, c);
      break;
    case IC_APPS:
      for (int i = 0; i < 4; i++) _g->fillSmoothRoundRect(x - 8 + (i & 1) * 10, y - 8 + (i >> 1) * 10, 7, 7, 2, c);
      break;
    case IC_CAMERA:
      _g->fillSmoothRoundRect(x - 10, y - 6, 21, 14, 3, c);
      _g->fillRect(x - 4, y - 9, 9, 4, c);
      _g->fillSmoothCircle(x, y + 1, 4, C_SURFACE);
      _g->fillSmoothCircle(x, y + 1, 2, c);
      break;
    case IC_MIC:
      _g->fillSmoothRoundRect(x - 3, y - 9, 7, 12, 3, c);
      _g->drawArc(x, y - 1, 7, 6, 0, 180, c);
      _g->fillRect(x, y + 6, 1, 3, c);
      _g->fillRect(x - 3, y + 8, 7, 2, c);
      break;
    case IC_PLAY:
      _g->fillTriangle(x - 4, y - 7, x + 8, y, x - 4, y + 7, c);
      break;
    case IC_STOP:
      _g->fillRect(x - 5, y - 5, 11, 11, c);
      break;
    case IC_CHECK:
      _g->drawWideLine(x - 5, y, x - 1, y + 4, 1.3f, c);
      _g->drawWideLine(x - 1, y + 4, x + 6, y - 4, 1.3f, c);
      break;
  }
}

void UITask::star(int cx, int cy, int r, uint16_t c) {
  float px[10], py[10];
  for (int i = 0; i < 10; i++) {
    float a = i * PI / 5 - PI / 2, d = i & 1 ? r * 0.45f : r;
    px[i] = cx + cosf(a) * d;
    py[i] = cy + sinf(a) * d;
  }
  for (int i = 0; i < 10; i++) _g->fillTriangle(cx, cy, px[i], py[i], px[(i + 1) % 10], py[(i + 1) % 10], c);
}

void UITask::avatar(int cx, int cy, int r, const Conv& c) {
  uint16_t col = nameColor(c.name);
  if (c.is_channel) _g->fillSmoothRoundRect(cx - r, cy - r, r * 2 + 1, r * 2 + 1, r / 2, col);
  else _g->fillSmoothCircle(cx, cy, r, col);
  if (!c.is_channel && c.type != ADV_TYPE_CHAT) {
    icon(cx, cy, c.type == ADV_TYPE_ROOM ? IC_CHAT : IC_NODE, C_WHITE);
    return;
  }
  const char* p = c.name;
  while (*p && !isalnum((uint8_t)*p)) p++;
  char s[2] = { c.is_channel ? '#' : *p ? (char)toupper(*p) : '?', 0 };
  text(cx + 1, cy + 1, s, C_WHITE, TITLE, 0, textdatum_t::middle_center);
}

void UITask::toggle(int x, int cy, bool on) {
  _g->fillSmoothRoundRect(x, cy - 10, 38, 21, 10, on ? C_GREEN : C_RAISED);
  _g->fillSmoothCircle(on ? x + 27 : x + 10, cy, 8, C_WHITE);
}

void UITask::button(int x, int y, int w, int h, const char* label, uint16_t color, Act act, int arg) {
  _g->fillSmoothRoundRect(x, y, w, h, 8, pressed(act, arg) ? mix(color, C_WHITE, 70) : color);
  text(x + w / 2, y + h / 2 + 1, label, C_WHITE, BODY, w - 8, textdatum_t::middle_center);
  zone(x, y, w, h, act, arg);
}

void UITask::clampScroll(int content, int visible) {
  _max_scroll = max(0, content - visible);
  _scroll = constrain(_scroll, 0, _max_scroll);
}

void UITask::scrollbar(int y, int h, int content) {
  if (content <= h) return;
  int len = max(h * h / content, 16);
  int pos = (h - len) * _scroll / max(_max_scroll, 1);
  if (_screen == Screen::CHAT || _screen == Screen::CONSOLE) pos = h - len - pos;
  _g->fillRoundRect(W - 4, y + pos, 3, len, 1, _touch.drag || _fling != 0 ? accent() : C_RAISED);
}

// ------------------------------------------------ frame ------------------------------------------------

void UITask::render() {
  if (_list_dirty) buildList();
  _num_zones = 0;
  _g->clearClipRect();
  _g->fillScreen(BG);

  switch (_screen) {
    case Screen::HOME: {
      static const char* const names[] = { "Chats", "Contacts", "Nodes", "Settings" };
      int bottom = _osk ? H - OSK_H : H - TABS_H;
      if (_tab == Tab::SETTINGS) renderSettings(HEADER_H, bottom); else renderList(HEADER_H, bottom);
      renderHeader(names[(int)_tab], nullptr, false);
      if (_osk) renderKeyboard(bottom); else renderTabs();
      break;
    }
    case Screen::CHAT: renderChat(); break;
    case Screen::EDIT: renderEdit(); break;
    case Screen::PICK: renderPick(); break;
    case Screen::QR:   renderQR(); break;
    case Screen::INFO: renderInfo(); break;
    case Screen::MANAGE:  renderManage(); break;
    case Screen::CONSOLE: renderConsole(); break;
    case Screen::APPS:    renderApps(); break;
    case Screen::UPDATE:  renderUpdate(); break;
    case Screen::BITCHAT:     renderBitchat(); break;
    case Screen::BC_CHAT:     renderBitchatChat(); break;
    case Screen::BC_SETTINGS: renderBitchatSettings(); break;
    case Screen::BC_PERSON:   renderBitchatPerson(); break;
    case Screen::BC_CAMERA:   renderBitchatCamera(); break;
    case Screen::BC_PHOTO:    renderBitchatPhoto(); break;
  }

  if (_modal == Modal::SHEET) renderSheet();
  if (_modal == Modal::CONFIRM) renderConfirm();
  if (_modal == Modal::MESSAGE) renderMessageMenu();
  if (_toast.until) renderToast();
  _display->endFrame();
}

// connection and radio state, right-aligned in the header. \returns x of its left edge
int UITask::renderStatus() {
  int x = W - 8, y = HEADER_H / 2;
  if (_batt >= 0) {
    x -= 24;
    uint16_t c = _batt > 40 ? C_GREEN : _batt > 15 ? C_AMBER : C_RED;
    _g->drawRoundRect(x, y - 6, 22, 12, 3, C_WHITE);
    _g->fillRect(x + 22, y - 2, 2, 5, C_WHITE);
    _g->fillRect(x + 2, y - 4, max(1, 18 * _batt / 100), 8, _power ? C_GREEN : c);
    if (_power != CoreS3Board::ON_BATTERY) {   // lightning bolt with a dark edge
      for (int i = 4; i >= 0; i--) {
        int bx = x + 11 + (i == 1) - (i == 2), by = y + (i == 3) - (i == 4);
        uint16_t bolt = i ? 0 : C_WHITE;
        _g->fillTriangle(bx + 2, by - 8, bx - 5, by + 1, bx + 1, by + 1, bolt);
        _g->fillTriangle(bx - 2, by + 8, bx + 5, by - 1, bx - 1, by - 1, bolt);
      }
    }
    x -= 8;
  }
  if (_prefs->wifi_enabled && _prefs->getWifiSSID()[0]) {
    uint16_t c = WiFi.status() == WL_CONNECTED ? C_WHITE : mix(accent(), C_WHITE, 90);
    x -= 14;
    for (int r = 4; r <= 12; r += 4) _g->fillArc(x + 7, y + 6, r, r - 1, 225, 315, c);
    _g->fillCircle(x + 7, y + 5, 1, c);
    x -= 8;
  }
  if (_bt_enabled || _bc.bluetooth) {
    uint16_t c = (_bc.bluetooth ? _bc.links && _bc.links->numLinks() : hasConnection()) ? C_WHITE : mix(accent(), C_WHITE, 90);
    x -= 8;
    _g->drawLine(x + 4, y - 7, x + 4, y + 7, c);
    _g->drawLine(x + 4, y - 7, x + 8, y - 3, c);
    _g->drawLine(x + 8, y - 3, x, y + 4, c);
    _g->drawLine(x + 4, y + 7, x + 8, y + 3, c);
    _g->drawLine(x + 8, y + 3, x, y - 4, c);
    x -= 9;
  }
  // radio: green while receiving, orange while sending
  x -= 10;
  uint16_t c = _tx_flash ? C_ORANGE : _rx_flash ? rgb(90, 255, 130) : mix(accent(), C_WHITE, 90);
  _g->fillSmoothCircle(x + 4, y, _tx_flash || _rx_flash ? 5 : 3, c);
  x -= 8;

  uint32_t now = the_mesh.getRTCClock()->getCurrentTime();
  char t[8];
  timeText(t, sizeof(t), now);
  text(x, y + 1, t, C_WHITE, BODY, 0, textdatum_t::middle_right);
  return x - 42;
}

void UITask::renderHeader(const char* title, const char* subtitle, bool back) {
  uint16_t c = accent();
  _g->fillGradientRect(0, 0, W, HEADER_H, c, mix(c, 0, 90), lgfx::gradient_fill_styles::vertical_linear);
  int x = 10, right = W - 8;
  if (back) {
    if (pressed(A_BACK)) _g->fillRect(0, 0, 40, HEADER_H, mix(c, C_WHITE, 60));
    icon(18, HEADER_H / 2, IC_BACK, C_WHITE);
    zone(0, 0, 48, HEADER_H + 4, A_BACK);
    x = 40;
  }
  if (_screen == Screen::APPS) right = renderStatus();
  if (_screen == Screen::HOME) {
    if (pressed(A_APPS)) _g->fillRect(0, 0, 36, HEADER_H, mix(c, C_WHITE, 60));
    icon(18, HEADER_H / 2, IC_APPS, C_WHITE);
    zone(0, 0, 40, HEADER_H + 2, A_APPS);
    x = 38;
    right = renderStatus();
    if (_tab != Tab::SETTINGS) {
      right -= 28;
      icon(right + 12, HEADER_H / 2, _osk || _filter[0] ? IC_CLOSE : IC_SEARCH, C_WHITE);
      zone(right - 4, 0, 34, HEADER_H + 2, A_SEARCH);
      if (_tab == Tab::CHATS) {
        right -= 34;
        if (pressed(A_ADD_CHANNEL)) _g->fillSmoothCircle(right + 12, HEADER_H / 2, 13, mix(c, C_WHITE, 60));
        icon(right + 12, HEADER_H / 2, IC_PLUS, C_WHITE);
        zone(right - 6, 0, 36, HEADER_H + 2, A_ADD_CHANNEL);
      }
    }
  } else if (_screen == Screen::CHAT) {
    right = W - 34;
    icon(W - 16, HEADER_H / 2, IC_MORE, C_WHITE);
    zone(W - 40, 0, 40, HEADER_H + 4, A_MORE);
  } else if (_screen == Screen::BITCHAT || (_screen == Screen::BC_CHAT && !_bc.chat.broadcast())) {
    right = W - 34;
    icon(W - 18, HEADER_H / 2, _screen == Screen::BITCHAT ? IC_GEAR : IC_MORE, C_WHITE);
    zone(W - 44, 0, 44, HEADER_H + 4, A_BITCHAT, _screen == Screen::BITCHAT ? B_SETTINGS : B_PERSON);
  } else if (_screen == Screen::EDIT) {
    right = W - 72;
    button(W - 66, 4, 60, HEADER_H - 8, _edit == S_M_PASSWORD ? "Log in" : _edit == S_CH_JOIN ? "Next" : _edit == S_CH_CREATE ? "Create" : _edit == S_CH_HASHTAG || _edit == S_CH_KEY ? "Join" : "Save", mix(c, C_WHITE, 70), A_SAVE);
  }
  if (subtitle) {
    text(x, 11, title, C_WHITE, BODY, right - x);
    text(x, 24, subtitle, mix(c, C_WHITE, 190), SMALL, right - x);
  } else {
    text(x, HEADER_H / 2 + 1, title, C_WHITE, TITLE, right - x);
  }
}

void UITask::renderTabs() {
  static const char* const names[] = { "Chats", "Contacts", "Nodes", "Settings" };
  static const uint8_t icons[] = { IC_CHAT, IC_PERSON, IC_NODE, IC_GEAR };
  int y = H - TABS_H, w = W / 4;
  _g->fillRect(0, y, W, TABS_H, C_SURFACE);
  _g->drawFastHLine(0, y, W, C_LINE);
  int unread = countUnread();
  for (int i = 0; i < 4; i++) {
    bool on = (int)_tab == i;
    uint16_t c = on ? mix(accent(), C_WHITE, 60) : pressed(A_TAB, i) ? C_WHITE : MUTED;
    if (on) _g->fillRoundRect(i * w + 16, y, w - 32, 3, 1, c);
    icon(i * w + w / 2, y + 17, icons[i], c);
    text(i * w + w / 2, y + 36, names[i], c, SMALL, 0, textdatum_t::middle_center);
    if (i == 0 && unread) {
      char s[8];
      snprintf(s, sizeof(s), unread > 99 ? "99+" : "%d", unread);
      int bw = 12 + 6 * (strlen(s) - 1);
      _g->fillSmoothRoundRect(w / 2 + 6, y + 4, bw + 3, 14, 7, C_RED);
      text(w / 2 + 6 + (bw + 3) / 2 + 1, y + 11, s, C_WHITE, SMALL, 0, textdatum_t::middle_center);
    }
    zone(i * w, y, w, TABS_H, A_TAB, i);
  }
}

// ------------------------------------------------ lists ------------------------------------------------

void UITask::renderList(int top, int bottom) {
  if (_filter[0] || _osk) {
    _g->fillSmoothRoundRect(8, top + 5, W - 16, 24, 10, C_SURFACE);
    icon(24, top + 17, IC_SEARCH, MUTED);
    text(38, top + 18, _filter[0] ? _filter : "Search", _filter[0] ? TXT : MUTED, BODY, W - 70);
    top += 33;
  }
  int visible = bottom - top;
  bool nobody = _tab == Tab::CONTACTS && !_filter[0] && _num_list > 0;   // rooms only: say why there are no people
  for (int i = 0; i < _num_list && nobody; i++) nobody = _list[i].conv.type != ADV_TYPE_CHAT;
  int content = _num_list * ROW_H + (nobody ? 50 : 0);
  clampScroll(content, visible);

  if (_num_list == 0) {
    int y = (top + bottom) / 2;
    icon(W / 2, y - 24, _tab == Tab::CHATS ? IC_CHAT : _tab == Tab::NODES ? IC_NODE : IC_PERSON, MUTED);
    text(W / 2, y + 6, _filter[0] ? "Nothing found" : _tab == Tab::CHATS ? "No channels yet" : "Nobody heard yet", TXT, BODY, 0, textdatum_t::middle_center);
    if (!_filter[0]) text(W / 2, y + 26, "Send an advert from Settings to say hello", MUTED, SMALL, 0, textdatum_t::middle_center);
    return;
  }

  _g->setClipRect(0, top, W, visible);
  for (int i = _scroll / ROW_H; i < _num_list; i++) {
    int y = top + i * ROW_H - _scroll;
    if (y >= bottom) break;
    const ListEntry& e = _list[i];
    if (pressed(A_ROW, i)) _g->fillRect(0, y, W, ROW_H, C_RAISED);
    else if (i == _sel) {
      _g->fillRect(0, y, W, ROW_H, C_SURFACE);
      _g->fillRect(0, y + 4, 3, ROW_H - 8, accent());
    }
    avatar(26, y + ROW_H / 2, 16, e.conv);

    char right[20] = "", sub[UI_TEXT_LEN + 8];
    if (_tab == Tab::CHATS) {
      if (e.msg >= 0) {
        const ChatMessage& m = _msgs[e.msg];
        timeText(right, sizeof(right), m.time);
        snprintf(sub, sizeof(sub), "%s%s%.160s", m.outgoing ? "You: " : m.from, m.outgoing || !m.from[0] ? "" : ": ", m.text);
      } else {
        strcpy(sub, e.conv.is_channel ? "Channel" : e.conv.type == ADV_TYPE_ROOM ? "Room" : "No messages yet");
      }
    } else {
      static const char* const types[] = { "Unknown", "Contact", "Repeater", "Room", "Sensor" };
      char ago[24];
      agoText(ago, sizeof(ago), e.heard);
      snprintf(sub, sizeof(sub), "%s, heard %s", types[e.conv.type < 5 ? e.conv.type : 0], ago);
      if (e.hops == 0) strcpy(right, "direct");
      else if (e.hops != 0xFF) snprintf(right, sizeof(right), e.hops == 1 ? "1 hop" : "%d hops", e.hops);
    }

    int x_right = W - 12;
    uint16_t right_col = _tab == Tab::CHATS ? (e.unread ? mix(accent(), C_WHITE, 90) : MUTED) : e.hops == 0 ? C_GREEN : C_AMBER;
    text(x_right, y + 15, right, right_col, SMALL, 0, textdatum_t::middle_right);
    int name_w = x_right - 52 - (right[0] ? _g->textWidth(right) + 8 : 0) - (e.fav ? 16 : 0);
    text(52, y + 15, e.conv.name, TXT, BODY, name_w);
    if (e.fav) star(52 + _g->textWidth(e.conv.name) > 52 + name_w ? 60 + name_w : 62 + _g->textWidth(e.conv.name), y + 14, 6, C_AMBER);
    text(52, y + 32, sub, e.unread ? TXT : MUTED, SMALL, W - 64 - (e.unread ? 28 : 0));
    if (e.unread) {
      char n[8];
      snprintf(n, sizeof(n), e.unread > 99 ? "99+" : "%d", e.unread);
      _g->fillSmoothRoundRect(W - 34, y + 24, 24, 16, 8, accent());
      text(W - 21, y + 32, n, C_WHITE, SMALL, 0, textdatum_t::middle_center);
    }
    _g->drawFastHLine(52, y + ROW_H - 1, W - 52, C_LINE);
    int zy = max(y, top);
    zone(0, zy, W, min(y + ROW_H, bottom) - zy, A_ROW, i);
  }
  if (nobody) {
    int y = top + _num_list * ROW_H - _scroll;
    text(W / 2, y + 18, "No people yet. They show up here once", MUTED, SMALL, 0, textdatum_t::middle_center);
    text(W / 2, y + 33, "their node has sent an advert.", MUTED, SMALL, 0, textdatum_t::middle_center);
  }
  scrollbar(top, visible, content);
  _g->clearClipRect();
}

// ------------------------------------------------ settings ------------------------------------------------

void UITask::renderSettings(int top, int bottom) {
  int y = top - _scroll;
  _g->setClipRect(0, top, W, bottom - top);

  auto section = [&](const char* name) {
    text(12, y + 17, name, mix(accent(), C_WHITE, 90), SMALL);
    y += 27;
  };
  // 'on': -1 = not a switch. \returns false if the row is out of sight
  auto row = [&](Setting id, uint16_t color, const char* label, const char* value, int on = -1) {
    int ry = y;
    y += SETTING_H;
    if (ry >= bottom || ry + SETTING_H <= top) return;
    _g->fillRect(0, ry, W, SETTING_H, pressed(A_SETTING, id) ? C_RAISED : C_SURFACE);
    _g->drawFastHLine(44, ry + SETTING_H - 1, W - 44, C_LINE);
    _g->fillSmoothRoundRect(12, ry + 10, 22, 22, 6, color);
    char initial[2] = { label[0], 0 };
    text(24, ry + 22, initial, C_WHITE, BODY, 0, textdatum_t::middle_center);
    text(44, ry + 21, label, TXT, BODY);
    int lw = _g->textWidth(label);
    if (on >= 0) toggle(W - 50, ry + 21, on);
    if (value && value[0]) text(on >= 0 ? W - 58 : W - 12, ry + 21, value, MUTED, BODY, W - 74 - lw - (on >= 0 ? 46 : 0), textdatum_t::middle_right);
    int zy = max(ry, top);
    zone(0, zy, W, min(ry + SETTING_H, bottom) - zy, A_SETTING, id);
  };
  auto slider = [&](Setting id, uint16_t color, const char* label, float v, const char* value) {
    int ry = y;
    y += SETTING_H + 12;
    if (ry >= bottom || ry + SETTING_H + 12 <= top) return;
    _g->fillRect(0, ry, W, SETTING_H + 12, C_SURFACE);
    _g->drawFastHLine(44, ry + SETTING_H + 11, W - 44, C_LINE);
    text(44, ry + 14, label, TXT, BODY);
    text(W - 12, ry + 14, value, MUTED, BODY, 0, textdatum_t::middle_right);
    _g->fillSmoothRoundRect(12, ry + 16, 22, 22, 6, color);
    char initial[2] = { label[0], 0 };
    text(24, ry + 28, initial, C_WHITE, BODY, 0, textdatum_t::middle_center);
    int x0 = 52, w = W - 72, cy = ry + 37;
    _g->fillSmoothRoundRect(x0, cy - 3, w, 6, 3, C_RAISED);
    _g->fillSmoothRoundRect(x0, cy - 3, max(6, (int)(w * v)), 6, 3, accent());
    _g->fillSmoothCircle(x0 + w * v, cy, 9, C_WHITE);
    int zy = max(cy - 16, top), zb = min(cy + 17, bottom);
    if (zb > zy) zone(x0 - 10, zy, w + 20, zb - zy, A_SLIDER, id);
  };

  char v[48];
  section("THIS NODE");
  row(S_NAME, C_BLUE, "Name", _prefs->node_name);
  row(S_ADVERT, C_GREEN, "Advert nearby", "Send");
  row(S_ADVERT_FLOOD, C_TEAL, "Advert to whole mesh", "Send");
  row(S_QR, C_PURPLE, "QR code to add me", ">");

  section("RADIO");
  snprintf(v, sizeof(v), "%.3f SF%u", _prefs->freq, _prefs->sf);
  row(S_PRESET, C_ORANGE, "Preset", v);
  snprintf(v, sizeof(v), "%d dBm", (int)_prefs->tx_power_dbm);
  slider(S_TX_POWER, C_RED, "Transmit power", constrain(_prefs->tx_power_dbm, 0, MAX_LORA_TX_POWER) / (float)MAX_LORA_TX_POWER, v);
  row(S_REGION, C_TEAL, "Region", _prefs->default_scope_name[0] ? _prefs->default_scope_name : "none");

  section("CONNECTIONS");
  snprintf(v, sizeof(v), "PIN %06u", (unsigned)_ble_pin);
  row(S_BLUETOOTH, C_BLUE, "Bluetooth", v, _bt_enabled);
  if (!_prefs->wifi_enabled || !_prefs->getWifiSSID()[0]) v[0] = 0;
  else if (_wifi_dirty) strcpy(v, "restart needed");
  else if (WiFi.status() == WL_CONNECTED) StrHelper::strncpy(v, WiFi.localIP().toString().c_str(), sizeof(v));
  else switch (wifi_disconnect_reason) {
    case WIFI_REASON_NO_AP_FOUND: strcpy(v, "network not found"); break;
    case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_HANDSHAKE_TIMEOUT: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_EXPIRE: strcpy(v, "check password"); break;
    default: strcpy(v, "connecting...");
  }
  row(S_WIFI, C_TEAL, "WiFi", v, _prefs->wifi_enabled);
  row(S_SSID, C_TEAL, "Network", _prefs->wifi_ssid[0] ? _prefs->wifi_ssid : "not set");
  row(S_PASSWORD, C_TEAL, "Password", _prefs->wifi_pwd[0] ? "******" : "not set");
  if (_wifi_dirty) row(S_RESTART, C_AMBER, "Restart to apply WiFi", ">");

  section("SCREEN");
  snprintf(v, sizeof(v), "%d%%", _brightness * 100 / 255);
  slider(S_BRIGHTNESS, C_AMBER, "Brightness", (_brightness - 10) / 245.0f, v);
  row(S_ACCENT, accent(), "Colour", ACCENTS[_accent].name);
  uint32_t off = _prefs->ui_auto_off_delay;
  if (off == 0) strcpy(v, "never"); else snprintf(v, sizeof(v), off < 60 ? "%u s" : "%u min", (unsigned)(off < 60 ? off : off / 60));
  row(S_TIMEOUT, C_PURPLE, "Turn off after", v);
  snprintf(v, sizeof(v), "UTC%+g", _prefs->tz_offset);
  row(S_TIMEZONE, C_BLUE, "Time zone", v);

  section("ALERTS");
  row(S_LEDS, C_BLUE, "Light for private messages", nullptr, _led_dm);
  row(S_SND_DM, C_PINK, "Sound: private messages", nullptr, _snd_dm);
  row(S_SND_CHANNEL, C_PINK, "Sound: channels", nullptr, _snd_channel);
  row(S_SND_MENTION, C_PINK, "Sound: mentions of me", nullptr, _snd_mention);
  snprintf(v, sizeof(v), "%d", _volume);
  slider(S_VOLUME, C_PINK, "Volume", (_volume - 1) / 9.0f, v);

  section("DEVICE");
  row(S_INFO, C_TEAL, "Information", ">");
  row(S_FACTORY_RESET, C_RED, "Erase everything", ">");
  y += 10;

  int content = y + _scroll - top;
  scrollbar(top, bottom - top, content);
  _g->clearClipRect();
  int before = _scroll;
  clampScroll(content, bottom - top);
  if (_scroll != before) _dirty = true;   // drawn past the end: once more
}

// ------------------------------------------------ chat ------------------------------------------------

int UITask::messageHeight(ChatMessage& m) {
  if (m.height == 0) m.height = bubbleHeight(m.from, m.text);
  return m.height;
}

int UITask::bubbleHeight(const char* from, const char* txt) const {
  uint8_t start[24], len[24];
  return 8 + (from[0] ? 13 : 0) + wrap(txt, BUBBLE_W, start, len, 24) * LINE_H + 13 + 6;
}

void UITask::renderMessage(ChatMessage& m, int y) {
  char foot[40];
  timeText(foot, sizeof(foot), m.time);
  char* f = foot + strlen(foot);
  if (m.outgoing) strcpy(f, m.failed ? "  not sent" : m.delivered ? "  delivered" : "  sent");
  else if (m.hops == 0xFF) snprintf(f, foot + sizeof(foot) - f, "  direct  %.0f dB", m.snr4 / 4.0f);
  else snprintf(f, foot + sizeof(foot) - f, "  %d hop%s  %.0f dB", m.hops, m.hops == 1 ? "" : "s", m.snr4 / 4.0f);

  renderBubble(m.from, m.text, foot, m.outgoing, m.failed, m.delivered, m.height, y);
}

void UITask::renderBubble(const char* from, const char* txt, const char* foot, bool outgoing, bool failed, bool delivered, int height, int y) {
  uint8_t start[24], len[24];
  int n = wrap(txt, BUBBLE_W, start, len, 24);
  char line[256];
  _g->setFont(SMALL);
  int w = max(_g->textWidth(foot), _g->textWidth(from));
  _g->setFont(BODY);
  for (int i = 0; i < n; i++) {
    memcpy(line, txt + start[i], len[i]);
    line[len[i]] = 0;
    w = max<int>(w, _g->textWidth(line));
  }
  w += 18;
  int h = height - 6, x = outgoing ? W - 10 - w : 8;
  uint16_t bg = failed ? mix(C_RED, 0, 90) : outgoing ? mix(accent(), 0, 60) : C_SURFACE;
  uint16_t faint = outgoing ? mix(bg, C_WHITE, 170) : MUTED;
  _g->fillSmoothRoundRect(x, y, w, h, 9, bg);
  if (outgoing) _g->fillRect(x + w - 9, y + h - 9, 9, 9, bg); else _g->fillRect(x, y + h - 9, 9, 9, bg);

  int ty = y + 5;
  if (from[0]) {
    text(x + 9, ty + 6, from, mix(nameColor(from), C_WHITE, 90), SMALL, W - 40);
    ty += 13;
  }
  for (int i = 0; i < n; i++, ty += LINE_H) {
    memcpy(line, txt + start[i], len[i]);
    line[len[i]] = 0;
    text(x + 9, ty + 7, line, C_WHITE, BODY);
  }
  text(x + 9, ty + 7, foot, delivered ? rgb(130, 255, 170) : faint, SMALL);
}

void UITask::renderChat() {
  int reply_h = _reply_to[0] ? 22 : 0;
  int bottom = (_osk ? H - OSK_H : H) - inputBarHeight(_input);

  // messages, newest at the bottom
  int content = 6;
  for (int i = 0; i < _num_msgs; i++) if (_msgs[i].conv == _chat) content += messageHeight(_msgs[i]);
  int msg_bottom = bottom - reply_h, visible = msg_bottom - HEADER_H;
  clampScroll(content, visible);
  _g->setClipRect(0, HEADER_H, W, visible);
  int y = msg_bottom + _scroll;
  for (int i = _num_msgs - 1; i >= 0 && y > HEADER_H; i--) {
    if (!(_msgs[i].conv == _chat)) continue;
    y -= _msgs[i].height;
    if (y >= msg_bottom) continue;
    if (pressed(A_MESSAGE, i)) _g->fillRect(0, y - 3, W, _msgs[i].height, C_RAISED);
    renderMessage(_msgs[i], y);
    if (_msgs[i].from[0]) {
      int zy = max(y, HEADER_H + 4);
      zone(0, zy, W, min(y + _msgs[i].height, msg_bottom) - zy, A_MESSAGE, i);
    }
  }
  if (content == 6) {
    avatar(W / 2, HEADER_H + visible / 2 - 22, 20, _chat);
    text(W / 2, HEADER_H + visible / 2 + 14, "No messages yet", MUTED, BODY, 0, textdatum_t::middle_center);
  }
  scrollbar(HEADER_H, visible, content);
  _g->clearClipRect();

  char sub[48];
  if (_chat.is_channel) {
    strcpy(sub, "Channel");
  } else {
    ContactInfo* live = the_mesh.lookupContactByPubKey(_chat.key, sizeof(_chat.key));
    char ago[24];
    agoText(ago, sizeof(ago), live ? live->lastmod : 0);
    snprintf(sub, sizeof(sub), "%s, heard %s", _chat.type == ADV_TYPE_ROOM ? "Room" : "Contact", ago);
  }
  renderHeader(_chat.name, sub, true);

  if (reply_h) {
    char name[32], label[48];
    plainText(name, sizeof(name), _reply_to);
    snprintf(label, sizeof(label), "Reply to %s", name);
    _g->fillRect(0, msg_bottom, W, reply_h, C_RAISED);
    _g->fillRect(0, msg_bottom, 4, reply_h, nameColor(name));
    text(14, msg_bottom + reply_h / 2 + 1, label, C_WHITE, SMALL, W - 60);
    icon(W - 22, msg_bottom + reply_h / 2, IC_CLOSE, MUTED);
    zone(0, msg_bottom, W, reply_h, A_CANCEL_REPLY);
  }
  renderInputBar(_input, inputLimit());
}

// grows with the text, up to 3 lines
int UITask::inputBarHeight(const char* input) const {
  uint8_t start[32], len[32];
  return 21 + min(wrap(input, W - 86, start, len, 32), 3) * LINE_H;
}

// \param media  buttons for a photo and a voice message, as long as nothing is written
void UITask::renderInputBar(const char* input, int limit, bool media) {
  media = media && input[0] == 0;
  uint8_t start[32], len[32];
  int lines = wrap(input, W - 86, start, len, 32);
  if (input[0] && input[strlen(input) - 1] == ' ' && len[lines - 1] < 255) len[lines - 1] = strlen(input) - start[lines - 1];
  int shown = min(lines, 3);
  int bar_h = inputBarHeight(input), bottom = (_osk ? H - OSK_H : H) - bar_h;
  _g->fillRect(0, bottom, W, bar_h, C_SURFACE);
  _g->fillSmoothRoundRect(6, bottom + 5, W - (media ? 98 : 58), bar_h - 10, 10, _osk ? mix(C_RAISED, accent(), 60) : C_RAISED);
  if (input[0] == 0) {
    text(16, bottom + bar_h / 2 + 1, "Message", MUTED, BODY);
  } else {
    char line[256];
    for (int i = 0; i < shown; i++) {
      int l = lines - shown + i;
      memcpy(line, input + start[l], len[l]);
      line[len[l]] = 0;
      text(16, bottom + 18 + i * LINE_H, line, C_WHITE, BODY);
    }
    _g->fillRect(17 + _g->textWidth(line), bottom + 11 + (shown - 1) * LINE_H, 2, 14, mix(accent(), C_WHITE, 90));
    int left = limit - strlen(input);
    if (left < 30) {
      snprintf(line, sizeof(line), "%d", left);
      text(W - 58, bottom + 12, line, left < 10 ? C_RED : C_AMBER, SMALL, 0, textdatum_t::middle_right);
    }
  }
  zone(0, bottom, W - (media ? 90 : 50), bar_h, A_FIELD);
  if (media) {
    for (int i = 0; i < 2; i++) {
      int x = W - 66 + i * 40, act = i ? B_MIC : B_CAMERA;
      _g->fillSmoothCircle(x, bottom + bar_h / 2, 15, pressed(A_BITCHAT, act) ? mix(C_RAISED, C_WHITE, 80) : C_RAISED);
      icon(x, bottom + bar_h / 2, i ? IC_MIC : IC_CAMERA, C_WHITE);
      zone(x - 22 + i * 2, bottom - 4, 44, bar_h + 4, A_BITCHAT, act);
    }
    if (_osk) renderKeyboard(H - OSK_H);
    return;
  }
  uint16_t send = input[0] ? accent() : C_RAISED;
  _g->fillSmoothCircle(W - 26, bottom + bar_h / 2, 15, pressed(A_SEND) ? mix(send, C_WHITE, 80) : send);
  icon(W - 26, bottom + bar_h / 2, IC_SEND, input[0] ? C_WHITE : MUTED);
  zone(W - 50, bottom, 50, bar_h, A_SEND);
  if (_osk) renderKeyboard(H - OSK_H);
}

void UITask::renderKeyboard(int y) {
  static const char* const abc[] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
  static const char* const sym[] = { "1234567890", "@#$&-+()/", "*\"':;!?" };
  _g->fillRect(0, y, W, OSK_H, mix(BG, 0, 100));
  auto key = [&](int x, int ky, int w, const char* label, int code, uint16_t color) {
    bool p = pressed(A_KEY, code);
    _g->fillRoundRect(x + 1, ky + 2, w - 2, OSK_KEY_H - 4, 5, p ? accent() : color);
    text(x + w / 2, ky + OSK_KEY_H / 2 + 1, label, C_WHITE, BODY, 0, textdatum_t::middle_center);
    zone(x, ky, w, OSK_KEY_H, A_KEY, code);
  };
  for (int r = 0; r < 3; r++) {
    const char* s = _osk_sym ? sym[r] : abc[r];
    int x = r == 0 ? 0 : r == 1 ? 16 : 48;
    for (; *s; s++, x += 32) {
      char l[2] = { _osk_shift ? (char)toupper(*s) : *s, 0 };
      key(x, y + r * OSK_KEY_H, 32, l, l[0], C_RAISED);
    }
  }
  int ky = y + 2 * OSK_KEY_H;
  key(0, ky, 46, "Aa", 1, _osk_shift ? accent() : C_SURFACE);
  key(274, ky, 46, "Del", KB_BACKSPACE, C_SURFACE);
  ky += OSK_KEY_H;
  key(0, ky, 46, _osk_sym ? "abc" : "123", 2, C_SURFACE);
  key(48, ky, 32, ",", ',', C_RAISED);
  key(80, ky, 144, "space", ' ', C_RAISED);
  key(224, ky, 32, ".", '.', C_RAISED);
  key(258, ky, 62, _screen == Screen::CHAT || _screen == Screen::CONSOLE ? "Send" : "Done", KB_ENTER, accent());
}

// ------------------------------------------------ other screens ------------------------------------------------

void UITask::renderEdit() {
  const char *title = "Name", *hint = "How others see this node";
  if (_edit == S_BC_NICK) { title = "Nickname"; hint = "Your name in bitchat. Everybody nearby can see it"; }
  if (_edit == S_REGION) { title = "Region"; hint = "Limits floods to one region. Empty = none"; }
  if (_edit == S_SSID) { title = "WiFi network"; hint = "2.4 GHz only"; }
  if (_edit == S_PASSWORD) { title = "WiFi password"; hint = "Type the new password"; }
  if (_edit == S_CH_HASHTAG) { title = "Hashtag channel"; hint = "Open to everyone who uses the same name"; }
  if (_edit == S_CH_JOIN) { title = "Join private channel"; hint = "Name of the channel, as you want to see it"; }
  if (_edit == S_CH_KEY) { title = "Channel key"; hint = "32 characters, 0-9 and a-f"; }
  if (_edit == S_CH_CREATE) { title = "New channel"; hint = "Private: only people you share it with can read it"; }
  if (_edit == S_M_PASSWORD || _edit == S_M_VALUE) manageEditText(title, hint);
  renderHeader(title, nullptr, true);
  _g->fillSmoothRoundRect(10, 44, W - 20, 34, 8, C_SURFACE);
  _g->drawRoundRect(10, 44, W - 20, 34, 8, accent());
  const char* s = _edit_text;   // the end of a long text is what matters
  _g->setFont(BODY);
  while (_g->textWidth(s) > W - 48) s++;
  text(20, 62, s, C_WHITE, BODY);
  _g->fillRect(21 + _g->textWidth(s), 54, 2, 15, mix(accent(), C_WHITE, 90));
  text(12, 94, hint, MUTED, SMALL);
  zone(0, 40, W, 60, A_FIELD);
  if (_osk) renderKeyboard(H - OSK_H);
  else text(W / 2, 160, "Tap the box for an on-screen keyboard", MUTED, SMALL, 0, textdatum_t::middle_center);
}

void UITask::renderPick() {
  const int row_h = 40;
  int n = _pick == S_PRESET ? NUM_RADIO_PRESETS : _pick == S_TIMEOUT ? NUM_TIMEOUTS : _pick == S_TIMEZONE ? NUM_TZ : _pick == S_CHANNEL ? 3 : NUM_ACCENTS;
  clampScroll(n * row_h, H - HEADER_H);
  for (int i = _scroll / row_h; i < n; i++) {
    int y = HEADER_H + i * row_h - _scroll;
    if (y >= H) break;
    char label[32], sub[40] = "";
    bool on = false;
    int x = 16;
    if (_pick == S_PRESET) {
      const RadioPreset& p = RADIO_PRESETS[i];
      StrHelper::strncpy(label, p.name, sizeof(label));
      snprintf(sub, sizeof(sub), "%.3f SF%u BW%g", p.freq_mhz, p.sf, p.bw_khz);
      on = fabsf(p.freq_mhz - _prefs->freq) < 0.001f && p.sf == _prefs->sf && p.bw_khz == _prefs->bw && p.cr == _prefs->cr;
    } else if (_pick == S_TIMEOUT) {
      if (TIMEOUTS[i] == 0) strcpy(label, "Never");
      else snprintf(label, sizeof(label), TIMEOUTS[i] < 60 ? "%d seconds" : "%d min", TIMEOUTS[i] < 60 ? TIMEOUTS[i] : TIMEOUTS[i] / 60);
      on = _prefs->ui_auto_off_delay == TIMEOUTS[i];
    } else if (_pick == S_CHANNEL) {
      static const char* const names[] = { "Hashtag channel", "Join private channel", "Create private channel" };
      static const char* const subs[] = { "#name, open to all", "with a key", "makes a key" };
      strcpy(label, names[i]);
      strcpy(sub, subs[i]);
    } else if (_pick == S_TIMEZONE) {
      snprintf(label, sizeof(label), "UTC%+d", TZ_FIRST + i);
      on = _prefs->tz_offset == TZ_FIRST + i;
    } else {
      strcpy(label, ACCENTS[i].name);
      _g->fillSmoothCircle(26, y + row_h / 2, 11, ACCENTS[i].color);
      x = 48;
      on = _accent == i;
    }
    if (pressed(A_PICK, i)) {
      _g->fillRect(0, y, W, row_h, C_RAISED);
      if (_pick == S_ACCENT) _g->fillSmoothCircle(26, y + row_h / 2, 11, ACCENTS[i].color);
    }
    text(x, y + row_h / 2 + 1, label, on ? mix(accent(), C_WHITE, 90) : TXT, BODY);
    if (sub[0]) text(W - 34, y + row_h / 2 + 1, sub, MUTED, SMALL, 0, textdatum_t::middle_right);
    if (on) icon(W - 18, y + row_h / 2, IC_CHECK, mix(accent(), C_WHITE, 90));
    _g->drawFastHLine(x, y + row_h - 1, W - x, C_LINE);
    int zy = max(y, HEADER_H);
    zone(0, zy, W, y + row_h - zy, A_PICK, i);
  }
  scrollbar(HEADER_H, H - HEADER_H, n * row_h);
  renderHeader(_pick == S_PRESET ? "Radio preset" : _pick == S_TIMEOUT ? "Turn off after" : _pick == S_TIMEZONE ? "Time zone" : _pick == S_CHANNEL ? "Add a channel" : "Colour", nullptr, true);
}

void UITask::renderQR() {
  char hex[2 * PUB_KEY_SIZE + 1], uri[256];
  ChannelDetails ch;
  int idx = _qr_channel ? channelIdx(_sheet) : -1;
  if (_qr_channel && !(idx >= 0 && the_mesh.getChannel(idx, ch))) return;
  int key_len = _qr_channel ? 16 : PUB_KEY_SIZE;
  mesh::Utils::toHex(hex, _qr_channel ? ch.channel.secret : the_mesh.self_id.pub_key, key_len);
  hex[2 * key_len] = 0;
  int n = snprintf(uri, sizeof(uri), "meshcore://%s/add?name=", _qr_channel ? "channel" : "contact");
  for (const char* p = _qr_channel ? ch.name : _prefs->node_name; *p && n < 160; p++) {
    if (isalnum((uint8_t)*p) || strchr("-_.~", *p)) uri[n++] = *p;
    else n += snprintf(uri + n, sizeof(uri) - n, "%%%02X", (uint8_t)*p);
  }
  snprintf(uri + n, sizeof(uri) - n, _qr_channel ? "&secret=%s" : "&public_key=%s&type=1", hex);

  renderHeader(_qr_channel ? "Share channel" : "Add me", nullptr, true);
  _g->fillSmoothRoundRect(10, 38, 196, 196, 8, C_WHITE);
  _g->qrcode(uri, 17, 45, 182, 6);
  Conv me;
  me.type = ADV_TYPE_CHAT;
  plainText(me.name, sizeof(me.name), _prefs->node_name);
  if (_qr_channel) me = _sheet;
  avatar(263, 74, 22, me);
  text(263, 112, me.name, TXT, BODY, 104, textdatum_t::middle_center);
  text(263, 140, "Scan with the", MUTED, SMALL, 0, textdatum_t::middle_center);
  text(263, 154, "MeshCore app", MUTED, SMALL, 0, textdatum_t::middle_center);
  if (_qr_channel) {   // for typing it in elsewhere
    text(263, 176, "or type the key", MUTED, SMALL, 0, textdatum_t::middle_center);
    for (int i = 0; i < 4; i++) {
      char part[10];
      snprintf(part, sizeof(part), "%.4s %.4s", hex + i * 8, hex + i * 8 + 4);
      text(263, 191 + i * 13, part, TXT, SMALL, 0, textdatum_t::middle_center);
    }
  }
}

void UITask::renderInfo() {
  int y = HEADER_H - _scroll + 6;
  auto line = [&](const char* label, uint16_t color, const char* fmt, ...) {
    char v[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    text(14, y + 11, label, MUTED, BODY);
    text(W - 14, y + 11, v, color, BODY, 200, textdatum_t::middle_right);
    _g->drawFastHLine(14, y + 23, W - 28, C_LINE);
    y += 25;
  };
  uint32_t up = millis() / 1000;
  int noise = radio_driver.getNoiseFloor();
  char id[17];
  mesh::Utils::toHex(id, the_mesh.self_id.pub_key, 8);
  id[16] = 0;
  line("Firmware", TXT, "%s", _version);
  line("Built", TXT, "%s", _build_date);
  line("Node ID", TXT, "%s", id);
  line("Frequency", TXT, "%.3f MHz", _prefs->freq);
  line("Modulation", TXT, "SF%u  BW%g  CR%u", _prefs->sf, _prefs->bw, _prefs->cr);
  line("Noise floor", noise < -105 ? C_GREEN : noise < -95 ? C_AMBER : C_RED, "%d dBm", noise);
  line("Last signal", TXT, "%.0f dBm / %.1f dB", radio_driver.getLastRSSI(), radio_driver.getLastSNR());
  line("Packets received", C_GREEN, "%u", (unsigned)radio_driver.getPacketsRecv());
  line("Packets sent", C_ORANGE, "%u", (unsigned)radio_driver.getPacketsSent());
  line("Receive errors", TXT, "%u", (unsigned)radio_driver.getPacketsRecvErrors());
  line("Contacts", TXT, "%d of %d", the_mesh.getNumContacts(), MAX_CONTACTS);
  if (_batt >= 0) line("Battery", _power ? C_GREEN : TXT, _power == CoreS3Board::CHARGING ? "%d%%, charging" : _power == CoreS3Board::CHARGED ? "%d%%, full" : _power == CoreS3Board::ON_BASE_CHARGER ? "%d%%, on charger" : _power ? "%d%%, plugged in" : "%d%%", _batt); else line("Battery", MUTED, "not fitted");
  line("Running for", TXT, "%u:%02u:%02u", (unsigned)(up / 3600), (unsigned)(up / 60 % 60), (unsigned)(up % 60));
  line("Free memory", TXT, "%u KB + %u KB", (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getFreePsram() / 1024));
  int content = y + _scroll - HEADER_H + 6;
  scrollbar(HEADER_H, H - HEADER_H, content);
  clampScroll(content, H - HEADER_H);
  renderHeader("Information", nullptr, true);
}

// ------------------------------------------------ on top of the screen ------------------------------------------------

static void dim(M5Canvas* g) {
  uint16_t* p = (uint16_t*)g->getBuffer();   // byte-swapped RGB565
  for (int i = 0; i < W * H; i++) p[i] = __builtin_bswap16((__builtin_bswap16(p[i]) >> 1) & 0x7BEF);
}

void UITask::renderSheet() {
  dim(_g);
  _num_zones = 0;
  zone(0, 0, W, H, A_DISMISS);
  ContactInfo* live = _sheet.is_channel ? nullptr : the_mesh.lookupContactByPubKey(_sheet.key, sizeof(_sheet.key));
  bool can_chat = _screen != Screen::CHAT && (_sheet.is_channel || _sheet.type == ADV_TYPE_CHAT || _sheet.type == ADV_TYPE_ROOM);
  bool has_path = live && live->out_path_len != OUT_PATH_UNKNOWN;
  bool second = has_path || _sheet.is_channel;
  bool manage = !_sheet.is_channel && _sheet.type != ADV_TYPE_CHAT;
  int rows = 1 + (can_chat || second) + manage;
  int h = 74 + rows * 44, y = H - h;
  _g->fillSmoothRoundRect(0, y, W, h + 16, 14, C_SURFACE);
  zone(0, y, W, h, A_NONE);
  avatar(32, y + 34, 19, _sheet);
  text(62, y + 26, _sheet.name, C_WHITE, TITLE, W - 76);
  char sub[64], ago[24], path[24] = "path unknown";
  if (_sheet.is_channel) {
    strcpy(sub, "Channel");
  } else {
    agoText(ago, sizeof(ago), live ? live->lastmod : 0);
    int hops = has_path ? live->out_path_len & 63 : 0;
    if (has_path && hops == 0) strcpy(path, "in direct range");
    else if (has_path) snprintf(path, sizeof(path), "%d hop%s", hops, hops == 1 ? "" : "s");
    snprintf(sub, sizeof(sub), "%02X%02X%02X, heard %s, %s", _sheet.key[0], _sheet.key[1], _sheet.key[2], ago, path);
  }
  text(62, y + 47, sub, MUTED, SMALL, W - 72);

  int by = y + 68, half = (W - 30) / 2;
  if (manage) {
    button(10, by, W - 20, 36, "Manage", accent(), A_SHEET, I_MANAGE);
    by += 44;
  }
  if (can_chat || second) {
    if (can_chat) button(10, by, second ? half : W - 20, 36, "Open chat", accent(), A_SHEET, I_OPEN);
    if (second) button(can_chat ? 20 + half : 10, by, can_chat ? half : W - 20, 36, _sheet.is_channel ? "Share" : "Forget path", C_RAISED, A_SHEET,
                       _sheet.is_channel ? I_SHARE : I_RESET_PATH);
    by += 44;
  }
  button(10, by, half, 36, isFavourite(_sheet) ? "Remove favourite" : "Add favourite", mix(C_AMBER, 0, 90), A_SHEET, I_FAVOURITE);
  button(20 + half, by, half, 36, "Delete", C_RED, A_SHEET, I_DELETE);
}

void UITask::renderMessageMenu() {
  dim(_g);
  _num_zones = 0;
  zone(0, 0, W, H, A_DISMISS);
  uint8_t start[24], len[24];
  int lines = min(wrap(_picked.text, W - 36, start, len, 24), 3);
  int h = 62 + lines * LINE_H + 58, y = H - h;
  _g->fillSmoothRoundRect(0, y, W, h + 16, 14, C_SURFACE);
  zone(0, y, W, h, A_NONE);

  ContactInfo c;
  const bool bc = _screen == Screen::BC_CHAT;
  const auto* peer = bc ? _bc.mesh->find(_bc.picked) : nullptr;
  bool known = bc ? peer != nullptr : findPerson(_picked.from_name, c);
  Conv who;
  who.type = ADV_TYPE_CHAT;
  StrHelper::strncpy(who.name, _picked.from, sizeof(who.name));
  avatar(28, y + 28, 16, who);
  text(54, y + 21, _picked.from, C_WHITE, BODY, W - 66);
  char state[64];
  if (bc) bitchatState(state, sizeof(state), peer);
  else strcpy(state, known ? "In your contacts" : "No private messages until they advert");
  text(54, y + 38, state, known && (!bc || peer->near) ? C_GREEN : C_AMBER, SMALL, W - 62);
  for (int i = 0; i < lines; i++) {
    char line[UI_TEXT_LEN];
    memcpy(line, _picked.text + start[i], len[i]);
    line[len[i]] = 0;
    text(18, y + 64 + i * LINE_H, line, TXT, BODY);
  }
  int by = H - 48, half = (W - 30) / 2;
  button(10, by, known ? half : W - 20, 38, bc ? "Reply" : "Reply in channel", accent(), bc ? A_BITCHAT : A_REPLY, B_REPLY);
  if (known) button(20 + half, by, half, 38, "Private message", C_PURPLE, bc ? A_BITCHAT : A_DIRECT, B_DIRECT);
}

void UITask::renderConfirm() {
  dim(_g);
  _num_zones = 0;
  zone(0, 0, W, H, A_DISMISS);
  char q[64];
  const char *detail = "The radio is back in a few seconds", *yes = "Restart";
  if (_confirm == S_RESTART) strcpy(q, "Restart now?");
  else if (_confirm == S_FACTORY_RESET) {
    strcpy(q, "Erase everything?");
    detail = "Your identity, contacts, channels and settings";
    yes = "Erase";
  } else if (_confirm == S_M_REBOOT || _confirm == S_M_OTA || _confirm == S_M_REPEAT) {
    manageConfirmText(q, sizeof(q), detail, yes);
  } else if (_confirm == S_BC_ERASE) {
    strcpy(q, "Erase bitchat?");
    detail = "Others will not recognise you any more";
    yes = "Erase";
  } else if (_confirm == S_U_START) {
    snprintf(q, sizeof(q), "Update %s?", updateNodeName(_up.target));
    detail = DfuPackage::matchBoard(_up.board, _up.target.name) == DfuPackage::DIFFERENT ? "Wrong board? Then it needs a USB cable to recover" : "Its old firmware is erased first";
    yes = "Update";
  } else {
    snprintf(q, sizeof(q), "Delete %s?", _sheet.name);
    detail = _sheet.is_channel ? "You need its key to join again" : "It comes back with its next advert";
    yes = "Delete";
  }
  _g->fillSmoothRoundRect(20, 60, W - 40, 120, 12, C_SURFACE);
  zone(20, 60, W - 40, 120, A_NONE);
  text(W / 2, 86, q, C_WHITE, TITLE, W - 60, textdatum_t::middle_center);
  text(W / 2, 110, detail, MUTED, SMALL, W - 50, textdatum_t::middle_center);
  button(30, 130, 125, 38, "Cancel", C_RAISED, A_DISMISS);
  button(165, 130, 125, 38, yes, _confirm == S_RESTART || _confirm == S_U_START ? accent() : C_RED, A_CONFIRM);
}

void UITask::renderToast() {
  _g->fillSmoothRoundRect(6, 4, W - 12, 42, 10, _toast.color);
  _g->drawRoundRect(6, 4, W - 12, 42, 10, mix(_toast.color, C_WHITE, 100));
  text(18, 17, _toast.title, C_WHITE, BODY, W - 36);
  text(18, 34, _toast.text, mix(_toast.color, C_WHITE, 220), SMALL, W - 36);
  zone(6, 4, W - 12, 42, A_TOAST);
}
