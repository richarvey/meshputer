#include "UITask.h"
#include <MyMesh.h>   // needs -I examples/companion_radio
#include "target.h"
#include <Preferences.h>
#include <algorithm>
#include "../../m5stack_cardputer/ui-keyboard/RadioPresets.h"
#ifdef UI_REMOTE
  #include "UIRemote.h"
#endif

extern MyMesh the_mesh;

#define FRAME_MILLIS     30
#define DRAG_START       10     // pixels
#define HOLD_MILLIS      550

#define HOME_BODY_TOP    32

const AccentColor ACCENTS[] = {
  {"Blue", rgb(40, 120, 255)}, {"Teal", rgb(0, 168, 150)}, {"Green", rgb(40, 170, 80)}, {"Orange", rgb(240, 120, 20)},
  {"Red", rgb(226, 60, 70)}, {"Pink", rgb(232, 70, 150)}, {"Purple", rgb(140, 90, 240)}
};
const int NUM_ACCENTS = sizeof(ACCENTS) / sizeof(ACCENTS[0]);
const uint16_t TIMEOUTS[] = { 30, 60, 120, 300, 900, 0 };
const int NUM_TIMEOUTS = sizeof(TIMEOUTS) / sizeof(TIMEOUTS[0]);

void UITask::begin(DisplayDriver* disp, SensorManager* sensors, NodePrefs* prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date) {
  _prefs = prefs;
  _interfaceManager = serial;
  _ble_pin = ble_pin;
  _version = ver;
  _build_date = build_date;
  _msgs = (ChatMessage*)ps_calloc(UI_MAX_MESSAGES, sizeof(ChatMessage));
  _list = (ListEntry*)ps_calloc(MAX_CONTACTS + MAX_GROUP_CHANNELS, sizeof(ListEntry));
  _log = (LogLine*)ps_calloc(UI_MAX_LOG, sizeof(LogLine));
  loadSettings();
  bitchatLoad();
  if (!_bt_enabled) disableBluetooth();
  if (disp == nullptr || _msgs == nullptr || _list == nullptr || _log == nullptr) return;   // carry on without a UI

  _display = &display;
  _g = &display.canvas();
  _g->setFont(&fonts::DejaVu12);
  for (int i = 0; i < 95; i++) {
    char s[2] = { (char)(' ' + i), 0 };
    _char_w[i] = _g->textWidth(s);
  }
  display.setBrightness(_brightness);
  _last_active = millis();
}

void UITask::loadSettings() {
  Preferences p;
  if (!p.begin("ui_touch", true)) return;   // first start
  _brightness = max<uint8_t>(p.getUChar("bright", _brightness), 10);
  _accent = p.getUChar("accent", 0) % NUM_ACCENTS;
  _bt_enabled = p.getBool("bt_on", true);
  _fav_channels = p.getUInt("fav_ch", 0);
  _snd_dm = p.getBool("snd_dm", false);
  _snd_channel = p.getBool("snd_ch", false);
  _snd_mention = p.getBool("snd_men", false);
  _volume = constrain(p.getUChar("snd_vol", 5), 1, 10);
  _led_dm = p.getBool("led_dm", true);
  p.end();
}

void UITask::saveSettings() {
  Preferences p;
  if (!p.begin("ui_touch", false)) return;
  p.putUChar("bright", _brightness);
  p.putUChar("accent", _accent);
  p.putBool("bt_on", _bt_enabled);
  p.putUInt("fav_ch", _fav_channels);
  p.putBool("snd_dm", _snd_dm);
  p.putBool("snd_ch", _snd_channel);
  p.putBool("snd_men", _snd_mention);
  p.putUChar("snd_vol", _volume);
  p.putBool("led_dm", _led_dm);
  p.end();
}

// ------------------------------------------------ main loop ------------------------------------------------

bool UITask::wake() {
  _last_active = millis();
  _dirty = true;
  if (_display->isOn()) return false;
  _display->turnOn();
  return true;
}

void UITask::loop() {
  M5.update();
  if (_display == nullptr) return;

#ifdef UI_REMOTE
  UIRemote::loop(*this);
  if (!UIRemote::touching())
#endif
  {
    auto t = M5.Touch.getDetail();
    handleTouch(t.isPressed(), t.x, t.y);
  }

  uint8_t key = _keyboard.read();
  if (key != KB_NONE) _leds.stop();
  if (key != KB_NONE && !wake()) handleKey(key);   // the key press that wakes the screen does nothing else

  _leds.loop();

  // only now: input handling above stores millis(), and 'now' must not be older than those
  uint32_t now = millis();

  // keep scrolling after a flick
  if (_fling != 0) {
    int dy = (int)(_fling * (now - _fling_at));
    if (dy != 0) {
      int before = _scroll;
      scrollBy(dy);
      _fling_at = now;
      _fling *= 0.90f;
      if (_scroll == before || fabsf(_fling) < 0.04f) _fling = 0;
    } else if (now - _fling_at > 60) {
      _fling = 0;
    }
  }

  // radio activity lights
  if (radio_driver.getPacketsRecv() != _last_recv) { _last_recv = radio_driver.getPacketsRecv(); _rx_flash = now + 400; _dirty = true; }
  if (radio_driver.getPacketsSent() != _last_sent) { _last_sent = radio_driver.getPacketsSent(); _tx_flash = now + 400; _dirty = true; }
  if (_rx_flash && now > _rx_flash) { _rx_flash = 0; _dirty = true; }
  if (_tx_flash && now > _tx_flash) { _tx_flash = 0; _dirty = true; }

  if (_toast.until && now > _toast.until) { _toast.until = 0; _dirty = true; }

  manageLoop(now);
  updateLoop(now);
  bitchatLoop(now);

  if ((int32_t)(now - _next_power) >= 0) {   // often: plugging in should show at once
    _next_power = now + 1000;
    uint8_t power = board.getPowerState();
    if (power != _power) { _power = power; _next_status = now; }
  }

  if ((int32_t)(now - _next_status) >= 0) {   // clock, battery, connection state, "heard ... ago"
    _next_status = now + (_screen == Screen::INFO ? 1000 : 5000);
    int mv = getBattMilliVolts();
    _batt = mv == 0 ? -1 : constrain((mv - 3300) * 100 / (4150 - 3300), 0, 100);
    if (_batt >= 0 && _power == CoreS3Board::CHARGED) _batt = 100;   // it settles a little below the charging voltage
    _list_dirty = _dirty = true;
  }

  if (_display->isOn()) {
    uint32_t timeout = _prefs->ui_auto_off_delay * 1000UL;
    // signed: a message that has just arrived sets _last_active to a time after 'now'
    if (timeout && (int32_t)(now - _last_active) > (int32_t)timeout && !_touch.down) {
      _display->turnOff();
    } else if (_dirty && (int32_t)(now - _next_frame) >= 0) {
      _dirty = false;
      render();
      _next_frame = millis() + FRAME_MILLIS;
    }
  }
}

