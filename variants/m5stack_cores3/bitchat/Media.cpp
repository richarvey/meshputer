#include "Media.h"
#include <string.h>

namespace bitchat {

static uint32_t be(const uint8_t* p, int n) {
  uint32_t v = 0;
  while (n--) v = v << 8 | *p++;
  return v;
}

// ------------------------------------------------ pictures ------------------------------------------------

bool ImageInfo::parse(const uint8_t* d, size_t n) {
  if (n > 24 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0 && memcmp(d + 12, "IHDR", 4) == 0) {
    type = PNG;
    width = be(d + 16, 4);
    height = be(d + 20, 4);
  } else if (n > 4 && d[0] == 0xFF && d[1] == 0xD8) {
    for (size_t i = 2; i + 9 < n; ) {
      if (d[i] != 0xFF) return false;
      uint8_t m = d[i + 1];
      if (m == 0xFF) { i++; continue; }                            // filler
      if (m == 0x01 || (m >= 0xD0 && m <= 0xD8)) { i += 2; continue; }
      if (m == 0xD9 || m == 0xDA) return false;
      if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
        type = JPEG;
        progressive = m != 0xC0 && m != 0xC1;
        height = be(d + i + 5, 2);
        width = be(d + i + 7, 2);
        break;
      }
      i += 2 + be(d + i + 2, 2);
    }
  }
  return type != UNKNOWN && width > 0 && height > 0 && width <= 16384 && height <= 16384;
}

// ------------------------------------------------ reading recordings ------------------------------------------------

static const int RATES[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };

bool M4aReader::find(Box in, const char* type, Box& out) {
  for (size_t i = 0; i + 8 <= in.len; ) {
    uint64_t size = be(in.data + i, 4);
    size_t head = 8;
    if (size == 1) {
      if (i + 16 > in.len) return false;
      size = (uint64_t)be(in.data + i + 8, 4) << 32 | be(in.data + i + 12, 4);
      head = 16;
    } else if (size == 0) {
      size = in.len - i;
    }
    if (size < head || size > in.len - i) return false;
    if (memcmp(in.data + i + 4, type, 4) == 0) {
      out = { in.data + i + head, (size_t)size - head };
      return true;
    }
    i += size;
  }
  return false;
}

bool M4aReader::config(Box stsd) {
  if (stsd.len < 16) return false;
  Box mp4a, esds;
  if (!find({ stsd.data + 8, stsd.len - 8 }, "mp4a", mp4a) || mp4a.len < 28) return false;
  size_t head = 28;
  int version = be(mp4a.data + 8, 2);              // of QuickTime, these have more fields
  if (version == 1) head += 16;
  if (version == 2) head += 36;
  if (mp4a.len < head) return false;
  Box rest = { mp4a.data + head, mp4a.len - head };
  if (!find(rest, "esds", esds)) {
    Box wave;
    if (!find(rest, "wave", wave) || !find(wave, "esds", esds)) return false;
  }

  // descriptors in each other: 3 = stream, 4 = decoder, 5 = AudioSpecificConfig
  const uint8_t* d = esds.data;
  size_t i = 4, n = esds.len;
  while (i + 2 <= n) {
    uint8_t tag = d[i++];
    size_t len = 0;
    for (int k = 0; k < 4 && i < n; k++) { uint8_t b = d[i++]; len = len << 7 | (b & 127); if (!(b & 128)) break; }
    if (tag == 3) {
      if (i + 3 > n) return false;
      uint8_t f = d[i + 2];
      i += 3;
      if (f & 0x80) i += 2;
      if (f & 0x40) { if (i >= n) return false; i += 1 + d[i]; }
      if (f & 0x20) i += 2;
    } else if (tag == 4) {
      if (i + 13 > n || d[i] != 0x40) return false;   // MPEG-4 audio
      i += 13;
    } else if (tag == 5) {
      if (len < 2 || i + len > n) return false;
      size_t bit = i * 8, end = (i + len) * 8;
      auto bits = [&](int c) { uint32_t v = 0; while (c--) { v = v << 1 | (bit < end ? d[bit >> 3] >> (7 - (bit & 7)) & 1 : 0); bit++; } return v; };
      int type = bits(5), rate = bits(4);
      _rate = rate == 15 ? (int)bits(24) : rate < 13 ? RATES[rate] : 0;
      _channels = bits(4);
      _plus = type == 5 || type == 29;
      if (_plus) {
        rate = bits(4);
        if (rate == 15) bits(24);
        type = bits(5);
      }
      return type == 2 && _rate >= 7350 && _rate <= 96000 && _channels >= 1 && _channels <= 2;
    } else {
      i += len;
    }
  }
  return false;
}

