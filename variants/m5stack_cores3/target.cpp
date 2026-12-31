#include <Arduino.h>
#include "target.h"
#include <bootloader_random.h>
#include <WiFi.h>
#include <esp_sntp.h>

SET_LOOP_TASK_STACK_SIZE(12 * 1024);   // 8 KB is little for the signatures of bitchat

CoreS3Board board;

KissModemRadio radio_driver(Serial1, PIN_MODEM_RX, PIN_MODEM_TX, PIN_MODEM_RESET);

static CoreS3Clock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);
EnvironmentSensorManager sensors;

#ifdef DISPLAY_CLASS
  DISPLAY_CLASS display;
  UITask ui_task(&board);
#endif

void CoreS3Clock::begin() {
  ESP32RTCClock::begin();
  if (!M5.Rtc.isEnabled() || M5.Rtc.getVoltLow()) return;
  auto dt = M5.Rtc.getDateTime();
  struct tm t = {};
  t.tm_year = dt.date.year - 1900;
  t.tm_mon = dt.date.month - 1;
  t.tm_mday = dt.date.date;
  t.tm_hour = dt.time.hours;
  t.tm_min = dt.time.minutes;
  t.tm_sec = dt.time.seconds;
  time_t now = mktime(&t);   // no timezone is set, so this is UTC
  if (dt.date.year < 2100 && now > (time_t)getCurrentTime()) ESP32RTCClock::setCurrentTime(now);
}

static volatile bool ntp_synced = false;

void CoreS3Clock::tick() {
  ESP32RTCClock::tick();
  if (!_ntp_started && WiFi.status() == WL_CONNECTED) {
    _ntp_started = true;
    sntp_set_time_sync_notification_cb([](struct timeval*) { ntp_synced = true; });   // runs in the network task
    configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");   // UTC. Checks again every hour
  }
  if (ntp_synced) {   // the system time is right now, copy it to the battery-backed clock
    ntp_synced = false;
    setCurrentTime(getCurrentTime());
  }
}

void CoreS3Clock::setCurrentTime(uint32_t time) {
  ESP32RTCClock::setCurrentTime(time);
  time_t now = time;
  struct tm t;
  gmtime_r(&now, &t);
  if (M5.Rtc.isEnabled()) M5.Rtc.setDateTime(&t);
}

bool radio_init() {
  fallback_clock.begin();
  rtc_clock.begin(Wire);

  // say what is wrong instead of halting on the splash screen, and carry on once the module answers
  while (!radio_driver.init()) {
#ifdef DISPLAY_CLASS
    display.drawNoRadio();
#endif
    delay(1000);
  }
  return true;
}

// The identity's private key comes from here. Neither WiFi nor Bluetooth is running yet, so the ESP32's
// hardware RNG needs the SAR ADC as its entropy source. The modem's random bytes are mixed in on top.
class HardwareRNG : public mesh::RNG {
public:
  HardwareRNG() { bootloader_random_enable(); }
  ~HardwareRNG() { bootloader_random_disable(); }
  void random(uint8_t* dest, size_t sz) override {
    esp_fill_random(dest, sz);
    uint8_t mix[64];
    if (sz <= sizeof(mix) && radio_driver.getRandom(mix, sz)) {
      for (size_t i = 0; i < sz; i++) dest[i] ^= mix[i];
    }
  }
};

mesh::LocalIdentity radio_new_identity() {
  HardwareRNG rng;
  return mesh::LocalIdentity(&rng);
}
