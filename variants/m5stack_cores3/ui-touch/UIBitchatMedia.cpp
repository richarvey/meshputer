#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include <new>
#include <sodium.h>
#include "UIStyle.h"

// Pictures and voice messages in bitchat

using namespace bitchat;

#define KEEP_BYTES     (2500 * 1024)   // of pictures and recordings, older ones are forgotten
#define SMALL_W        150             // largest picture in the chat
#define SMALL_H        112
#define VOICE_W        178
#define MAX_PIXELS     (12 * 1000 * 1000)

static const PeerID EVERYONE = {{ 255, 255, 255, 255, 255, 255, 255, 255 }};

static M5Canvas* newCanvas(int w, int h) {
  auto c = new (std::nothrow) M5Canvas();
  if (c == nullptr) return nullptr;
  c->setPsram(true);
  c->setColorDepth(16);
  if (c->createSprite(w, h)) return c;
  delete c;
  return nullptr;
}

// Draws it as large as it fits, in the middle
static bool drawImage(M5Canvas* c, const uint8_t* data, size_t len, const ImageInfo& info) {
  float s = min((float)c->width() / info.width, (float)c->height() / info.height);
  int x = (c->width() - info.width * s) / 2, y = (c->height() - info.height * s) / 2;
  if (info.type == ImageInfo::PNG) return c->drawPng(data, len, x, y, 0, 0, 0, 0, s, s);
  return c->drawJpg(data, len, x, y, 0, 0, 0, 0, s, s);
}

static bool viewable(const ImageInfo& i) { return !i.progressive && (int64_t)i.width * i.height <= MAX_PIXELS; }

// ------------------------------------------------ keeping them ------------------------------------------------

// \param data  is kept, or freed if there is no memory
BitchatMedia* UITask::bitchatMedia(uint8_t* data, size_t len) {
  auto m = (BitchatMedia*)calloc(1, sizeof(BitchatMedia));
  if (m == nullptr) { free(data); return nullptr; }
  m->data = data;
  m->len = len;
  m->kind = BitchatMedia::OTHER;
  ImageInfo info;
  M4aReader sound;
  if (info.parse(data, len)) {
    m->kind = BitchatMedia::PHOTO;
    if (viewable(info)) {
      float s = min(1.0f, min((float)SMALL_W / info.width, (float)SMALL_H / info.height));
      m->small = newCanvas(max<int>(info.width * s, 24), max<int>(info.height * s, 24));
      if (m->small && !drawImage(m->small, data, len, info)) { delete m->small; m->small = nullptr; }
    }
  } else if (sound.open(data, len)) {
    m->kind = BitchatMedia::VOICE;
    m->millis = sound.millis();
  }
  return m;
}

void UITask::bitchatForget(BitchatMedia*& m) {
  if (m == nullptr) return;
  if (m->data && m->data == _bc.playing) { _voice.stop(); _bc.playing = nullptr; }
  free(m->data);
  delete m->small;
  free(m);
  m = nullptr;
}

void UITask::bitchatMakeRoom() {
  size_t sum = 0;
  for (int i = _bc.num_msgs - 1; i >= 0; i--) {
    BitchatMedia* m = _bc.msgs[i].media;
    if (m == nullptr || m->data == nullptr) continue;
    sum += m->len;
    if (sum <= KEEP_BYTES || m->data == _bc.playing) continue;
    free(m->data);
    m->data = nullptr;
  }
}

static const char* describe(const BitchatMedia* m) { return m->kind == BitchatMedia::PHOTO ? "Photo" : m->kind == BitchatMedia::VOICE ? "Voice message" : "File"; }

// ------------------------------------------------ receiving and sending ------------------------------------------------

void UITask::onFile(const PeerID& from, const char* nick, const File& file, uint64_t time, bool is_private) {
  auto copy = (uint8_t*)ps_malloc(file.len);
  if (copy == nullptr) return;
  memcpy(copy, file.data, file.len);
  BitchatMedia* media = bitchatMedia(copy, file.len);
  if (media == nullptr) return;
  const PeerID& chat = is_private ? from : EVERYONE;
  BitchatMessage& m = bitchatAdd(chat, describe(media), _bc.mesh->time() / 1000, false);
  m.from = from;
  plainText(m.name, sizeof(m.name), nick);
  m.media = media;
  m.unread = true;
  m.height = bitchatHeight(m);
  bitchatNotify(chat, m.name, m.text, is_private, false, m.height);
  bitchatMakeRoom();
}

