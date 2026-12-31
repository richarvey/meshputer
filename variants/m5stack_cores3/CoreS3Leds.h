#pragma once

#include <Arduino.h>
#include <esp32-hal-rmt.h>

/**
 *  The 10 SK6812 LEDs on the sides of a Faces Bottom3 / M5GO base, as a message light.
 *
 *  The LED switch of the base (on its circuit board, under the module) must be at "Core", which is GPIO 13 on the
 *  CoreS3. Its "Core2/CoreS3" position is GPIO 5: the reset line of the LoRa module. GPIO 13 also carries the data to the CoreS3's speaker, so
 *  the two take turns: call release() before playing a sound, loop() takes the pin back when it has finished.
 */
class CoreS3Leds {
public:
  void pulse(uint32_t color, uint32_t duration = 0);   // 0xRRGGBB. duration in millis, 0 = until stop()
  void stop();
  bool isPulsing() const { return _pulsing; }
  void release();
  void loop();
#ifdef UI_REMOTE
  int measure(uint32_t& micros_taken);   // sends one frame and counts the pulses that really appear on the pin
  int riseTime();                        // CPU cycles the pull-up needs to charge the pin: more if the LEDs are connected
#endif
private:
  bool attach();
  void show(uint32_t color, uint8_t level);

  rmt_obj_t* _rmt = nullptr;
  bool _pulsing = false, _clear = true;   // _clear: LEDs may be showing something, turn them off
  uint32_t _color = 0, _start = 0, _duration = 0, _next = 0;
};
