#pragma once

// Debug output for the Cardputer variant.
//
// The USB serial port carries the companion protocol (ENABLE_USB_INTERFACE), so by default nothing else
// may be printed to it. Build with -D CARDPUTER_DEBUG_LOGGING=1 (and without ENABLE_USB_INTERFACE) to get
// the variant's debug messages on the USB serial port again.

#include <Arduino.h>

#if CARDPUTER_DEBUG_LOGGING
  #define DBG_SERIAL Serial
#else
  struct CardputerNullSerial {
    template <typename... Args> void printf(Args...) {}
    template <typename... Args> void println(Args...) {}
    template <typename... Args> void print(Args...) {}
    void flush() {}
  };
  static CardputerNullSerial DBG_SERIAL;
#endif
