#ifdef UI_REMOTE

#include "UIRemote.h"
#include <MyMesh.h>
#include "target.h"
#include <WiFi.h>

extern MyMesh the_mesh;
extern volatile uint8_t wifi_disconnect_reason;

static struct { int x0, y0, x1, y1; uint32_t t0, duration; bool active, started; } drag;

bool UIRemote::touching() { return drag.active; }

static void startDrag(int x0, int y0, int x1, int y1, uint32_t duration) {
  drag = { x0, y0, x1, y1, millis(), duration, true, false };
}

static bool lamp_test = false;

void UIRemote::loop(UITask& ui) {
  if (lamp_test && !ui._leds.isPulsing()) ui._leds.pulse(0x0030FF);   // whatever is touched
  if (drag.active) {
    if (!drag.started) { drag.started = true; drag.t0 = millis(); }   // however long the last frame took, it is seen as down
    uint32_t t = millis() - drag.t0;
    bool down = t < drag.duration;
    int part = min(t, drag.duration);
    ui.handleTouch(down, drag.x0 + (drag.x1 - drag.x0) * part / (int)drag.duration, drag.y0 + (drag.y1 - drag.y0) * part / (int)drag.duration);
    drag.active = down;
    return;   // one thing at a time
  }

  static char line[200];
  static size_t len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n') { if (len < sizeof(line) - 1) line[len++] = c; continue; }
    line[len] = 0;
    len = 0;
    int a = 0, b = 0, x = 0, y = 0;
    sscanf(line + 1, "%d %d %d %d", &a, &b, &x, &y);
    switch (line[0]) {
      case 'T': startDrag(a, b, a, b, 80); break;
      case 'H': startDrag(a, b, a, b, 700); break;
      case 'D': startDrag(a, b, x, y, 200); break;
      case 'K': if (!ui.wake()) ui.handleKey(a); else Serial.print("screen was off, "); break;
      case 'C': case 'M': {
        mesh::Packet pkt;
        pkt.header = ROUTE_TYPE_FLOOD;
        pkt.path_len = 2;
        pkt._snr = 26;
        ChannelDetails ch;
        ContactInfo from;
        if (line[0] == 'C' && the_mesh.getChannel(0, ch)) ui.onChannelMessageRecv(&pkt, ch, line + 2);
        for (int i = 0; line[0] == 'M' && UITask::contactAt(i, from); i++) {
          if (from.type == ADV_TYPE_CHAT) { ui.onMessageRecv(&pkt, from, TXT_TYPE_PLAIN, 0, line + 2); break; }
        }
        break;
      }
      case 'N': {
        ContactInfo c;
        memset((void*)&c, 0, sizeof(c));
        the_mesh.getRNG()->random(c.id.pub_key, PUB_KEY_SIZE);
        c.type = a;
        c.out_path_len = a == ADV_TYPE_REPEATER ? 2 : a == ADV_TYPE_ROOM ? OUT_PATH_UNKNOWN : 0;
        c.lastmod = the_mesh.getRTCClock()->getCurrentTime();
        StrHelper::strncpy(c.name, line + 4, sizeof(c.name));
        the_mesh.addContact(c);
        ui.notify();
        break;
      }
      case 'X': {
        ContactInfo c;
        int n = 0;
        for (int i = the_mesh.getNumContacts() - 1; i >= 0; i--) {
          if (UITask::contactAt(i, c) && strcmp(c.name, line + 2) == 0) { the_mesh.removeContact(c); n++; }
        }
        the_mesh.saveContacts();
        ui.notify();
        Serial.printf("deleted %d, %d left, ", n, the_mesh.getNumContacts());
        break;
      }
      case 'A': {
        ContactInfo* c = the_mesh.lookupContactByPubKey(ui._mg.node.key, sizeof(ui._mg.node.key));
        if (c == nullptr) { Serial.print("nothing managed, "); break; }
        if (a < 2) ui.onLoginResult(*c, true, a == 1);
        if (a == 2) {
          uint8_t st[56] = {0};
          uint16_t mv = 4012; int16_t noise = -117, rssi = -84, snr4 = 31;
          uint32_t n[4] = { 48213, 21077, 9120, 432000 + 7300 };
          memcpy(st, &mv, 2); memcpy(st + 4, &noise, 2); memcpy(st + 6, &rssi, 2); memcpy(st + 8, n, 16); memcpy(st + 42, &snr4, 2);
          ui.onStatusRecv(*c, st, sizeof(st));
        }
        if (a == 3) {
          char reply[180];
          snprintf(reply, sizeof(reply), "%02X|%s", ui._mg.tag, line + 4);
          for (char* p = reply; *p; p++) if (*p == '~') *p = '\n';
          Serial.printf("taken %d, ", ui.onCommandReply(*c, reply));
        }
        break;
      }
      case 'V':
        Serial.printf("battery %d mV %d%%, charging %d, status %02x %02x, ", ui.getBattMilliVolts(), ui._batt, board.isCharging(),
          M5.Power.Axp2101.readRegister8(0x00), M5.Power.Axp2101.readRegister8(0x01));
        ui._charging = ui._dirty = true;
        ui._next_status = millis() + 5000;
        break;
      case 'P':
        the_mesh.getNodePrefs()->tx_power_dbm = constrain(a, 0, MAX_LORA_TX_POWER);
        radio_driver.setTxPower(the_mesh.getNodePrefs()->tx_power_dbm);
        the_mesh.savePrefs();
        ui.notify();
        Serial.printf("power %d, ", the_mesh.getNodePrefs()->tx_power_dbm);
        break;
      case 'I': {
        const char* ssid = the_mesh.getNodePrefs()->wifi_ssid;
        int l = strlen(ssid);
        auto dt = M5.Rtc.getDateTime();
        Serial.printf("wifi enabled %d, ssid %d chars%s, password %d chars, status %d, reason %d, clock %u, \nrtc enabled %d, low %d, %04d-%02d-%02d %02d:%02d, backup %u, magic %x, leds %d, sound %d, ",
          the_mesh.getNodePrefs()->wifi_enabled, l, l && (ssid[0] == ' ' || ssid[l - 1] == ' ') ? " (space at the end)" : "",
          (int)strlen(the_mesh.getNodePrefs()->wifi_pwd), (int)WiFi.status(), wifi_disconnect_reason, (unsigned)rtc_clock.getCurrentTime(),
          M5.Rtc.isEnabled(), M5.Rtc.getVoltLow(), dt.date.year, dt.date.month, dt.date.date, dt.time.hours, dt.time.minutes,
          (unsigned)_rtc_backup_time, (unsigned)_rtc_backup_magic, ui._leds.isPulsing(), M5.Speaker.isPlaying());
        break;
      }
      case 'L': {
        uint32_t took = 0;
        int n = ui._leds.measure(took);
        Serial.printf("pulsing %d, setting %d, pulses %d of 240 in %u us, bus 5V %d, speaker playing %d, ", ui._leds.isPulsing(), ui._led_dm, n,
          (unsigned)took, (int)M5.Power.getExtOutput(), M5.Speaker.isPlaying());
        break;
      }
      case 'B': lamp_test = a; if (!a) ui._leds.stop(); break;
      case 'G': {
        uint8_t ts[2] = {0};
        M5.In_I2C.readRegister(0x34, 0x36, ts, 2, 100000);   // senses the 5V bus, 0.5 mV per step
        Serial.printf("bus sense %d mV, ", ((ts[0] & 0x3F) << 8 | ts[1]) / 2);
        Serial.printf("rise %d, AW9523", ui._leds.riseTime());
        for (int r = 0; r < 8; r++) Serial.printf(" %02x", M5.In_I2C.readRegister8(0x58, r, 100000));
        Serial.printf(", vbus %d mV, ", (int)M5.Power.getVBUSVoltage());
        break;
      }
      case 'S': {
        uint32_t t0 = micros();
        ui.render();
        uint32_t took = micros() - t0;
        Serial.printf("panel %dx%d, frame %u us, heap %u\nIMG", (int)M5.Display.width(), (int)M5.Display.height(), (unsigned)took, (unsigned)ESP.getFreeHeap());
        const uint8_t* p = (const uint8_t*)ui._g->getBuffer();
        for (size_t left = 320 * 240 * 2; left; ) {
          size_t n = Serial.write(p, min<size_t>(left, 1024));
          p += n;
          left -= n;
        }
        Serial.flush();
        break;
      }
    }
    Serial.println("ok");
    if (drag.active) return;
  }
}

#endif