// ------------------------------------------------ navigation ------------------------------------------------

void UITask::go(Screen s) {
  if (updateBusy()) return;   // the update stays in view until it is finished
  if (_screen == Screen::HOME && s != Screen::HOME) _home_scroll = _scroll;
  if (_screen == Screen::MANAGE) _manage_scroll = _scroll;
  _scroll = s == Screen::HOME ? _home_scroll : s == Screen::MANAGE ? _manage_scroll : 0;
  _screen = s;
  _modal = Modal::NONE;
  _osk = _osk_shift = _osk_sym = false;
  _fling = 0;
  _max_scroll = INT16_MAX;   // until the next frame has measured it
  _list_dirty = _dirty = true;
}

void UITask::setTab(Tab t) {
  if (updateBusy()) return;
  if (t != _tab) _filter[0] = 0;
  _tab = t;
  _home_scroll = 0;
  _sel = -1;
  _screen = Screen::HOME;
  go(Screen::HOME);
}

void UITask::back() {
  if (_modal != Modal::NONE) _modal = Modal::NONE;
  else if (_osk) _osk = false;
  else if (_screen == Screen::CHAT && _reply_to[0] && !_input[0]) _reply_to[0] = 0;
  else if (_screen == Screen::CONSOLE || (_screen == Screen::EDIT && (_edit == S_M_PASSWORD || _edit == S_M_VALUE))) go(Screen::MANAGE);
  else if (_screen == Screen::UPDATE) updateBack();
  else if (_screen == Screen::APPS) { }
  else if (bitchatShown()) bitchatBack();
  else if (_screen == Screen::EDIT && _edit == S_BC_NICK) go(Screen::BC_SETTINGS);
  else if (_screen != Screen::HOME) go(Screen::HOME);
  else if (_filter[0]) { _filter[0] = 0; _list_dirty = true; }
  else if (_tab != Tab::CHATS) setTab(Tab::CHATS);
  else go(Screen::APPS);
  _dirty = true;
}

void UITask::openChat(const Conv& c) {
  if (updateBusy()) return;
  if (!(c == _chat)) _input[0] = _reply_to[0] = 0;
  _chat = c;
  markRead(c);
  go(Screen::CHAT);
}

void UITask::openSheet(const Conv& c) {
  _sheet = c;
  _modal = Modal::SHEET;
  _dirty = true;
}

// ------------------------------------------------ touch ------------------------------------------------

void UITask::handleTouch(bool down, int x, int y) {
  uint32_t now = millis();
  auto& t = _touch;

  if (down && !t.down) {
    t = {};
    t.down = true;
    t.ignore = wake();
    _leds.stop();   // the message light has been noticed
    t.x0 = t.x = x;
    t.y0 = t.y = y;
    t.t0 = t.moved = now;
    _fling = 0;
    if (t.ignore) return;
    for (int i = _num_zones - 1; i >= 0; i--) {   // last drawn = on top
      const Zone& z = _zones[i];
      if (x >= z.x && x < z.x + z.w && y >= z.y && y < z.y + z.h) { t.zone = z; break; }
    }
  } else if (down) {
    _last_active = now;
    if (t.ignore) return;
    int dx = x - t.x0, dy = y - t.y0;
    if (!t.drag && !t.held && max(abs(dx), abs(dy)) > DRAG_START) {
      t.drag = true;
      t.vertical = abs(dy) >= abs(dx);
      _dirty = true;
    }
    bool slide = t.zone.act == A_SLIDER && t.drag && !t.vertical;   // a vertical drag scrolls the page as usual
    if (slide) {
      if (x != t.x) setSlider(t.zone, x);
    } else if (t.drag && t.vertical && _modal == Modal::NONE) {
      if (y != t.y) {
        int step = _screen == Screen::CHAT || _screen == Screen::CONSOLE || _screen == Screen::BC_CHAT ? y - t.y : t.y - y;
        scrollBy(step);
        t.speed = 0.5f * t.speed + 0.5f * step / max<uint32_t>(now - t.moved, 1);
        t.moved = now;
      }
    } else if (!t.drag && !t.held && now - t.t0 > HOLD_MILLIS) {
      t.held = true;
      t.moved = now;
      onHold(t.zone);
    } else if (t.held && t.zone.act == A_KEY && t.zone.arg == KB_BACKSPACE && now - t.moved > 80) {
      t.moved = now;
      handleKey(KB_BACKSPACE);
    }
    t.x = x;
    t.y = y;

  } else if (t.down) {
    t.down = false;
    _dirty = true;
    if (t.ignore) return;
    if (t.zone.act == A_SLIDER && !(t.drag && t.vertical)) {
      setSlider(t.zone, t.x);
      saveSettings();
      if (t.zone.arg == S_TX_POWER) {
        radio_driver.setTxPower(_prefs->tx_power_dbm);
        the_mesh.savePrefs();
      } else if (t.zone.arg == S_VOLUME) {
        beep(0);
      }
    } else if (!t.drag && !t.held) {
      if (t.zone.act != A_NONE) onTap(t.zone);
    } else if (t.drag && !t.vertical && abs(t.x - t.x0) > 60) {
      onSwipe(t.x - t.x0);
    } else if (t.drag && t.vertical && now - t.moved < 60 && _modal == Modal::NONE) {
      _fling = constrain(t.speed, -2.5f, 2.5f);
      _fling_at = now;
    }
  }
}

