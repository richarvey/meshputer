#include "UITask.h"
#include <MyMesh.h>   // needs -I examples/companion_radio
#include <Preferences.h>
#include <helpers/esp32/SerialBLEInterface.h>
#include <new>
#include <sodium.h>
#include "UIStyle.h"

// bitchat (https://bitchat.free): chat with phones nearby over Bluetooth. The protocol is in ../bitchat

extern MyMesh the_mesh;
extern SerialBLEInterface bluetooth_interface;

using namespace bitchat;

#define MAX_MESSAGES   200

static const PeerID EVERYONE = {{ 255, 255, 255, 255, 255, 255, 255, 255 }};

// ------------------------------------------------ identity ------------------------------------------------

void UITask::bitchatLoad() {
  Preferences p;
  if (!p.begin("bitchat", true)) return;
  _bc.background = p.getBool("bg", false);
  p.getString("nick", _bc.nick, sizeof(_bc.nick));
  p.end();
}

void UITask::bitchatSave() {
  Preferences p;
  if (!p.begin("bitchat", false)) return;
  p.putBool("bg", _bc.background);
  p.putString("nick", _bc.nick);
  p.end();
}

// Its own identity, not the one of the MeshCore node: nobody can tell that they belong together
bool UITask::bitchatBegin() {
  if (_bc.mesh == nullptr) {
    void* a = ps_malloc(sizeof(Mesh));
    void* b = ps_malloc(sizeof(BleLinks));
    _bc.msgs = (BitchatMessage*)ps_calloc(MAX_MESSAGES, sizeof(BitchatMessage));
    if (a == nullptr || b == nullptr || _bc.msgs == nullptr || sodium_init() < 0) {
      free(a); free(b); free(_bc.msgs);
      _bc.msgs = nullptr;
      return false;
    }
    _bc.links = new (b) BleLinks();
    _bc.mesh = new (a) Mesh();
  }
  uint8_t noise[32], sign[32];
  Preferences p;
  if (!p.begin("bitchat", false)) return false;
  bool ok = true;
  if (p.getBytes("noise", noise, 32) != 32 || p.getBytes("sign", sign, 32) != 32) {
    esp_fill_random(noise, 32);
    esp_fill_random(sign, 32);
    ok = p.putBytes("noise", noise, 32) == 32 && p.putBytes("sign", sign, 32) == 32;
  }
  p.end();
  if (_bc.nick[0] == 0) {
    snprintf(_bc.nick, sizeof(_bc.nick), "anon%04u", (unsigned)(esp_random() % 10000));
    bitchatSave();
  }
  if (ok) _bc.mesh->begin(*_bc.links, *this, noise, sign, _bc.nick);
  sodium_memzero(noise, 32);
  sodium_memzero(sign, 32);
  return _bc.ready = ok;
}

// a new start as somebody else
void UITask::bitchatErase() {
  if (_bc.links && _bc.links->running()) _bc.links->stop();
  Preferences p;
  if (p.begin("bitchat", false)) { p.remove("noise"); p.remove("sign"); p.remove("nick"); p.end(); }
  bitchatStopMedia();
  for (int i = 0; i < _bc.num_msgs; i++) bitchatForget(_bc.msgs[i].media);
  if (_bc.msgs) memset((void*)_bc.msgs, 0, MAX_MESSAGES * sizeof(BitchatMessage));
  _bc.num_msgs = 0;
  _bc.nick[0] = _bc.input[0] = 0;
  _bc.ready = false;
  toast(rgb(226, 60, 70), "Erased", "You are somebody else now");
  go(Screen::BITCHAT);
}

// ------------------------------------------------ running ------------------------------------------------

bool UITask::bitchatShown() const { return _screen >= Screen::BITCHAT && _screen <= Screen::BC_PERSON; }

/**
 *  There is only one Bluetooth radio, and it is lent to one of the companion app, the updater and bitchat.
 *  MeshCore itself goes on over LoRa.
 */
