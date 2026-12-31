#include "CoreS3Keyboard.h"
#include <M5Unified.h>

#define KEYBOARD3_ADDR       0x08
#define KEYBOARD3_I2C_FREQ   100000
#define KEYBOARD3_POLL       20      // millis

uint8_t CoreS3Keyboard::read() {
  uint32_t now = millis();
  if ((int32_t)(now - _next_poll) < 0) return KB_NONE;
  _next_poll = now + KEYBOARD3_POLL;

  uint8_t code = 0;
  if (!M5.In_I2C.readRegister(KEYBOARD3_ADDR, 0x00, &code, 1, KEYBOARD3_I2C_FREQ)) return KB_NONE;
  if (code == 0 || code == 0xFF) return KB_NONE;
  bool crlf = code == '\n' && _last_raw == '\r' && now - _last_at < 200;   // Enter is sent as CR + LF
  _last_raw = code;
  _last_at = now;
  if (crlf) return KB_NONE;

  switch (code) {
    case '\n': return KB_ENTER;
    case 186:  return KB_TAB;     // Fn+Z
    case 183:  return KB_UP;      // Fn+K
    case 192:  return KB_DOWN;    // Fn+M
    case 191:  return KB_LEFT;    // Fn+N
    case 193:  return KB_RIGHT;   // Fn+$
    case KB_BACKSPACE: case KB_TAB: case KB_ENTER: case KB_ESC: case KB_DELETE: return code;   // Esc is Sym+0
  }
  return code >= ' ' && code < 0x7F ? code : KB_NONE;   // otherwise a modifier on its own
}