bool M4aReader::track(Box trak) {
  Box mdia, hdlr, mdhd, minf, stbl, stsd;
  if (!find(trak, "mdia", mdia) || !find(mdia, "hdlr", hdlr) || hdlr.len < 12 || memcmp(hdlr.data + 8, "soun", 4)) return false;
  if (!find(mdia, "mdhd", mdhd) || !find(mdia, "minf", minf) || !find(minf, "stbl", stbl) || !find(stbl, "stsd", stsd) || !config(stsd)) return false;
  if (!find(stbl, "stsz", _sizes) || _sizes.len < 12 || !find(stbl, "stsc", _map) || _map.len < 20) return false;
  _wide = !find(stbl, "stco", _chunks);
  if (_wide && !find(stbl, "co64", _chunks)) return false;
  if (_chunks.len < 8) return false;
  _fixed = be(_sizes.data + 4, 4);
  _frames = be(_sizes.data + 8, 4);
  if (_fixed == 0 && _frames > (_sizes.len - 12) / 4) _frames = (_sizes.len - 12) / 4;
  if (_frames > 1000000) return false;
  uint32_t scale = 0, length = 0;
  if (mdhd.len >= 20 && mdhd.data[0] == 0) { scale = be(mdhd.data + 12, 4); length = be(mdhd.data + 16, 4); }
  else if (mdhd.len >= 32) { scale = be(mdhd.data + 20, 4); length = be(mdhd.data + 28, 4); }
  _millis = scale ? (uint64_t)length * 1000 / scale : 0;
  uint64_t all = (uint64_t)_frames * 1024 * 1000 / _rate;
  if (_millis == 0 || _millis > all + 1000) _millis = all;
  return _frames > 0;
}

bool M4aReader::open(const uint8_t* data, size_t n) {
  *this = M4aReader();
  _data = data;
  _n = n;
  Box moov;
  if (!find({ data, n }, "moov", moov)) return false;
  // the first sound track
  for (size_t i = 0; i + 8 <= moov.len; ) {
    size_t size = be(moov.data + i, 4);
    if (size < 8 || size > moov.len - i) return false;
    if (memcmp(moov.data + i + 4, "trak", 4) == 0 && track({ moov.data + i + 8, size - 8 })) return true;
    i += size;
  }
  return false;
}

bool M4aReader::next(const uint8_t*& frame, size_t& n) {
  if (_frame >= _frames) return false;
  while (_left == 0) {   // next chunk
    uint32_t chunks = be(_chunks.data + 4, 4), entries = be(_map.data + 4, 4);
    if (chunks > (_chunks.len - 8) / (_wide ? 8 : 4)) chunks = (_chunks.len - 8) / (_wide ? 8 : 4);
    if (entries > (_map.len - 8) / 12) entries = (_map.len - 8) / 12;
    if (_chunk >= chunks || entries == 0) return false;
    while (_entry + 1 < entries && be(_map.data + 8 + (_entry + 1) * 12, 4) <= _chunk + 1) _entry++;
    _left = be(_map.data + 8 + _entry * 12 + 4, 4);
    const uint8_t* c = _chunks.data + 8 + _chunk * (_wide ? 8 : 4);
    _pos = _wide ? (uint64_t)be(c, 4) << 32 | be(c + 4, 4) : be(c, 4);
    _chunk++;
  }
  n = _fixed ? _fixed : be(_sizes.data + 12 + _frame * 4, 4);
  if (_pos > _n || n > _n - _pos) return false;
  frame = _data + _pos;
  _pos += n;
  _left--;
  _frame++;
  return true;
}

// ------------------------------------------------ writing them ------------------------------------------------

#define M4A_HEAD   588    // bytes of all boxes, without the sizes and the sound

size_t m4aSize(uint32_t frames, size_t aac_len) { return M4A_HEAD + frames * 4 + aac_len; }