void UITask::bitchatLoop(uint32_t now) {
  bool updater = _up.bluetooth || (_screen == Screen::UPDATE && (_up.step == FirmwareUpdate::NODES || _up.step == FirmwareUpdate::READY));
  bool want = (_bc.background || bitchatShown() || (_screen == Screen::EDIT && _edit == S_BC_NICK)) && !updater;
  bool running = _bc.links && _bc.links->running();

  if (want && !_bc.bluetooth) {
    _bc.bluetooth = true;
    if (_bt_enabled) disableBluetooth();
    _bc.next = now + 400;    // let go of the connection first
    return;
  }
  if (_bc.bluetooth && !running && (int32_t)(now - _bc.next) >= 0) {
    if (!want) {
      _bc.bluetooth = false;
      if (_bt_enabled) enableBluetooth();
      return;
    }
    _bc.next = now + 5000;
    if (!_bc.ready && !bitchatBegin()) return;
    _bc.mesh->loop(now, bitchatTime(now));
    running = _bc.links->start(*_bc.mesh, bluetooth_interface.getServer());
    _dirty = true;
  }
  bitchatMediaLoop(now);
  if (!running) return;
  if (!want) _bc.links->stop();
  _bc.mesh->loop(now, bitchatTime(now));
  _bc.links->loop(now);
  if (!_bc.links->running()) { _bc.next = now; _dirty = true; }

  if (_screen == Screen::BC_CHAT && _display->isOn() && _modal == Modal::NONE) bitchatRead();
}

// ms, from a clock that counts seconds
uint64_t UITask::bitchatTime(uint32_t now) {
  uint32_t s = the_mesh.getRTCClock()->getCurrentTime();
  if (s != _bc.second) { _bc.second = s; _bc.second_at = now; }
  return s * 1000ULL + min<uint32_t>(now - _bc.second_at, 999);
}

int UITask::bitchatUnread(const PeerID* chat) const {
  int n = 0;
  for (int i = 0; i < _bc.num_msgs; i++) n += _bc.msgs[i].unread && (chat == nullptr || _bc.msgs[i].chat == *chat);
  return n;
}

void UITask::bitchatRead() {
  bool any = false;
  for (int i = 0; i < _bc.num_msgs; i++) if (_bc.msgs[i].chat == _bc.chat && _bc.msgs[i].unread) { _bc.msgs[i].unread = false; any = true; }
  if (any) _dirty = true;
  if (_bc.ready && !_bc.chat.broadcast()) _bc.mesh->read(_bc.chat);
}

BitchatMessage& UITask::bitchatAdd(const PeerID& chat, const char* text, uint32_t time, bool outgoing) {
  if (_bc.num_msgs == MAX_MESSAGES) {
    bitchatForget(_bc.msgs[0].media);
    memmove((void*)&_bc.msgs[0], &_bc.msgs[1], (MAX_MESSAGES - 1) * sizeof(BitchatMessage));
    _bc.num_msgs--;
  }
  int i = _bc.num_msgs++;
  for (; i > 0 && _bc.msgs[i - 1].time > time; i--) _bc.msgs[i] = _bc.msgs[i - 1];   // old ones that arrive late
  BitchatMessage& m = _bc.msgs[i];
  memset((void*)&m, 0, sizeof(m));
  m.chat = chat;
  m.time = time;
  m.outgoing = outgoing;
  StrHelper::strncpy(m.text, text, sizeof(m.text));
  _dirty = true;
  return m;
}

void UITask::onText(const PeerID& from, const char* nick, const char* text, uint64_t time, bool is_private, bool old) {
  char name[24];
  plainText(name, sizeof(name), nick);
  size_t size = strlen(text) * 2 + 8;     // some characters become longer
  auto plain = (char*)ps_malloc(size);
  if (plain == nullptr) return;
  plainText(plain, size, text);
  const PeerID& chat = is_private ? from : EVERYONE;
  uint32_t at = (old ? time : _bc.mesh->time()) / 1000;
  bool reading = _screen == Screen::BC_CHAT && _bc.chat == chat;

  // long ones as several
  int height = 0;
  for (char* p = plain; *p; ) {
    size_t n = strlen(p), max = sizeof(BitchatMessage::text) - 1;
    if (n > max) {
      n = max;
      while (n > max - 40 && p[n] != ' ') n--;
      if (p[n] != ' ') n = max;
    }
    char next = p[n];
    p[n] = 0;
    BitchatMessage& m = bitchatAdd(chat, p, at, false);
    m.from = from;
    strcpy(m.name, name);
    m.unread = !old;
    height += m.height = bitchatHeight(m);
    p[n] = next;
    p += n;
    while (*p == ' ') p++;
  }
  char me[24];
  snprintf(me, sizeof(me), "@%s", _bc.nick);
  bool mention = !is_private && strcasestr(plain, me) != nullptr;
  if (!old) bitchatNotify(chat, name, plain, is_private, mention, height);
  else if (reading && _scroll > 0) _scroll += height;
  free(plain);
}

