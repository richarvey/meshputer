#pragma once

#include <stddef.h>
#include <stdint.h>

/** What is inside of pictures and recordings. No Arduino code in here, like in Mesh */
namespace bitchat {

struct ImageInfo {
  enum Type : uint8_t { UNKNOWN, JPEG, PNG } type = UNKNOWN;
  bool progressive = false;     // JPEG only
  int width = 0, height = 0;
  bool parse(const uint8_t* data, size_t n);
};

/** An .m4a file with one AAC track, as recorded by phones */
class M4aReader {
public:
  bool open(const uint8_t* data, size_t n);         // data has to stay in memory
  int sampleRate() const { return _rate; }          // of the AAC-LC part
  int channels() const { return _channels; }
  bool plus() const { return _plus; }               // HE-AAC: the real rate is twice as high
  uint32_t frames() const { return _frames; }
  uint32_t millis() const { return _millis; }
  bool next(const uint8_t*& frame, size_t& n);      // false = end
  uint32_t position() const { return _frame; }

private:
  struct Box { const uint8_t* data; size_t len; };
  const uint8_t* _data = nullptr;
  size_t _n = 0;
  Box _sizes = {}, _chunks = {}, _map = {};         // contents of stsz, stco or co64, and stsc
  bool _wide = false, _plus = false;
  uint32_t _fixed = 0, _frames = 0, _millis = 0;
  int _rate = 0, _channels = 0;
  uint32_t _frame = 0, _chunk = 0, _left = 0, _entry = 0;
  uint64_t _pos = 0;

  static bool find(Box in, const char* type, Box& out);
  bool track(Box trak);
  bool config(Box stsd);
};

// \param aac    frames without ADTS header, one after the other
// \param sizes  of these
size_t m4aSize(uint32_t frames, size_t aac_len);
size_t buildM4a(uint8_t* dest, const uint8_t* aac, size_t aac_len, const uint16_t* sizes, uint32_t frames, int sample_rate, int bitrate);

}