// sound, light and banner for something new
void UITask::bitchatNotify(const PeerID& chat, const char* name, const char* text, bool is_private, bool mention, int height) {
  bool reading = _screen == Screen::BC_CHAT && _bc.chat == chat;
  if (reading && _scroll > 0) _scroll += height;
  if (_snd_mention && mention) beep(2);
  else if (is_private ? _snd_dm : _snd_channel) beep(is_private ? 0 : 1);
  if (_led_dm && is_private) _leds.pulse(MESSAGE_LIGHT, reading && _display->isOn() ? 4000 : 0);
  if (!reading) {
    char line[160];
    snprintf(line, sizeof(line), is_private ? "%s%.120s" : "%s: %.120s", is_private ? "" : name, text);
    toast(is_private ? nameColor(name) : rgb(30, 140, 70), is_private ? name : "bitchat #mesh", line);
    _toast.bitchat = true;
    _toast.peer = chat;
    _toast.until = millis() + 5000;
  }
  if (is_private || mention) wake();
}

// \param data  is kept or freed
void UITask::bitchatSendMedia(uint8_t* data, size_t len) {
  BitchatMedia* media = bitchatMedia(data, len);
  if (media == nullptr) return;
  BitchatMessage& m = bitchatAdd(_bc.chat, describe(media), _bc.mesh->time() / 1000, true);
  m.media = media;
  m.height = bitchatHeight(m);
  _scroll = 0;
  bitchatSendAgain(m);
  bitchatMakeRoom();
}

void UITask::bitchatSendAgain(BitchatMessage& m) {
  m.state = Mesh::FAILED;
  m.ref = 0;
  _dirty = true;
  if (!_bc.ready || m.media->data == nullptr) return;
  File f;
  bool photo = m.media->kind == BitchatMedia::PHOTO;
  f.data = m.media->data;
  f.len = m.media->len;
  strcpy(f.mime, photo ? "image/jpeg" : "audio/mp4");
  // the names the phones give, the number at the end makes them unique
  time_t t = _bc.mesh->time() / 1000;
  struct tm tm;
  gmtime_r(&t, &tm);
  uint8_t r[16];
  char hex[33];
  randombytes_buf(r, sizeof(r));
  r[6] = (r[6] & 15) | 0x40;
  r[8] = (r[8] & 0x3F) | 0x80;
  for (int i = 0; i < 16; i++) snprintf(hex + i * 2, 3, "%02X", r[i]);
  snprintf(f.name, sizeof(f.name), "%s_%04d%02d%02d_%02d%02d%02d_%.8s-%.4s-%.4s-%.4s-%.12s.%s", photo ? "img" : "voice", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec, hex, hex + 8, hex + 12, hex + 16, hex + 20, photo ? "jpg" : "m4a");
  m.ref = m.chat.broadcast() ? _bc.mesh->say(f) : _bc.mesh->tell(m.chat, f);
  if (m.ref) m.state = Mesh::WAITING;
}

// ------------------------------------------------ camera, microphone, speaker ------------------------------------------------

void UITask::bitchatStopMedia() {
  _voice.cancel();
  _voice.stop();
  _camera.end();
  _bc.playing = nullptr;
  free(_bc.shot);
  _bc.shot = nullptr;
  delete _bc.view;
  _bc.view = nullptr;
}

void UITask::bitchatMediaLoop(uint32_t now) {
  bool chat = _screen == Screen::BC_CHAT, camera = _screen == Screen::BC_CAMERA;
  if (camera && !_display->isOn()) { go(Screen::BC_CHAT); camera = false; }

  if (_camera.running() && (!camera || _bc.shot)) _camera.end();
  if (!camera && _bc.shot) { free(_bc.shot); _bc.shot = nullptr; }
  if (!camera && _screen != Screen::BC_PHOTO && _bc.view) { delete _bc.view; _bc.view = nullptr; }
  if (camera && !_bc.shot && !_camera.running() && (int32_t)(now - _bc.camera_at) >= 100) {   // after "Starting..." has been drawn
    if (!bitchatView() || !_camera.begin()) {
      go(Screen::BC_CHAT);
      toast(C_RED, "Camera", "It does not start");
    }
  }
  if (_camera.running()) _dirty = true;   // moving pictures

  bool was = _voice.playing();
  if (!chat) { _voice.cancel(); _voice.stop(); }
  _voice.loop();
  if (_voice.recording() || _voice.playing()) {
    _last_active = now;
    if (now % 100 < 50) _dirty = true;
  }
  if (!_voice.playing()) _bc.playing = nullptr;
  if (was && !_voice.playing()) _dirty = true;
}