void UITask::onDelivery(uint32_t ref, Mesh::Delivery state) {
  for (int i = _bc.num_msgs - 1; i >= 0; i--) {
    if (!_bc.msgs[i].outgoing || _bc.msgs[i].ref != ref) continue;
    _bc.msgs[i].state = state;
    break;
  }
  _dirty = true;
}

void UITask::bitchatSend(const char* text) {
  if (text[0] == 0 || !_bc.ready) return;
  bool all = _bc.chat.broadcast();
  uint32_t ref = 0;
  // delivery reports can come before this is done: first the message, then the sending
  BitchatMessage& m = bitchatAdd(_bc.chat, text, _bc.mesh->time() / 1000, true);
  m.state = Mesh::WAITING;
  if (all) {
    _bc.mesh->say(m.text);
    m.state = _bc.links->numLinks() ? Mesh::SENT : Mesh::WAITING;
  } else {
    ref = _bc.mesh->tell(_bc.chat, m.text);
    m.ref = ref;
    if (ref == 0) m.state = Mesh::FAILED;
  }
  _scroll = 0;
}

// ------------------------------------------------ navigation ------------------------------------------------

void UITask::bitchatOpen(const PeerID& chat) {
  if (updateBusy()) return;
  if (!(chat == _bc.chat)) _bc.input[0] = 0;
  _bc.chat = chat;
  if (!chat.broadcast()) {
    const Mesh::Peer* p = _bc.mesh->find(chat);
    if (p) plainText(_bc.chat_name, sizeof(_bc.chat_name), p->nick);
    else for (int i = 0; i < _bc.num_msgs; i++) if (_bc.msgs[i].from == chat) strcpy(_bc.chat_name, _bc.msgs[i].name);
  }
  go(Screen::BC_CHAT);
}

// what can be done with a message in #mesh
void UITask::bitchatMenu(int i) {
  if (i >= _bc.num_msgs || _bc.msgs[i].outgoing || !_bc.chat.broadcast()) return;
  const BitchatMessage& m = _bc.msgs[i];
  memset((void*)&_picked, 0, sizeof(_picked));
  StrHelper::strncpy(_picked.from, m.name, sizeof(_picked.from));
  StrHelper::strncpy(_picked.text, m.text, sizeof(_picked.text));
  _bc.picked = m.from;
  _modal = Modal::MESSAGE;
  _dirty = true;
}