void UITask::scrollBy(int dy) {
  _scroll = constrain(_scroll + dy, 0, _max_scroll);
  _dirty = true;
}

void UITask::setSlider(const Zone& z, int x) {
  float v = constrain((x - z.x - 10) / (float)(z.w - 20), 0.0f, 1.0f);
  switch (z.arg) {
    case S_BRIGHTNESS: _brightness = 10 + (int)(v * 245); _display->setBrightness(_brightness); break;
    case S_VOLUME:     _volume = 1 + (int)(v * 9 + 0.5f); break;
    case S_TX_POWER:   _prefs->tx_power_dbm = (int)(v * MAX_LORA_TX_POWER + 0.5f); break;
  }
  _dirty = true;
}

void UITask::onSwipe(int dx) {
  if (_modal != Modal::NONE) return;
  if (_screen != Screen::HOME) {
    if (dx > 0) back();
    return;
  }
  int t = (int)_tab + (dx < 0 ? 1 : -1);
  if (t < 0) go(Screen::APPS);
  else if (t <= (int)Tab::SETTINGS) setTab((Tab)t);
}

void UITask::onHold(const Zone& z) {
  if (z.act == A_ROW && z.arg < _num_list) openSheet(_list[z.arg].conv);
  if (z.act == A_BITCHAT && z.arg >= B_MESSAGE && _screen == Screen::BC_CHAT) bitchatMenu(z.arg - B_MESSAGE);
}

void UITask::onTap(const Zone& z) {
  _dirty = true;
  switch (z.act) {
    case A_TAB:     setTab((Tab)z.arg); break;
    case A_BACK:    _osk = false; back(); break;
    case A_SEND:    if (_screen == Screen::CONSOLE || _screen == Screen::BC_CHAT) handleKey(KB_ENTER); else sendMessage(); break;
    case A_FIELD:   _osk = !_osk; break;
    case A_SEARCH:  if (_osk || _filter[0]) { _osk = false; _filter[0] = 0; _list_dirty = true; } else _osk = true; break;
    case A_MORE:    openSheet(_chat); break;
    case A_ADD_CHANNEL: onSetting(S_CHANNEL); break;
    case A_MESSAGE:
      if (z.arg < _num_msgs && _msgs[z.arg].from[0]) { _picked = _msgs[z.arg]; _modal = Modal::MESSAGE; }
      break;
    case A_REPLY:
      _modal = Modal::NONE;
      StrHelper::strncpy(_reply_to, _picked.from_name, sizeof(_reply_to));
      if (strlen(_input) > inputLimit()) _input[inputLimit()] = 0;
      _scroll = 0;
      break;
    case A_CANCEL_REPLY: _reply_to[0] = 0; break;
    case A_DIRECT: {
      ContactInfo c;
      _modal = Modal::NONE;
      if (findPerson(_picked.from_name, c)) openChat(convOf(c));
      break;
    }
    case A_SETTING: onSetting(z.arg); break;
    case A_MANAGE:  manageTap(z.arg); break;
    case A_APPS:    _osk = false; go(Screen::APPS); break;
    case A_APP:     openApp(z.arg); break;
    case A_UPDATE:  updateTap(z.arg); break;
    case A_BITCHAT: bitchatTap(z.arg); break;
    case A_PICK:    onPick(z.arg); break;
    case A_SHEET:   onSheet(z.arg); break;
    case A_SAVE:    saveEdit(); break;
    case A_DISMISS: _modal = Modal::NONE; break;
    case A_CONFIRM: onConfirm(); break;
    case A_TOAST:
      _toast.until = 0;
      if (_toast.has_conv) openChat(_toast.conv);
      else if (_toast.bitchat) bitchatOpen(_toast.peer);
      break;
    case A_ROW:
      if (z.arg < _num_list) {
        const Conv c = _list[z.arg].conv;
        if (_tab == Tab::NODES) openSheet(c); else openChat(c);
      }
      break;
    case A_KEY:
      if (z.arg == 1) _osk_shift = !_osk_shift;
      else if (z.arg == 2) { _osk_sym = !_osk_sym; _osk_shift = false; }
      else { handleKey(z.arg); _osk_shift = false; }
      break;
  }
}

// ------------------------------------------------ keyboard ------------------------------------------------

size_t UITask::inputLimit() const {
  size_t n = MAX_TEXT_LEN;
  if (_chat.is_channel) n -= strlen(_prefs->node_name) + 2;   // "<name>: " is sent along
  if (_reply_to[0]) n -= strlen(_reply_to) + 4;               // and "@[<name>] "
  return n;
}

void UITask::typeKey(char* buf, size_t size, uint8_t key) {
  size_t n = strlen(buf);
  if (key == KB_BACKSPACE) { if (n) buf[n - 1] = 0; }
  else if (key == KB_DELETE) buf[0] = 0;
  else if (key >= ' ' && key < 0x7F && n + 1 < size) { buf[n] = key; buf[n + 1] = 0; }
  _dirty = true;
}

