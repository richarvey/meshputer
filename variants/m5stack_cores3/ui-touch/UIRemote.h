#pragma once
#ifdef UI_REMOTE

#include "UITask.h"

/**
 *  Development aid (env M5stack_cores3_m148_uitest): drives the UI over the USB serial port. One command per line:
 *    T x y              tap                       H x y              hold
 *    D x0 y0 x1 y1      drag in 200 ms            K code             key, see CoreS3Keyboard.h
 *    C text / M text    pretend a message arrived on the first channel / from the first person
 *    N type name        add a made-up contact (ADV_TYPE_*)
 *    X name             delete the contact with exactly this name
 *    A 0..3 text        pretend the managed node answered: 0 login as guest, 1 login as admin, 2 status, 3 command reply
 *    V                  battery and charger state, then pretend to be charging until the next update
 *    P dBm              transmit power
 *    L                  check the LED signal
 *    B 1 / B 0          LED test: pulse on, also when touched / off
 *    G                  load on the LED pin, power switches
 *    I                  WiFi and clock state
 *    S                  screenshot: "IMG", then 320x240 RGB565 big-endian pixels
 */
class UIRemote {
public:
  static void loop(UITask& ui);
  static bool touching();
};

#endif