void UITask::bitchatTap(int id) {
  if (id >= B_MESSAGE) {
    id -= B_MESSAGE;
    if (id >= _bc.num_msgs) return;
    BitchatMessage& m = _bc.msgs[id];
    if (m.media) {
      if (m.outgoing && m.state == Mesh::FAILED) bitchatSendAgain(m); else bitchatOpenMedia(m);
      return;
    }
    if (m.outgoing) {
      if (m.state != Mesh::FAILED) return;
      char again[sizeof(m.text)];
      strcpy(again, m.text);
      bitchatSend(again);
      return;
    }
    bitchatMenu(id);
    return;
  }
  switch (id) {
    case B_CAMERA:    _bc.camera_at = millis(); go(Screen::BC_CAMERA); break;
    case B_SHOOT:     bitchatShoot(); break;
    case B_AGAIN:     free(_bc.shot); _bc.shot = nullptr; _bc.camera_at = millis(); break;
    case B_SEND_SHOT: {
      uint8_t* shot = _bc.shot;
      _bc.shot = nullptr;
      go(Screen::BC_CHAT);
      if (shot) bitchatSendMedia(shot, _bc.shot_len);
      break;
    }
    case B_MIC:       bitchatRecord(); break;
    case B_STOP_MIC:  _voice.cancel(); break;
    case B_SEND_MIC:  bitchatSendVoice(); break;
    case B_SETTINGS: go(Screen::BC_SETTINGS); break;
    case B_PERSON:   _bc.person_me = false; go(Screen::BC_PERSON); break;
    case B_ME:       _bc.person_me = true; go(Screen::BC_PERSON); break;
    case B_REPLY: {
      _modal = Modal::NONE;
      char s[sizeof(_bc.input)];
      snprintf(s, sizeof(s), "@%s %s", _picked.from, _bc.input);
      strcpy(_bc.input, s);
      _scroll = 0;
      break;
    }
    case B_DIRECT:   bitchatOpen(_bc.picked); break;
    case B_NICK:
      _edit = S_BC_NICK;
      strcpy(_edit_text, _bc.nick);
      go(Screen::EDIT);
      break;
    case B_BACKGROUND:
      _bc.background = !_bc.background;
      bitchatSave();
      break;
    case B_ERASE:
      _confirm = S_BC_ERASE;
      _modal = Modal::CONFIRM;
      break;
    default:
      if (id == 0) bitchatOpen(EVERYONE);
      else if (id <= _bc.num_rows && _bc.mesh->peer(_bc.rows[id - 1])) bitchatOpen(_bc.mesh->peer(_bc.rows[id - 1])->id);
  }
}

void UITask::bitchatNick(const char* nick) {
  while (*nick == ' ') nick++;
  if (*nick == 0) return;
  StrHelper::strncpy(_bc.nick, nick, sizeof(_bc.nick));
  bitchatSave();
  if (_bc.ready) _bc.mesh->setNick(_bc.nick, millis());
  go(Screen::BC_SETTINGS);
}

void UITask::bitchatBack() {
  if (_voice.recording()) _voice.cancel();
  else if (_screen == Screen::BITCHAT) go(Screen::APPS);
  else if (_screen == Screen::BC_CAMERA) go(Screen::BC_CHAT);
  else if (_screen == Screen::BC_PHOTO) { go(Screen::BC_CHAT); _scroll = _bc.scroll; }
  else if (_screen == Screen::BC_PERSON) go(_bc.person_me ? Screen::BC_SETTINGS : Screen::BC_CHAT);
  else go(Screen::BITCHAT);
}

void UITask::bitchatKey(uint8_t key) {
  if (_screen == Screen::BC_CAMERA) {
    if (key == KB_ENTER || key == ' ') bitchatTap(_bc.shot ? B_SEND_SHOT : B_SHOOT);
    else if (key == KB_LEFT) back();
    else if (key == KB_BACKSPACE && _bc.shot) bitchatTap(B_AGAIN);
    return;
  }
  if (_screen == Screen::BC_PHOTO) { back(); return; }
  if (_voice.recording()) {
    if (key == KB_ENTER) bitchatSendVoice();
    return;
  }
  if (_screen == Screen::BC_CHAT) {
    if (key == KB_ENTER) { bitchatSend(_bc.input); _bc.input[0] = 0; }
    else if (key == KB_UP) scrollBy(48);
    else if (key == KB_DOWN) scrollBy(-48);
    else if (key == KB_LEFT) back();
    else typeKey(_bc.input, sizeof(_bc.input), key);
    return;
  }
  if (key == KB_LEFT) { back(); return; }
  if (_screen != Screen::BITCHAT) {
    if (key == KB_UP) scrollBy(-48);
    if (key == KB_DOWN) scrollBy(48);
    return;
  }
  if (key == KB_UP || key == KB_DOWN) {
    _sel = constrain(_sel + (key == KB_DOWN ? 1 : -1), 0, _bc.num_rows);
    const int visible = H - HEADER_H;
    if (_sel * ROW_H < _scroll) _scroll = _sel * ROW_H;
    if ((_sel + 1) * ROW_H > _scroll + visible) _scroll = (_sel + 1) * ROW_H - visible;
  } else if (key == KB_ENTER) {
    bitchatTap(max(_sel, 0));
  }
}

// ------------------------------------------------ drawing ------------------------------------------------