void UITask::handleKey(uint8_t key) {
  _dirty = true;
  if (key == KB_ESC) { back(); return; }
  if (_modal != Modal::NONE) {
    if (_modal == Modal::CONFIRM && key == KB_ENTER) onConfirm();
    return;
  }

  switch (_screen) {
    case Screen::CHAT:
      if (key == KB_ENTER) sendMessage();
      else if (key == KB_UP) scrollBy(48);
      else if (key == KB_DOWN) scrollBy(-48);
      else if (key == KB_LEFT) back();
      else typeKey(_input, inputLimit() + 1, key);
      return;

    case Screen::CONSOLE:
      if (key == KB_ENTER) { if (_command[0] && manageSend(_command)) _command[0] = 0; _scroll = 0; }
      else if (key == KB_UP) scrollBy(48);
      else if (key == KB_DOWN) scrollBy(-48);
      else if (key == KB_LEFT) back();
      else typeKey(_command, sizeof(_command), key);
      return;

    case Screen::APPS:
      if (key == KB_LEFT || key == KB_UP) _app = max(_app - 1, 0);
      else if (key == KB_RIGHT || key == KB_DOWN) _app = min(_app + 1, 2);
      else if (key == KB_TAB) _app = (_app + 1) % 3;
      else if (key == KB_ENTER) openApp(_app);
      return;

    case Screen::UPDATE: updateKey(key); return;
    case Screen::BITCHAT: case Screen::BC_CHAT: case Screen::BC_SETTINGS: case Screen::BC_PERSON:
    case Screen::BC_CAMERA: case Screen::BC_PHOTO: bitchatKey(key); return;

    case Screen::MANAGE:
      if (key == KB_LEFT) { back(); return; }
      if (key == KB_ENTER && !_mg.in) { onSetting(S_M_PASSWORD); return; }
      break;

    case Screen::EDIT: {
      size_t size = _edit == S_BC_NICK ? sizeof(_bc.nick) : _edit == S_M_PASSWORD || _edit == S_M_VALUE ? manageEditSize() : _edit == S_PASSWORD ? sizeof(_prefs->wifi_pwd) : _edit == S_SSID ? sizeof(_prefs->wifi_ssid)
                  : _edit == S_REGION ? sizeof(_prefs->default_scope_name) : _edit == S_CH_KEY ? 33
                  : _edit == S_CH_HASHTAG || _edit == S_CH_JOIN || _edit == S_CH_CREATE ? sizeof(_channel_name) : sizeof(_prefs->node_name);
      if (key == KB_ENTER) saveEdit();
      else typeKey(_edit_text, min(size, sizeof(_edit_text)), key);
      return;
    }

    case Screen::HOME:
      if (key == KB_TAB || key == KB_RIGHT) { setTab((Tab)(((int)_tab + 1) % 4)); return; }
      if (key == KB_LEFT) { setTab((Tab)(((int)_tab + 3) % 4)); return; }
      if (_tab == Tab::SETTINGS) break;
      if (key == KB_UP || key == KB_DOWN) {
        _sel = constrain(_sel + (key == KB_DOWN ? 1 : -1), 0, max(_num_list - 1, 0));
        const int row = 46, visible = 164;
        if (_sel * row < _scroll) _scroll = _sel * row;
        if ((_sel + 1) * row > _scroll + visible) _scroll = (_sel + 1) * row - visible;
      } else if (key == KB_ENTER) {
        if (_num_list) onTap({0, 0, 0, 0, A_ROW, (int16_t)max(_sel, 0)});
      } else {   // typing searches the list
        typeKey(_filter, sizeof(_filter), key);
        _scroll = 0;
        _sel = -1;
        _list_dirty = true;
      }
      return;

    default:
      if (key == KB_LEFT || key == KB_ENTER) { back(); return; }
      break;
  }
  if (key == KB_UP) scrollBy(-48);
  if (key == KB_DOWN) scrollBy(48);
}

// ------------------------------------------------ settings ------------------------------------------------

void UITask::onSetting(int id) {
  bool flood = false;
  switch (id) {
    case S_ADVERT_FLOOD: flood = true;   // fall through
    case S_ADVERT:
      if (the_mesh.sendSelfAdvert(flood)) toast(rgb(40, 170, 80), "Advert sent", flood ? "To the whole mesh" : "To nodes in direct range");
      else toast(rgb(226, 60, 70), "Not sent", "Radio queue is full, try again");
      break;

    case S_NAME: case S_REGION: case S_SSID: case S_PASSWORD:
      _edit = id;
      StrHelper::strncpy(_edit_text, id == S_NAME ? _prefs->node_name : id == S_REGION ? _prefs->default_scope_name
                                   : id == S_SSID ? _prefs->wifi_ssid : "", sizeof(_edit_text));
      go(Screen::EDIT);
      break;

    case S_M_PASSWORD: case S_CH_HASHTAG: case S_CH_JOIN: case S_CH_KEY: case S_CH_CREATE:
      _edit = id;
      strcpy(_edit_text, id == S_CH_HASHTAG ? "#" : "");
      go(Screen::EDIT);
      break;

    case S_PRESET: case S_TIMEOUT: case S_TIMEZONE: case S_ACCENT: case S_CHANNEL:
      _pick = id;
      go(Screen::PICK);
      if (id == S_TIMEZONE) _scroll = max(0, ((int)_prefs->tz_offset - TZ_FIRST - 2) * 40);
      break;

    case S_QR:   _qr_channel = false; go(Screen::QR); break;
    case S_INFO: go(Screen::INFO); break;

    case S_BLUETOOTH:
      _bt_enabled = !_bt_enabled;
      if (_bc.bluetooth) { }   // bitchat has it, and gives it back
      else if (_bt_enabled) enableBluetooth(); else disableBluetooth();
      saveSettings();
      break;
    case S_WIFI:
      _prefs->wifi_enabled = !_prefs->wifi_enabled;
      _wifi_dirty = true;
      the_mesh.savePrefs();
      break;
    case S_SND_DM:      _snd_dm = !_snd_dm;           saveSettings(); if (_snd_dm) beep(0); break;
    case S_SND_CHANNEL: _snd_channel = !_snd_channel; saveSettings(); if (_snd_channel) beep(1); break;
    case S_SND_MENTION: _snd_mention = !_snd_mention; saveSettings(); if (_snd_mention) beep(2); break;

    case S_LEDS:
      _led_dm = !_led_dm;
      saveSettings();
      if (_led_dm) _leds.pulse(MESSAGE_LIGHT, 4000);   // show what it looks like
      break;

    case S_RESTART: case S_FACTORY_RESET: case S_M_REBOOT: case S_M_OTA: case S_M_REPEAT: case S_U_START:
      _confirm = id;
      _modal = Modal::CONFIRM;
      break;
  }
}

