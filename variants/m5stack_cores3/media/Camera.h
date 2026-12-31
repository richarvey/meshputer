#pragma once

#include <Arduino.h>

struct sensor_;

/** The camera above the screen of the CoreS3 (GC0308, 640x480). It is only on between begin() and end() */
class Camera {
public:
  static const int WIDTH = 640, HEIGHT = 480;

  bool begin();
  void end();
  bool running() const { return _running; }

  // Half the size, in the byte order of the screen, as in a mirror. false = no new picture
  bool preview(uint16_t* dest);
  // The next picture as a JPEG file for free(), about up to max bytes
  uint8_t* shoot(size_t max, size_t& len);

private:
  bool _running = false;
};