void UITask::bitchatState(char* dest, size_t size, const Mesh::Peer* p) const {
  if (p == nullptr) snprintf(dest, size, "Not here any more");
  else if (p->near && p->link >= 0) snprintf(dest, size, "Connected");
  else if (p->near) snprintf(dest, size, "Nearby, through others");
  else {
    uint32_t s = (millis() - p->seen) / 1000;
    snprintf(dest, size, s < 3600 ? "Last seen %u min ago" : "Last seen %u h ago", (unsigned)(s < 3600 ? s / 60 : s / 3600));
  }
}

void UITask::renderBitchat() {
  int near = _bc.ready ? _bc.mesh->numNear() : 0;

  // who is here first, then the last ones to have written
  struct Row { int8_t peer; bool near; uint32_t time; } rows[Mesh::MAX_PEERS];
  int n = 0;
  for (int i = 0; _bc.ready && i < Mesh::MAX_PEERS; i++) {
    const Mesh::Peer* p = _bc.mesh->peer(i);
    if (p == nullptr) continue;
    Row r = { (int8_t)i, p->near, 0 };
    for (int k = _bc.num_msgs - 1; k >= 0 && !r.time; k--) if (_bc.msgs[k].chat == p->id) r.time = _bc.msgs[k].time;
    if (!r.near && !r.time && millis() - p->seen > 3600000) continue;
    int at = n++;
    for (; at > 0 && (r.near > rows[at - 1].near || (r.near == rows[at - 1].near && r.time > rows[at - 1].time)); at--) rows[at] = rows[at - 1];
    rows[at] = r;
  }
  _bc.num_rows = n;
  for (int i = 0; i < n; i++) _bc.rows[i] = rows[i].peer;

  const int top = HEADER_H;
  clampScroll((n + 1) * ROW_H + (near ? 0 : 90), H - top);
  _g->setClipRect(0, top, W, H - top);
  for (int i = _scroll / ROW_H; i <= n; i++) {
    int y = top + i * ROW_H - _scroll;
    if (y >= H) break;
    const Mesh::Peer* p = i ? _bc.mesh->peer(_bc.rows[i - 1]) : nullptr;
    const PeerID& chat = p ? p->id : EVERYONE;
    if (pressed(A_BITCHAT, i)) _g->fillRect(0, y, W, ROW_H, C_RAISED);
    else if (i == _sel) {
      _g->fillRect(0, y, W, ROW_H, C_SURFACE);
      _g->fillRect(0, y + 4, 3, ROW_H - 8, accent());
    }
    Conv c;
    c.is_channel = p == nullptr;
    c.type = ADV_TYPE_CHAT;
    if (p) plainText(c.name, sizeof(c.name), p->nick); else strcpy(c.name, "mesh");
    avatar(26, y + ROW_H / 2, 16, c);
    if (p) {
      _g->fillSmoothCircle(38, y + ROW_H / 2 + 12, 6, BG);
      _g->fillSmoothCircle(38, y + ROW_H / 2 + 12, 4, !p->near ? MUTED : p->link >= 0 ? C_GREEN : C_AMBER);
    }

    const BitchatMessage* m = nullptr;
    for (int k = _bc.num_msgs - 1; k >= 0 && m == nullptr; k--) if (_bc.msgs[k].chat == chat) m = &_bc.msgs[k];
    char right[20] = "", sub[200];
    if (m) {
      timeText(right, sizeof(right), m->time);
      snprintf(sub, sizeof(sub), "%s%s%.160s", m->outgoing ? "You: " : p ? "" : m->name, m->outgoing || p ? "" : ": ", m->text);
    } else if (p) {
      bitchatState(sub, sizeof(sub), p);
    } else {
      strcpy(sub, "Everybody nearby");
    }
    int unread = bitchatUnread(&chat);
    text(W - 12, y + 15, right, unread ? mix(accent(), C_WHITE, 90) : MUTED, SMALL, 0, textdatum_t::middle_right);
    text(52, y + 15, p ? c.name : "#mesh", p && !p->near ? MUTED : TXT, BODY, W - 72 - (right[0] ? _g->textWidth(right) + 8 : 0));
    text(52, y + 32, sub, unread ? TXT : MUTED, SMALL, W - 64 - (unread ? 28 : 0));
    if (unread) {
      char s[8];
      snprintf(s, sizeof(s), unread > 99 ? "99+" : "%d", unread);
      _g->fillSmoothRoundRect(W - 34, y + 24, 24, 16, 8, accent());
      text(W - 21, y + 32, s, C_WHITE, SMALL, 0, textdatum_t::middle_center);
    }
    _g->drawFastHLine(52, y + ROW_H - 1, W - 52, C_LINE);
    int zy = max(y, top);
    zone(0, zy, W, min(y + ROW_H, H) - zy, A_BITCHAT, i);
  }
  if (near == 0) {
    int y = top + (n + 1) * ROW_H - _scroll + 22;
    text(W / 2, y + 8, _bc.ready ? "Looking for people nearby..." : "Starting...", TXT, BODY, 0, textdatum_t::middle_center);
    text(W / 2, y + 30, "Open bitchat on a phone within Bluetooth range.", MUTED, SMALL, 0, textdatum_t::middle_center);
    text(W / 2, y + 45, "It connects by itself.", MUTED, SMALL, 0, textdatum_t::middle_center);
  }
  scrollbar(top, H - top, (n + 1) * ROW_H + (near ? 0 : 90));
  _g->clearClipRect();

  char sub[64];
  if (near) snprintf(sub, sizeof(sub), near == 1 ? "%s, 1 person nearby" : "%s, %d people nearby", _bc.nick, near);
  else snprintf(sub, sizeof(sub), "%s, nobody nearby", _bc.nick[0] ? _bc.nick : "You");
  renderHeader("bitchat", sub, true);
}

