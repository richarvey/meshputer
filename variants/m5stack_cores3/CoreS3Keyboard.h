#pragma once

#include <Arduino.h>

// Keys other than printable ASCII, as returned by CoreS3Keyboard::read()
enum : uint8_t {
  KB_NONE = 0, KB_UP = 1, KB_DOWN = 2, KB_LEFT = 3, KB_RIGHT = 4,
  KB_BACKSPACE = 8, KB_TAB = 9, KB_ENTER = 13, KB_ESC = 27, KB_DELETE = 127
};

/** M5Stack Faces Keyboard3 (QWERTY panel in Normal mode) on the internal I2C bus */
class CoreS3Keyboard {
public:
  uint8_t read();   // next key press, or KB_NONE
private:
  uint32_t _next_poll = 0, _last_at = 0;
  uint8_t _last_raw = 0;
};
