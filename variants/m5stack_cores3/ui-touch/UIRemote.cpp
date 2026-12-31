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
      case 'U': {   // screens of the updater without card, node or update: step, phase, percent, which nodes
        auto& u = ui._up;
        if (a < 0) { u = {}; ui.go(Screen::APPS); break; }
        static const char* const names[] = { "Heltec_t114_repeater-v1.19.0-a292187.zip", "RAK_4631_repeater-v1.19.0-a292187.zip", "t1000e_companion_radio_ble-v1.19.0-a292187.zip", "older" };
        if (u.files == nullptr) u.files = (SdCard::Entry*)ps_calloc(FirmwareUpdate::MAX_FILES, sizeof(SdCard::Entry));
        u.fake = true;
        strcpy(u.folder, "/");
        for (int i = 0; i < 4; i++) { u.files[i].folder = i == 3; strcpy(u.files[i].name, names[i]); }
        u.no_card = y == 9;
        u.num_files = u.no_card ? 0 : 4;
        DfuPackage::parseName(names[y == 2 ? 0 : 1], u.board, u.role, u.version, sizeof(u.board));
        u.package.firmware_len = 477596;
        u.num_nodes = y == 1 ? 0 : 2;
        for (int i = 0; i < 2; i++) {
          const uint8_t addr[6] = { 0xC0, 0xFF, 0xEE, 1, 2, (uint8_t)(3 + i) };
          memcpy(u.nodes[i].addr, addr, 6);
          u.nodes[i].rssi = i ? -80 : -55;
          u.nodes[i].bootloader = i == 1;
          strcpy(u.nodes[i].name, i ? "AdaDFU" : "RAK4631_OTA");
        }
        u.target = u.nodes[0];
        u.phase = (BleUpdater::Phase)b;
        u.sent = u.package.firmware_len / 100 * x;
        u.seconds = x * 13 / 10;
        u.error = "The connection was lost";
        u.erased = true;
        ui._screen = Screen::UPDATE;
        ui.updateStep(a);
        break;
      }
      case 'Z': {   // a firmware file sent over USB instead of from the SD card: size and name, followed by the file
        auto& u = ui._up;
        ui.updateFree();
        char name[sizeof(u.file)] = "";
        sscanf(line + 1, "%*d %95s", name);
        u.fake = false;
        u.zip = (uint8_t*)ps_malloc(a);
        size_t got = 0;
        for (uint32_t t = millis(); u.zip && got < (size_t)a && millis() - t < 3000; ) {
          int n = Serial.available();
          if (n <= 0) continue;
          size_t before = got;
          got += Serial.read(u.zip + got, min<size_t>(n, a - got));
          if (got / 192 != before / 192) Serial.write('.');   // ready for the next 192 bytes, the buffer is small
          t = millis();
        }
        const char* error = got == (size_t)a ? SdCard::check(u.zip, a, u.package) : "incomplete";
        Serial.printf("%u bytes, %s, ", (unsigned)got, error ? error : "good");
        if (error) { ui.updateFree(); break; }
        DfuPackage::parseName(name, u.board, u.role, u.version, sizeof(u.board));
        ui._screen = Screen::UPDATE;
        ui.updateStep(FirmwareUpdate::NODES);
        break;
      }
      case 'Q':     // progress of an update
        Serial.printf("step %d phase %d nodes %d sent %u secs %u erased %d heap %u error '%s', ", ui._up.step, (int)ui._ble.phase(), ui._up.num_nodes,
          (unsigned)ui._ble.sent(), (unsigned)ui._ble.seconds(), ui._ble.erased(), (unsigned)ESP.getFreeHeap(), ui._ble.error());
        break;
      case 'E': ui.bitchatSend(line + 2); break;   // in the open bitchat chat
      case 'J': {   // the data of the last picture or recording: 0 = of others, 1 = ours
        BitchatMedia* m = nullptr;
        for (int i = 0; i < ui._bc.num_msgs; i++) if (ui._bc.msgs[i].media && ui._bc.msgs[i].outgoing == (a == 1)) m = ui._bc.msgs[i].media;
        if (a == 2 && ui._bc.shot) { static BitchatMedia s; s.data = ui._bc.shot; s.len = ui._bc.shot_len; m = &s; }
        Serial.printf("BIN%u\n", m && m->data ? (unsigned)m->len : 0);
        for (size_t at = 0; m && m->data && at < m->len; ) at += Serial.write(m->data + at, min<size_t>(m->len - at, 1024));
        break;
      }
      case 'Y': {   // state of bitchat
        auto& b = ui._bc;
        Serial.printf("bluetooth %d, running %d, links %d, near %d, msgs %d, dropped %u, stack %u, heap %u, biggest %u, companion %d\n", b.bluetooth, b.links && b.links->running(),
          b.links ? b.links->numLinks() : 0, b.ready ? b.mesh->numNear() : 0, b.num_msgs, b.links ? (unsigned)b.links->dropped() : 0, (unsigned)uxTaskGetStackHighWaterMark(NULL),
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), ui.isBluetoothEnabled());
        Serial.printf(" screen %d, camera %d, recording %d %u ms level %d, playing %d %u ms, psram %u\n", ui._display->isOn(), ui._camera.running(), ui._voice.recording(), (unsigned)ui._voice.recorded(), ui._voice.level(), ui._voice.playing(), (unsigned)ui._voice.played(), (unsigned)ESP.getFreePsram());
        BleLinks::Info l;
        for (int i = 0; b.links && i < 8; i++) if (b.links->info(i, l)) Serial.printf(" link %d %s mtu %d queued %d peer %d\n", i, l.client ? "ours" : "theirs", l.mtu, l.queued, b.mesh->linkedPeer(i));
        for (int i = 0; b.ready && i < bitchat::Mesh::MAX_PEERS; i++) if (auto* p = b.mesh->peer(i)) Serial.printf(" peer %d %s near %d link %d secure %d\n", i, p->nick, p->near, p->link, p->secure());
        for (int i = max(0, b.num_msgs - 6); i < b.num_msgs; i++) Serial.printf(" msg %s '%.60s' state %d unread %d private %d\n", b.msgs[i].outgoing ? "out" : b.msgs[i].name, b.msgs[i].text, b.msgs[i].state, b.msgs[i].unread, !b.msgs[i].chat.broadcast());
        break;
      }
      case 'V':
        Serial.printf("battery %d mV %d%%, power state %d, status %02x %02x, ", ui.getBattMilliVolts(), ui._batt, ui._power,
          M5.Power.Axp2101.readRegister8(0x00), M5.Power.Axp2101.readRegister8(0x01));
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