void UITask::onPick(int i) {
  if (_pick == S_CHANNEL) {
    onSetting(i == 0 ? S_CH_HASHTAG : i == 1 ? S_CH_JOIN : S_CH_CREATE);
    return;
  }
  if (_pick == S_PRESET && i < NUM_RADIO_PRESETS) {
    const RadioPreset& p = RADIO_PRESETS[i];
    _prefs->freq = p.freq_mhz;
    _prefs->sf = p.sf;
    _prefs->bw = p.bw_khz;
    _prefs->cr = p.cr;
    if (p.path_hash_size > 0) _prefs->path_hash_mode = p.path_hash_size - 1;   // mesh-wide path hash size
    radio_driver.setParams(_prefs->freq, _prefs->bw, _prefs->sf, _prefs->cr);
    toast(accent(), "Radio preset", p.name);
  } else if (_pick == S_TIMEOUT) {
    _prefs->ui_auto_off_delay = TIMEOUTS[i];
  } else if (_pick == S_TIMEZONE) {
    _prefs->tz_offset = TZ_FIRST + i;
  } else if (_pick == S_ACCENT) {
    _accent = i;
    saveSettings();
  }
  if (_pick != S_ACCENT) the_mesh.savePrefs();
  go(Screen::HOME);
}

bool UITask::addChannel(const char* name, const uint8_t* secret) {
  ChannelDetails ch;
  int slot = -1;
  for (int i = MAX_GROUP_CHANNELS - 1; i >= 0; i--) {
    if (!the_mesh.getChannel(i, ch)) continue;
    if (ch.name[0] == 0) slot = i;
    else if (memcmp(ch.channel.secret, secret, 16) == 0) {
      toast(accent(), ch.name, "You are already in this channel");
      openChat(convOf(ch));
      return true;
    }
  }
  if (slot < 0) {
    toast(rgb(226, 60, 70), "Not added", "All channel slots are in use");
    return false;
  }
  memset((void*)&ch, 0, sizeof(ch));
  StrHelper::strncpy(ch.name, name, sizeof(ch.name));
  memcpy(ch.channel.secret, secret, 16);
  the_mesh.setChannel(slot, ch);   // also works out the hash
  the_mesh.saveChannels();
  toast(rgb(40, 170, 80), "Channel added", name);
  openChat(convOf(ch));
  return true;
}

void UITask::saveChannelEdit() {
  const uint16_t red = rgb(226, 60, 70);
  uint8_t secret[32] = {0};
  char* s = _edit_text;
  while (*s == ' ') memmove(s, s + 1, strlen(s));
  for (int n = strlen(s); n && s[n - 1] == ' '; ) s[--n] = 0;

  bool ok = false;
  if (_edit == S_CH_HASHTAG) {   // the key is derived from the name, everybody who knows the name can join
    if (s[0] != '#') {
      memmove(s + 1, s, min<size_t>(strlen(s) + 1, sizeof(_channel_name) - 2));
      s[0] = '#';
      s[sizeof(_channel_name) - 1] = 0;
    }
    for (char* p = s; *p; p++) *p = *p == ' ' ? '-' : tolower(*p);
    if (s[1] == 0) { toast(red, "Name missing", "For example #london"); return; }
    mesh::Utils::sha256(secret, 16, (const uint8_t*)s, strlen(s));
    ok = addChannel(s, secret);
  } else if (_edit == S_CH_KEY) {
    if (strlen(s) != 32 || !mesh::Utils::fromHex(secret, 16, s)) { toast(red, "Key not valid", "It has 32 characters, 0-9 and a-f"); return; }
    ok = addChannel(_channel_name, secret);
  } else {
    if (s[0] == 0) { toast(red, "Name missing", "Give the channel a name"); return; }
    if (_edit == S_CH_JOIN) {
      StrHelper::strncpy(_channel_name, s, sizeof(_channel_name));
      onSetting(S_CH_KEY);
      return;
    }
    the_mesh.getRNG()->random(secret, 16);
    ok = addChannel(s, secret);
    if (ok) toast(rgb(40, 170, 80), "Channel created", "Invite others: menu, Share");
  }
  if (ok) memset(_edit_text, 0, sizeof(_edit_text));
}

void UITask::saveEdit() {
  if (_edit == S_CH_HASHTAG || _edit == S_CH_JOIN || _edit == S_CH_KEY || _edit == S_CH_CREATE) { saveChannelEdit(); return; }
  if (_edit == S_M_PASSWORD) {
    manageLogin(_edit_text);
    memset(_edit_text, 0, sizeof(_edit_text));
    go(Screen::MANAGE);
    return;
  }
  if (_edit == S_M_VALUE) { manageSaveValue(); return; }
  if (_edit == S_BC_NICK) { bitchatNick(_edit_text); return; }
  if (_edit == S_REGION) {
    the_mesh.setDefaultScope(_edit_text);
  } else {
    if (_edit == S_NAME) {
      if (_edit_text[0] == 0) return;
      StrHelper::strncpy(_prefs->node_name, _edit_text, sizeof(_prefs->node_name));
    } else if (_edit == S_SSID) {
      StrHelper::strncpy(_prefs->wifi_ssid, _edit_text, sizeof(_prefs->wifi_ssid));
      _wifi_dirty = true;
    } else {
      StrHelper::strncpy(_prefs->wifi_pwd, _edit_text, sizeof(_prefs->wifi_pwd));
      _wifi_dirty = true;
    }
    the_mesh.savePrefs();
  }
  memset(_edit_text, 0, sizeof(_edit_text));
  go(Screen::HOME);
}

