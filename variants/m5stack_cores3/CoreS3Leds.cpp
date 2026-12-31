#include "CoreS3Leds.h"
#include <M5Unified.h>
#ifdef UI_REMOTE
  #include <driver/pcnt.h>
  #include <soc/gpio_sig_map.h>
  #include <soc/io_mux_reg.h>
  #include <soc/gpio_struct.h>
  #include <esp_rom_gpio.h>
#endif

#define PIN_LEDS       13
#define NUM_LEDS       10
#define PULSE_MILLIS   2000
#define MAX_LEVEL      140     // of 255: bright enough, and easy on the battery

bool CoreS3Leds::attach() {
  if (_rmt) return true;
  if (M5.Speaker.isRunning()) M5.Speaker.end();   // starts again by itself with the next sound
  _rmt = rmtInit(PIN_LEDS, RMT_TX_MODE, RMT_MEM_64);
  if (_rmt) rmtSetTick(_rmt, 100);
  return _rmt != nullptr;
}

void CoreS3Leds::release() {
  if (_rmt == nullptr) return;
  rmtDeinit(_rmt);
  _rmt = nullptr;
  pinMode(PIN_LEDS, OUTPUT);
  digitalWrite(PIN_LEDS, LOW);
}

void CoreS3Leds::show(uint32_t color, uint8_t level) {
  static rmt_data_t data[NUM_LEDS * 24];
  uint32_t r = (color >> 16 & 255) * level / 255, g = (color >> 8 & 255) * level / 255, b = (color & 255) * level / 255;
  uint32_t grb = g << 16 | r << 8 | b;
  for (int i = 0; i < NUM_LEDS * 24; i++) {
    bool one = grb >> (23 - i % 24) & 1;
    data[i].level0 = 1;
    data[i].duration0 = one ? 6 : 3;    // in 100 ns
    data[i].level1 = 0;
    data[i].duration1 = one ? 6 : 9;
  }
  rmtWriteBlocking(_rmt, data, NUM_LEDS * 24);   // 0.3 ms
}

void CoreS3Leds::pulse(uint32_t color, uint32_t duration) {
  _color = color;
  _duration = duration;
  _start = millis();
  _pulsing = true;
}

void CoreS3Leds::stop() {
  if (_pulsing) _clear = true;
  _pulsing = false;
}

void CoreS3Leds::loop() {
  if (M5.Speaker.isPlaying()) {   // the LEDs see the sound data as random colours
    _clear = true;
    return;
  }
  uint32_t now = millis();
  if (_pulsing && _duration && now - _start > _duration) stop();
  if (_pulsing) {
    if ((int32_t)(now - _next) < 0 || !attach()) return;
    _next = now + 25;
    float s = sinf(PI * (now - _start) / PULSE_MILLIS);
    show(_color, (uint8_t)(s * s * MAX_LEVEL));
  } else if (_clear && attach()) {
    show(0, 0);
    delayMicroseconds(300);   // the LEDs take over the data after a pause
    release();
    _clear = false;
  }
}

#ifdef UI_REMOTE
int CoreS3Leds::measure(uint32_t& micros_taken) {
  if (!attach()) return -1;
  pcnt_config_t c = {};
  c.pulse_gpio_num = c.ctrl_gpio_num = PCNT_PIN_NOT_USED;
  c.pos_mode = PCNT_COUNT_INC;
  c.neg_mode = PCNT_COUNT_DIS;
  c.lctrl_mode = c.hctrl_mode = PCNT_MODE_KEEP;
  c.counter_h_lim = 30000;
  c.counter_l_lim = -30000;
  c.unit = PCNT_UNIT_0;
  c.channel = PCNT_CHANNEL_0;
  pcnt_unit_config(&c);
  pcnt_filter_disable(PCNT_UNIT_0);
  PIN_INPUT_ENABLE(GPIO_PIN_MUX_REG[PIN_LEDS]);   // listen to our own output
  esp_rom_gpio_connect_in_signal(PIN_LEDS, PCNT_SIG_CH0_IN0_IDX, false);
  pcnt_counter_pause(PCNT_UNIT_0);
  pcnt_counter_clear(PCNT_UNIT_0);
  pcnt_counter_resume(PCNT_UNIT_0);
  uint32_t t0 = micros();
  show(_color, MAX_LEVEL);
  micros_taken = micros() - t0;
  int16_t n = 0;
  pcnt_get_counter_value(PCNT_UNIT_0, &n);
  return n;
}

int CoreS3Leds::riseTime() {
  if (M5.Speaker.isRunning()) M5.Speaker.end();
  release();
  pinMode(PIN_LEDS, INPUT_PULLUP);
  uint32_t sum = 0;
  for (int i = 0; i < 256; i++) {
    GPIO.out_w1tc = 1UL << PIN_LEDS;
    GPIO.enable_w1ts = 1UL << PIN_LEDS;
    delayMicroseconds(5);
    noInterrupts();
    uint32_t t0 = ESP.getCycleCount();
    GPIO.enable_w1tc = 1UL << PIN_LEDS;
    while (!(GPIO.in >> PIN_LEDS & 1) && ESP.getCycleCount() - t0 < 24000) { }
    sum += ESP.getCycleCount() - t0;
    interrupts();
  }
  _clear = true;
  return sum / 256;
}
#endif