// makes a picture for the whole screen
bool UITask::bitchatView() {
  if (_bc.view == nullptr) _bc.view = newCanvas(W, H);
  if (_bc.view) _bc.view->fillScreen(0);
  return _bc.view != nullptr;
}

void UITask::bitchatShoot() {
  if (!_camera.running() || _bc.shot) return;
  _bc.shot = _camera.shoot(60 * 1024, _bc.shot_len);
  _camera.end();
  ImageInfo info;
  if (_bc.shot && bitchatView() && info.parse(_bc.shot, _bc.shot_len) && drawImage(_bc.view, _bc.shot, _bc.shot_len, info)) return;
  go(Screen::BC_CHAT);
  toast(C_RED, "Camera", "The photo did not work out");
}

void UITask::bitchatOpenMedia(BitchatMessage& m) {
  BitchatMedia* d = m.media;
  if (d->data == nullptr) { toast(C_AMBER, describe(d), "Too old, no longer in memory"); return; }
  if (d->kind == BitchatMedia::VOICE) {
    bool same = _voice.playing() && _bc.playing == d->data;
    _voice.stop();
    _bc.playing = nullptr;
    if (same) return;
    _leds.release();   // shares a pin with the speaker
    M5.Speaker.setVolume(_volume * 25);
    if (_voice.play(d->data, d->len)) _bc.playing = d->data;
    else toast(C_RED, "Voice message", "It can not be played");
    return;
  }
  ImageInfo info;
  if (d->kind == BitchatMedia::PHOTO && info.parse(d->data, d->len) && viewable(info) && bitchatView() && drawImage(_bc.view, d->data, d->len, info)) {
    int scroll = _scroll;
    go(Screen::BC_PHOTO);
    _bc.scroll = scroll;
    return;
  }
  toast(C_AMBER, describe(d), "This kind can not be shown here");
}

void UITask::bitchatRecord() {
  _osk = false;
  _leds.release();
  if (!_voice.record()) toast(C_RED, "Microphone", "It does not start");
  _bc.playing = nullptr;
}

void UITask::bitchatSendVoice() {
  if (_voice.recorded() < 600) { _voice.cancel(); toast(C_AMBER, "Voice message", "Too short"); return; }
  size_t len;
  uint8_t* file = _voice.finish(len);
  if (file) bitchatSendMedia(file, len);
}

// ------------------------------------------------ drawing ------------------------------------------------