// ------------------------------------------------ contacts and channels ------------------------------------------------

// The first MAX_ANON_CONTACTS slots of the contacts table are reserved
bool UITask::contactAt(int idx, ContactInfo& c) {
  return idx >= 0 && idx < the_mesh.getNumContacts() && the_mesh.getContactByIdx(idx + MAX_ANON_CONTACTS, c);
}

Conv UITask::convOf(const ContactInfo& c) {
  Conv r;
  r.type = c.type;
  memcpy(r.key, c.id.pub_key, sizeof(r.key));
  plainText(r.name, sizeof(r.name), c.name);
  return r;
}

Conv UITask::convOf(const ChannelDetails& c) {
  Conv r;
  r.is_channel = true;
  memcpy(r.key, c.channel.secret, sizeof(r.key));
  plainText(r.name, sizeof(r.name), c.name);
  return r;
}

int UITask::channelIdx(const Conv& c) {
  ChannelDetails ch;
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    if (the_mesh.getChannel(i, ch) && ch.name[0] && memcmp(ch.channel.secret, c.key, sizeof(c.key)) == 0) return i;
  }
  return -1;
}

// Channel messages only say the sender's name. Names are not unique: take whoever was heard last
bool UITask::findPerson(const char* name, ContactInfo& found) {
  bool any = false;
  ContactInfo c;
  for (int i = 0; contactAt(i, c); i++) {
    if (c.type != ADV_TYPE_CHAT || strcmp(c.name, name) != 0) continue;
    if (!any || c.lastmod > found.lastmod) found = c;
    any = true;
  }
  return any;
}

bool UITask::isFavourite(const Conv& c) {
  if (c.is_channel) {
    int i = channelIdx(c);
    return i >= 0 && (_fav_channels >> i & 1);
  }
  ContactInfo* live = the_mesh.lookupContactByPubKey(c.key, sizeof(c.key));
  return live && live->isFav();
}

void UITask::onSheet(int item) {
  _modal = Modal::NONE;
  ContactInfo* live = _sheet.is_channel ? nullptr : the_mesh.lookupContactByPubKey(_sheet.key, sizeof(_sheet.key));
  if (item == I_OPEN) {
    openChat(_sheet);
  } else if (item == I_MANAGE) {
    openManage(_sheet);
  } else if (item == I_SHARE) {
    _qr_channel = true;
    go(Screen::QR);
  } else if (item == I_DELETE) {
    _confirm = S_FACTORY_RESET + 1;   // not a setting: delete _sheet
    _modal = Modal::CONFIRM;
  } else if (item == I_FAVOURITE && _sheet.is_channel) {
    int i = channelIdx(_sheet);
    if (i >= 0) { _fav_channels ^= 1UL << i; saveSettings(); }
  } else if (live) {
    if (item == I_FAVOURITE) {
      live->flags ^= 0x01;    // the same bit the MeshCore apps use
      live->lastmod = the_mesh.getRTCClock()->getCurrentTime();
    } else {
      the_mesh.resetPathTo(*live);
      toast(accent(), _sheet.name, "Path forgotten, next message floods");
    }
    the_mesh.saveContacts();
  }
  _list_dirty = _dirty = true;
}

void UITask::onConfirm() {
  _modal = Modal::NONE;
  if (_confirm == S_M_REBOOT || _confirm == S_M_OTA || _confirm == S_M_REPEAT) { manageConfirmed(); return; }
  if (_confirm == S_U_START) { updateConfirmed(); return; }
  if (_confirm == S_BC_ERASE) { bitchatErase(); return; }
  if (_confirm == S_RESTART) ESP.restart();
  if (_confirm == S_FACTORY_RESET) {
    the_mesh.factoryReset();
    Preferences p;
    if (p.begin("ui_touch", false)) { p.clear(); p.end(); }
    if (p.begin("bitchat", false)) { p.clear(); p.end(); }
    ESP.restart();
  }

  // delete the contact / channel the sheet was about
  if (_sheet.is_channel) {
    int i = channelIdx(_sheet);
    if (i < 0) return;
    ChannelDetails empty;
    memset(&empty, 0, sizeof(empty));
    the_mesh.setChannel(i, empty);
    the_mesh.saveChannels();
    _fav_channels &= ~(1UL << i);
    saveSettings();
  } else {
    ContactInfo* live = the_mesh.lookupContactByPubKey(_sheet.key, sizeof(_sheet.key));
    if (live) { the_mesh.removeContact(*live); the_mesh.saveContacts(); }
  }
  toast(rgb(226, 60, 70), "Deleted", _sheet.name);
  go(Screen::HOME);
}