namespace {
struct Writer {
  uint8_t* p;
  void u8(uint8_t v) { *p++ = v; }
  void u16(uint32_t v) { u8(v >> 8); u8(v); }
  void u32(uint32_t v) { u16(v >> 16); u16(v); }
  void zero(int n) { while (n--) u8(0); }
  void text(const char* s) { while (*s) u8(*s++); }
  uint8_t* open(const char* type) { uint8_t* at = p; p += 4; text(type); return at; }
  void close(uint8_t* at) { uint32_t n = p - at; at[0] = n >> 24; at[1] = n >> 16; at[2] = n >> 8; at[3] = n; }
  void matrix() { for (int i = 0; i < 9; i++) u32(i == 8 ? 0x40000000 : i % 4 ? 0 : 0x10000); }
};
}

size_t buildM4a(uint8_t* dest, const uint8_t* aac, size_t aac_len, const uint16_t* sizes, uint32_t frames, int rate, int bitrate) {
  int index = 0;
  while (index < 12 && RATES[index] != rate) index++;
  uint32_t length = frames * 1024;
  Writer w = { dest };
  auto ftyp = w.open("ftyp");
  w.text("M4A "); w.u32(0); w.text("M4A mp42isom");
  w.close(ftyp);
  auto moov = w.open("moov");
    auto mvhd = w.open("mvhd");
    w.zero(12); w.u32(rate); w.u32(length); w.u32(0x10000); w.u16(0x100); w.zero(10); w.matrix(); w.zero(24); w.u32(2);
    w.close(mvhd);
    auto trak = w.open("trak");
      auto tkhd = w.open("tkhd");
      w.u32(7); w.zero(8); w.u32(1); w.zero(4); w.u32(length); w.zero(12); w.u16(0x100); w.zero(2); w.matrix(); w.zero(8);
      w.close(tkhd);
      auto mdia = w.open("mdia");
        auto mdhd = w.open("mdhd");
        w.zero(12); w.u32(rate); w.u32(length); w.u16(0x55C4); w.zero(2);   // language: undetermined
        w.close(mdhd);
        auto hdlr = w.open("hdlr");
        w.zero(8); w.text("soun"); w.zero(12); w.text("SoundHandler"); w.zero(1);
        w.close(hdlr);
        auto minf = w.open("minf");
          auto smhd = w.open("smhd"); w.zero(8); w.close(smhd);
          auto dinf = w.open("dinf");
            auto dref = w.open("dref"); w.zero(4); w.u32(1);
              auto url = w.open("url "); w.u32(1); w.close(url);
            w.close(dref);
          w.close(dinf);
          auto stbl = w.open("stbl");
            auto stsd = w.open("stsd"); w.zero(4); w.u32(1);
              auto mp4a = w.open("mp4a");
              w.zero(6); w.u16(1); w.zero(8); w.u16(1); w.u16(16); w.zero(4); w.u16(rate); w.zero(2);
                auto esds = w.open("esds"); w.zero(4);
                w.u8(3); w.u8(25); w.u16(1); w.u8(0);
                w.u8(4); w.u8(17); w.u8(0x40); w.u8(0x15); w.zero(3); w.u32(bitrate); w.u32(bitrate);
                w.u8(5); w.u8(2); w.u16(2 << 11 | index << 7 | 1 << 3);          // AAC-LC, mono
                w.u8(6); w.u8(1); w.u8(2);
                w.close(esds);
              w.close(mp4a);
            w.close(stsd);
            auto stts = w.open("stts"); w.zero(4); w.u32(1); w.u32(frames); w.u32(1024); w.close(stts);
            auto stsc = w.open("stsc"); w.zero(4); w.u32(1); w.u32(1); w.u32(frames); w.u32(1); w.close(stsc);
            auto stsz = w.open("stsz"); w.zero(8); w.u32(frames);
            for (uint32_t i = 0; i < frames; i++) w.u32(sizes[i]);
            w.close(stsz);
            auto stco = w.open("stco"); w.zero(4); w.u32(1); w.u32(M4A_HEAD + frames * 4); w.close(stco);
          w.close(stbl);
        w.close(minf);
      w.close(mdia);
    w.close(trak);
  w.close(moov);
  auto mdat = w.open("mdat");
  memcpy(w.p, aac, aac_len);
  w.p += aac_len;
  w.close(mdat);
  return w.p - dest;
}

}