static void timeLength(char* dest, size_t size, uint32_t ms) { snprintf(dest, size, "%u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60)); }

int UITask::bitchatHeight(const BitchatMessage& m) const {
  if (m.media == nullptr) return bubbleHeight(m.name, m.text);
  return 8 + (m.name[0] ? 13 : 0) + (m.media->small ? m.media->small->height() + 5 : 32) + 13 + 6;
}

void UITask::renderMedia(const BitchatMessage& m, const char* foot, int y) {
  const BitchatMedia* d = m.media;
  const bool good = m.state == Mesh::DELIVERED || m.state == Mesh::READ;
  _g->setFont(SMALL);
  int w = max<int>(d->small ? d->small->width() : VOICE_W, max(_g->textWidth(foot), _g->textWidth(m.name))) + 18;
  int h = m.height - 6, x = m.outgoing ? W - 10 - w : 8;
  uint16_t bg = m.outgoing && m.state == Mesh::FAILED ? mix(C_RED, 0, 90) : m.outgoing ? mix(accent(), 0, 60) : C_SURFACE;
  uint16_t faint = m.outgoing ? mix(bg, C_WHITE, 170) : MUTED;
  _g->fillSmoothRoundRect(x, y, w, h, 9, bg);
  _g->fillRect(m.outgoing ? x + w - 9 : x, y + h - 9, 9, 9, bg);
  int ty = y + 5;
  if (m.name[0]) {
    text(x + 9, ty + 6, m.name, mix(nameColor(m.name), C_WHITE, 90), SMALL, W - 40);
    ty += 13;
  }
  if (d->small) {
    d->small->pushSprite(_g, x + 9, ty + 1);
    ty += d->small->height() + 5;
  } else {
    bool playing = _voice.playing() && d->data && d->data == _bc.playing;
    _g->fillSmoothCircle(x + 23, ty + 15, 13, mix(bg, C_WHITE, 60));
    icon(x + 23, ty + 15, d->kind != BitchatMedia::VOICE ? IC_CAMERA : playing ? IC_STOP : IC_PLAY, C_WHITE);
    if (d->kind == BitchatMedia::VOICE) {
      char s[16];
      timeLength(s, sizeof(s), playing ? _voice.played() : d->millis + 500);
      int bar = VOICE_W - 68;
      _g->fillRoundRect(x + 44, ty + 13, bar, 4, 2, mix(bg, C_WHITE, 70));
      if (playing) _g->fillRoundRect(x + 44, ty + 13, max<int>(4, (int64_t)bar * _voice.played() / max<uint32_t>(d->millis, 1)), 4, 2, C_WHITE);
      text(x + 52 + bar, ty + 16, s, C_WHITE, SMALL);
    } else {
      text(x + 44, ty + 16, m.text, C_WHITE, BODY);
    }
    ty += 32;
  }
  text(x + 9, ty + 7, foot, m.outgoing && good ? rgb(130, 255, 170) : faint, SMALL);
}

// in place of the line to write in
void UITask::renderRecording(int bottom) {
  const int h = inputBarHeight(""), y = bottom - h, cy = y + h / 2;
  _g->fillRect(0, y, W, h, C_SURFACE);
  _g->fillSmoothCircle(24, cy, 15, pressed(A_BITCHAT, B_STOP_MIC) ? mix(C_RAISED, C_WHITE, 80) : C_RAISED);
  icon(24, cy, IC_CLOSE, C_WHITE);
  zone(0, y - 4, 50, h + 4, A_BITCHAT, B_STOP_MIC);
  if (millis() / 500 & 1) _g->fillSmoothCircle(58, cy, 5, C_RED);
  char s[24], all[12];
  timeLength(s, sizeof(s), _voice.recorded());
  timeLength(all, sizeof(all), Voice::MAX_SECONDS * 1000);
  strcat(strcat(s, " / "), all);
  text(70, cy + 1, s, C_WHITE, BODY);
  for (int i = 0; i < 16; i++) _g->fillRect(158 + i * 7, cy - 6, 5, 12, i * 100 / 16 < _voice.level() ? (i > 13 ? C_AMBER : C_GREEN) : C_RAISED);
  _g->fillSmoothCircle(W - 26, cy, 15, pressed(A_BITCHAT, B_SEND_MIC) ? mix(accent(), C_WHITE, 80) : accent());
  icon(W - 26, cy, IC_SEND, C_WHITE);
  zone(W - 50, y - 4, 50, h + 4, A_BITCHAT, B_SEND_MIC);
}

void UITask::renderBitchatCamera() {
  if (_camera.running() && _camera.preview((uint16_t*)_bc.view->getBuffer())) { }
  if (_bc.view && (_camera.running() || _bc.shot)) _bc.view->pushSprite(_g, 0, 0);
  else text(W / 2, H / 2, "Starting the camera...", TXT, BODY, 0, textdatum_t::middle_center);
  _g->fillSmoothCircle(24, 24, 16, pressed(A_BACK) ? C_RAISED : C_SURFACE);
  icon(23, 24, IC_BACK, C_WHITE);
  zone(0, 0, 60, 60, A_BACK);
  if (_bc.shot) {
    button(20, H - 50, 130, 38, "Again", C_RAISED, A_BITCHAT, B_AGAIN);
    button(W - 150, H - 50, 130, 38, "Send", accent(), A_BITCHAT, B_SEND_SHOT);
  } else if (_camera.running()) {
    _g->fillSmoothCircle(W / 2, H - 30, 23, C_WHITE);
    _g->fillSmoothCircle(W / 2, H - 30, 20, C_SURFACE);
    _g->fillSmoothCircle(W / 2, H - 30, 17, pressed(A_BITCHAT, B_SHOOT) ? accent() : C_WHITE);
    zone(W / 2 - 45, H - 70, 90, 70, A_BITCHAT, B_SHOOT);
  }
}

void UITask::renderBitchatPhoto() {
  if (_bc.view) _bc.view->pushSprite(_g, 0, 0);
  _g->fillSmoothCircle(24, 24, 16, C_SURFACE);
  icon(23, 24, IC_BACK, C_WHITE);
  zone(0, 0, W, H, A_BACK);
}