void UITask::buildList() {
  _list_dirty = false;
  _num_list = 0;
  if (_tab == Tab::SETTINGS) return;

  auto add = [this](const Conv& c, int channel_idx, bool fav, uint8_t hops, uint32_t heard) {
    if (_filter[0] && strcasestr(c.name, _filter) == nullptr) return;
    ListEntry e;
    e.conv = c;
    e.channel_idx = channel_idx;
    e.fav = fav;
    e.hops = hops;
    e.heard = heard;
    e.unread = 0;
    e.msg = -1;
    e.last_msg = 0;
    for (int i = 0; i < _num_msgs; i++) {
      if (!(_msgs[i].conv == c)) continue;
      e.msg = i;
      e.last_msg = _msgs[i].time;
      if (_msgs[i].unread) e.unread++;
    }
    // the Chats tab holds channels, rooms, favourites, and whoever messages were exchanged with
    if (_tab == Tab::CHATS && !c.is_channel && c.type != ADV_TYPE_ROOM && !fav && e.msg < 0) return;
    _list[_num_list++] = e;
  };

  if (_tab == Tab::CHATS) {
    ChannelDetails ch;
    for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
      if (the_mesh.getChannel(i, ch) && ch.name[0]) add(convOf(ch), i, _fav_channels >> i & 1, 0xFF, 0);
    }
  }
  int n = min(the_mesh.getNumContacts(), MAX_CONTACTS);
  ContactInfo c;
  for (int i = 0; i < n; i++) {
    if (!contactAt(i, c)) continue;
    bool person = c.type == ADV_TYPE_CHAT || c.type == ADV_TYPE_ROOM;
    if (person == (_tab == Tab::NODES)) continue;
    add(convOf(c), -1, c.isFav(), c.out_path_len == OUT_PATH_UNKNOWN ? 0xFF : c.out_path_len & 63, c.lastmod);
  }

  bool chats = _tab == Tab::CHATS;
  std::stable_sort(_list, _list + _num_list, [chats](const ListEntry& a, const ListEntry& b) {
    if (chats && a.last_msg != b.last_msg) return a.last_msg > b.last_msg;
    if (a.fav != b.fav) return a.fav;
    return !chats && a.heard > b.heard;
  });
}

// ------------------------------------------------ messages ------------------------------------------------

int UITask::countUnread() const {
  int n = 0;
  for (int i = 0; i < _num_msgs; i++) n += _msgs[i].unread;
  return n;
}

void UITask::markRead(const Conv& c) {
  for (int i = 0; i < _num_msgs; i++) if (_msgs[i].conv == c) _msgs[i].unread = false;
}

ChatMessage& UITask::addMessage(const Conv& c, const char* from, const char* text, bool outgoing) {
  if (_num_msgs == UI_MAX_MESSAGES) {
    memmove(&_msgs[0], &_msgs[1], (UI_MAX_MESSAGES - 1) * sizeof(ChatMessage));
    _num_msgs--;
  }
  ChatMessage& m = _msgs[_num_msgs++];
  memset((void*)&m, 0, sizeof(m));
  m.conv = c;
  plainText(m.from, sizeof(m.from), from);
  StrHelper::strncpy(m.from_name, from, sizeof(m.from_name));
  plainText(m.text, sizeof(m.text), text);
  m.time = the_mesh.getRTCClock()->getCurrentTime();
  m.hops = 0xFF;
  m.outgoing = outgoing;
  _list_dirty = _dirty = true;
  return m;
}

// what was typed, after the mention if it is a reply: "@[name] " is how MeshCore apps write one
int UITask::buildOutgoing(char* dest, size_t size) const {
  return _reply_to[0] ? snprintf(dest, size, "@[%s] %s", _reply_to, _input) : snprintf(dest, size, "%s", _input);
}

void UITask::sendMessage() {
  if (_input[0] == 0) return;
  char out[UI_TEXT_LEN];
  buildOutgoing(out, sizeof(out));
  uint32_t now = the_mesh.getRTCClock()->getCurrentTimeUnique();
  bool ok = false;
  uint32_t ack = 0, timeout;

  if (_chat.is_channel) {
    ChannelDetails ch;
    int i = channelIdx(_chat);
    if (i >= 0 && the_mesh.getChannel(i, ch)) {
      ok = the_mesh.sendGroupMessage(now, ch.channel, _prefs->node_name, out, strlen(out));
      if (ok) the_mesh.noteSentChannelMessage(ch.channel, now, out);   // lets the companion apps show it too
    }
  } else {
    ContactInfo* live = the_mesh.lookupContactByPubKey(_chat.key, sizeof(_chat.key));
    if (live) ok = the_mesh.sendMessage(*live, now, 0, out, ack, timeout) != MSG_SEND_FAILED;
  }
  ChatMessage& m = addMessage(_chat, "", out, true);
  m.failed = !ok;
  m.ack = ok ? ack : 0;
  if (ok) _input[0] = _reply_to[0] = 0;
  _scroll = 0;
}

void UITask::onACKRecv(uint32_t ack_crc) {
  if (ack_crc == 0 || _msgs == nullptr) return;
  for (int i = _num_msgs - 1; i >= 0; i--) {
    if (_msgs[i].outgoing && _msgs[i].ack == ack_crc) { _msgs[i].delivered = _dirty = true; return; }
  }
}

void UITask::incoming(const Conv& c, const char* from, const char* text, mesh::Packet* pkt) {
  ChatMessage& m = addMessage(c, from, text, false);
  m.hops = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
  m.snr4 = constrain((int)(pkt->getSNR() * 4), -128, 127);

  if (_snd_mention && mentionsMe(text)) beep(2);
  else if (c.is_channel ? _snd_channel : _snd_dm) beep(c.is_channel ? 1 : 0);

  if (_display == nullptr) return;
  bool reading = _screen == Screen::CHAT && _chat == c;
  m.unread = !(reading && _display->isOn());
  if (_led_dm && !c.is_channel && c.type == ADV_TYPE_CHAT) {   // private: from a person, not a room or channel
    _leds.pulse(MESSAGE_LIGHT, m.unread ? 0 : 4000);   // unread: until the screen or a key is touched
  }
  if (reading && _scroll > 0) _scroll += messageHeight(m);   // older messages stay where they are
  if (!reading) {
    char line[UI_TEXT_LEN];
    if (m.from[0]) snprintf(line, sizeof(line), "%.31s: %.120s", m.from, m.text);
    else StrHelper::strncpy(line, m.text, sizeof(line));
    toast(nameColor(c.name), c.name, line, &c);
  }
  if (!c.is_channel || mentionsMe(text)) {
    wake();
    if (reading) m.unread = false;
  }
}

