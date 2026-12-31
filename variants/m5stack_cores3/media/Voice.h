#pragma once

#include <Arduino.h>
#include "../bitchat/Media.h"

/** Records and plays voice messages: AAC in .m4a files. Microphone and speaker can not be used at the same time */
class Voice {
public:
  static const int MAX_SECONDS = 30;      // about 92 KB, see Mesh::MAX_SEND

  bool record();                          // false = not possible
  bool recording() const { return _state == RECORDING || _state == FULL; }
  uint32_t recorded() const;              // ms
  int level() const { return _level; }    // loudness, 0-100
  uint8_t* finish(size_t& len);           // the recording as a file for free(), nullptr = nothing recorded
  void cancel();

  bool play(const uint8_t* file, size_t n);    // which has to stay in memory. false = other format
  void stop();
  bool playing() const { return _state == PLAYING; }
  uint32_t played() const;                // ms

  void loop();                            // often

private:
  static const int RATE = 16000, BITRATE = 24000, FRAME = 1024;
  static const int REC_FRAMES = 2, REC_BUFFERS = 4;       // 128 ms each
  static const int PLAY_SIZE = 8192, PLAY_BUFFERS = 4;    // samples
  static const int MAX_FRAMES = MAX_SECONDS * RATE / FRAME;

  enum State : uint8_t { IDLE, RECORDING, FULL, PLAYING } _state = IDLE;
  void* _codec = nullptr;
  int16_t* _pcm = nullptr;
  uint32_t _started = 0, _done = 0;       // buffers given to the microphone, and encoded
  uint8_t* _aac = nullptr;
  uint16_t* _sizes = nullptr;
  size_t _aac_len = 0;
  uint32_t _frames = 0;
  int _level = 0;
  float _gain = 1;

  bitchat::M4aReader _file;
  int _buffer = 0;
  uint32_t _rate = 0, _samples = 0, _start = 0, _end = 0;
  bool _stereo = false, _last = false;

  void capture();
  void encode(bool all);
  void feed();
  void free();
};