void UITask::renderBitchatChat() {
  const bool all = _bc.chat.broadcast();
  int bottom = (_osk ? H - OSK_H : H) - inputBarHeight(_bc.input), visible = bottom - HEADER_H, content = 6;
  for (int i = 0; i < _bc.num_msgs; i++) {
    BitchatMessage& m = _bc.msgs[i];
    if (!(m.chat == _bc.chat)) continue;
    if (m.height == 0) m.height = bitchatHeight(m);
    content += m.height;
  }
  clampScroll(content, visible);
  _g->setClipRect(0, HEADER_H, W, visible);
  int y = bottom + _scroll;
  for (int i = _bc.num_msgs - 1; i >= 0 && y > HEADER_H; i--) {
    const BitchatMessage& m = _bc.msgs[i];
    if (!(m.chat == _bc.chat)) continue;
    y -= m.height;
    if (y >= bottom) continue;
    if (pressed(A_BITCHAT, B_MESSAGE + i)) _g->fillRect(0, y - 3, W, m.height, C_RAISED);
    static const char* const states[] = { "waiting", "sent", "delivered", "read", "not sent, tap to try again" };
    char foot[48];
    timeText(foot, sizeof(foot), m.time);
    if (m.outgoing) snprintf(foot + strlen(foot), sizeof(foot) - strlen(foot), "  %s", all && m.state == Mesh::WAITING ? "nobody in range yet" : states[m.state]);
    int percent = m.media && m.outgoing && m.ref ? _bc.mesh->progress(m.ref) : -1;
    if (percent >= 0) { timeText(foot, sizeof(foot), m.time); snprintf(foot + strlen(foot), sizeof(foot) - strlen(foot), "  sending %d%%", percent); }
    if (m.media) renderMedia(m, foot, y);
    else renderBubble(m.name, m.text, foot, m.outgoing, m.state == Mesh::FAILED, m.state == Mesh::DELIVERED || m.state == Mesh::READ, m.height, y);
    if (m.media || (m.outgoing ? m.state == Mesh::FAILED : all)) {
      int zy = max(y, HEADER_H + 4);
      zone(0, zy, W, min(y + m.height, bottom) - zy, A_BITCHAT, B_MESSAGE + i);
    }
  }
  if (content == 6) {
    text(W / 2, HEADER_H + visible / 2 - 8, "No messages yet", MUTED, BODY, 0, textdatum_t::middle_center);
    text(W / 2, HEADER_H + visible / 2 + 14, all ? "Everybody nearby can read what you write here" : "Only the two of you can read what is written here", MUTED, SMALL, 0, textdatum_t::middle_center);
  }
  scrollbar(HEADER_H, visible, content);
  _g->clearClipRect();

  char sub[64];
  if (all) {
    int n = _bc.ready ? _bc.mesh->numNear() : 0;
    snprintf(sub, sizeof(sub), n == 1 ? "1 person nearby" : "%d people nearby", n);
  } else {
    const Mesh::Peer* p = _bc.ready ? _bc.mesh->find(_bc.chat) : nullptr;
    bitchatState(sub, sizeof(sub), p);
    if (p && p->secure()) strcat(sub, ", encrypted");
  }
  renderHeader(all ? "#mesh" : _bc.chat_name, sub, true);
  if (_voice.recording()) renderRecording(H);
  else renderInputBar(_bc.input, sizeof(_bc.input) - 1, true);
}