void UITask::onMessageRecv(mesh::Packet* pkt, const ContactInfo& from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  if (txt_type != TXT_TYPE_PLAIN && txt_type != TXT_TYPE_SIGNED_PLAIN) return;   // CLI data, etc. is not chat
  if (_msgs == nullptr) return;
  incoming(convOf(from), "", text, pkt);
}

void UITask::onChannelMessageRecv(mesh::Packet* pkt, ChannelDetails& channel, const char* text) {
  if (_msgs == nullptr) return;
  char from[32] = {0};
  const char* sep = strstr(text, ": ");   // "<sender>: <message>"
  if (sep && sep - text < (int)sizeof(from)) {
    memcpy(from, text, sep - text);
    text = sep + 2;
  }
  incoming(convOf(channel), from, text, pkt);
}

void UITask::onDiscoveredContact(ContactInfo& contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  _list_dirty = _dirty = true;
  if (is_new && _display) {
    char name[32];
    plainText(name, sizeof(name), contact.name);
    toast(rgb(0, 168, 150), "New node", name);
  }
}

void UITask::toast(uint16_t color, const char* title, const char* text, const Conv* conv) {
  StrHelper::strncpy(_toast.title, title, sizeof(_toast.title));
  StrHelper::strncpy(_toast.text, text, sizeof(_toast.text));
  _toast.color = color;
  _toast.has_conv = conv != nullptr;
  _toast.bitchat = false;
  if (conv) _toast.conv = *conv;
  _toast.until = millis() + (conv ? 5000 : 2500);
  _dirty = true;
}

void UITask::beep(int kind) {
  if (_voice.recording() || _voice.playing()) return;
  _leds.release();   // shares a pin with the speaker
  M5.Speaker.setVolume(_volume * 25);
  if (kind == 2) {
    M5.Speaker.tone(1760, 110, 0, true);    // rising two-tone
    M5.Speaker.tone(2637, 160, 0, false);
  } else {
    M5.Speaker.tone(kind == 1 ? 1175 : 1976, kind == 1 ? 90 : 140, 0, true);
  }
}

bool UITask::mentionsMe(const char* text) const {
  char tag[40];
  snprintf(tag, sizeof(tag), "@[%s]", _prefs->node_name);
  return _prefs->node_name[0] && strcasestr(text, tag) != nullptr;
}

// ------------------------------------------------ text helpers ------------------------------------------------

uint32_t UITask::localTime(uint32_t t) const { return t + (int32_t)(_prefs->tz_offset * 3600); }

void UITask::timeText(char* dest, size_t size, uint32_t t) const {
  if (t < RTC_TIME_MIN + 90 * 86400UL) { StrHelper::strncpy(dest, "--:--", size); return; }   // still near the start value: clock not set yet
  uint32_t mins = localTime(t) / 60 % 1440;
  snprintf(dest, size, "%02u:%02u", (unsigned)(mins / 60), (unsigned)(mins % 60));
}

void UITask::agoText(char* dest, size_t size, uint32_t t) const {
  uint32_t now = the_mesh.getRTCClock()->getCurrentTime();
  uint32_t s = now > t ? now - t : 0;
  if (t == 0) snprintf(dest, size, "never");
  else if (s < 60) snprintf(dest, size, "just now");
  else if (s < 3600) snprintf(dest, size, "%u min ago", (unsigned)(s / 60));
  else if (s < 86400) snprintf(dest, size, "%u h ago", (unsigned)(s / 3600));
  else snprintf(dest, size, "%u d ago", (unsigned)(s / 86400));
}

// UTF-8 to what the fonts can show: accents are dropped, common symbols and smileys replaced
void UITask::plainText(char* dest, size_t size, const char* src) {
  static const char LATIN[] =      // U+00C0..U+017F
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
    "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  static_assert(sizeof(LATIN) == 193, "one letter per code point");
  size_t n = 0;
  auto put = [&](const char* s) { while (*s && n + 1 < size) dest[n++] = *s++; };

  const uint8_t* p = (const uint8_t*)src;
  while (*p && n + 1 < size) {
    uint32_t c = *p++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3F >> more;
    else if (c >= 0x80) continue;
    while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);

    if (c >= ' ' && c < 0x7F) dest[n++] = c;
    else if (c == '\n' || c == '\t' || c == 0xA0) dest[n++] = ' ';
    else if (c >= 0xC0 && c < 0x180) dest[n++] = LATIN[c - 0xC0];
    else if (c == 0x218 || c == 0x219) dest[n++] = c & 1 ? 's' : 'S';   // Romanian
    else if (c == 0x21A || c == 0x21B) dest[n++] = c & 1 ? 't' : 'T';
    else if (c == 0x2018 || c == 0x2019) dest[n++] = '\'';
    else if (c >= 0x201C && c <= 0x201E) dest[n++] = '"';
    else if (c == 0x2013 || c == 0x2014) dest[n++] = '-';
    else if (c == 0x2026) put("...");
    else if (c == 0xB0) put(" deg");
    else if (c == 0xA3) put("GBP ");
    else if (c == 0x20AC) put("EUR ");
    else if (c == 0x2764) put("<3");
    else if (c == 0x1F44D) put("(+1)");
    else if (c >= 0x1F600 && c < 0x1F650) put(":)");
    else if (c >= 0x1F300 && !(c >= 0x1F3FB && c <= 0x1F3FF)) dest[n++] = '*';   // other emoji, not skin tones
  }
  dest[n] = 0;
}