void UITask::renderBitchatSettings() {
  int y = HEADER_H - _scroll;
  clampScroll(4 * SETTING_H + 78, H - HEADER_H);
  _g->setClipRect(0, HEADER_H, W, H - HEADER_H);
  auto row = [&](int id, uint16_t color, const char* label, const char* value, int on) {
    _g->fillRect(0, y, W, SETTING_H, pressed(A_BITCHAT, id) ? C_RAISED : C_SURFACE);
    _g->drawFastHLine(44, y + SETTING_H - 1, W - 44, C_LINE);
    _g->fillSmoothRoundRect(12, y + 10, 22, 22, 6, color);
    char initial[2] = { label[0], 0 };
    text(24, y + 22, initial, C_WHITE, BODY, 0, textdatum_t::middle_center);
    text(44, y + 21, label, TXT, BODY);
    if (on >= 0) toggle(W - 50, y + 21, on);
    else text(W - 12, y + 21, value, MUTED, BODY, 150, textdatum_t::middle_right);
    int zy = max(y, HEADER_H);
    zone(0, zy, W, y + SETTING_H - zy, A_BITCHAT, id);
    y += SETTING_H;
  };
  row(B_NICK, C_BLUE, "Nickname", _bc.nick, -1);
  row(B_ME, C_PURPLE, "My fingerprint", "", -1);
  row(B_BACKGROUND, C_GREEN, "Keep running", "", _bc.background);
  text(44, y + 14, "Also when another app is open. The MeshCore", MUTED, SMALL);
  text(44, y + 28, "phone app can not use Bluetooth then.", MUTED, SMALL);
  y += 42;
  row(B_ERASE, C_RED, "Erase everything", "", -1);
  text(44, y + 14, "Identity, name and messages of bitchat", MUTED, SMALL);
  _g->clearClipRect();
  renderHeader("bitchat settings", nullptr, true);
}

void UITask::renderBitchatPerson() {
  const Mesh::Peer* p = _bc.ready && !_bc.person_me ? _bc.mesh->find(_bc.chat) : nullptr;
  const uint8_t* key = !_bc.ready ? nullptr : _bc.person_me ? _bc.mesh->noiseKey() : p ? p->noise_key : nullptr;
  char state[64];
  bitchatState(state, sizeof(state), p);
  text(14, 50, _bc.person_me ? "Your fingerprint" : state, TXT, BODY);
  if (key) {
    uint8_t h[32];
    crypto_hash_sha256(h, key, 32);
    _g->fillSmoothRoundRect(10, 66, W - 20, 98, 10, C_SURFACE);
    for (int l = 0; l < 4; l++) {
      char s[24];
      const uint8_t* b = h + l * 8;
      snprintf(s, sizeof(s), "%02X%02X %02X%02X %02X%02X %02X%02X", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
      text(W / 2, 80 + l * 23, s, C_WHITE, TITLE, 0, textdatum_t::middle_center);
    }
  }
  text(14, 184, _bc.person_me ? "Others see this number for you in their bitchat." : "This number is on their own device as well.", MUTED, SMALL);
  text(14, 200, _bc.person_me ? "If it is the same, they are really talking to you." : "If it is the same there, it is really them.", MUTED, SMALL);
  renderHeader(_bc.person_me ? _bc.nick : _bc.chat_name, nullptr, true);
}
