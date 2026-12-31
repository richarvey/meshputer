#include "Voice.h"
#include <M5Unified.h>
#include <impl/esp_aac_enc.h>
#include <impl/esp_aac_dec.h>

#define OUT_SIZE     1536        // of one frame, more than AAC allows for one channel
#define MAX_GAIN     12.0f       // the microphone is quiet
#define CHANNEL      0           // of the speaker

using bitchat::M4aReader;

void Voice::free() {
  ::free(_pcm); ::free(_aac); ::free(_sizes);
  _pcm = nullptr;
  _aac = nullptr;
  _sizes = nullptr;
  _state = IDLE;
}

// ------------------------------------------------ recording ------------------------------------------------

bool Voice::record() {
  stop();
  cancel();
  _pcm = (int16_t*)ps_malloc(REC_BUFFERS * REC_FRAMES * FRAME * 2);
  _aac = (uint8_t*)ps_malloc(BITRATE / 8 * (MAX_SECONDS + 4) + OUT_SIZE);
  _sizes = (uint16_t*)ps_malloc((MAX_FRAMES + 8) * 2);
  esp_aac_enc_config_t c = ESP_AAC_ENC_CONFIG_DEFAULT();
  c.sample_rate = RATE;
  c.channel = 1;
  c.bitrate = BITRATE;
  c.adts_used = false;
  if (!_pcm || !_aac || !_sizes || esp_aac_enc_open(&c, sizeof(c), &_codec) != ESP_AUDIO_ERR_OK) { free(); return false; }
  _started = _done = _frames = _aac_len = 0;
  _level = 0;
  _gain = MAX_GAIN / 2;
  M5.Speaker.end();
  if (!M5.Mic.begin()) { esp_aac_enc_close(_codec); free(); return false; }
  _state = RECORDING;
  capture();
  return true;
}

void Voice::capture() {
  const int n = REC_FRAMES * FRAME;
  while (_state == RECORDING && M5.Mic.isRecording() < 2 && _started - _done < REC_BUFFERS) {
    if (_started * REC_FRAMES >= MAX_FRAMES) { _state = FULL; break; }
    if (!M5.Mic.record(_pcm + (_started % REC_BUFFERS) * n, n, RATE)) break;
    _started++;
  }
}

void Voice::encode(bool all) {
  const int n = REC_FRAMES * FRAME;
  while (_done < _started - min<uint32_t>(M5.Mic.isRecording(), _started)) {
    int16_t* pcm = _pcm + (_done % REC_BUFFERS) * n;
    int64_t sum = 0, power = 0;
    for (int i = 0; i < n; i++) { sum += pcm[i]; power += (int32_t)pcm[i] * pcm[i]; }
    float rms = sqrtf(max(0.0f, (float)(power / n) - (float)(sum / n) * (sum / n)));
    _level = constrain((int)(20 * log10f(rms + 1) * 1.7f - 45), 0, 100);
    for (int f = 0; f < REC_FRAMES; f++) {
      // louder, but nothing above 80%: down at once, up slowly
      int16_t* p = pcm + f * FRAME;
      int peak = 1;
      for (int i = 0; i < FRAME; i++) peak = max(peak, abs((int)p[i]));
      float gain = min(MAX_GAIN, 26000.0f / peak);
      if (gain > _gain) gain = min(gain, _gain * 1.05f);
      for (int i = 0; i < FRAME; i++) p[i] = constrain((int)(p[i] * (_gain + (gain - _gain) * min(i, 128) / 128)), -32767, 32767);
      _gain = gain;
      esp_audio_enc_in_frame_t in = { (uint8_t*)(pcm + f * FRAME), FRAME * 2 };
      esp_audio_enc_out_frame_t out = {};
      out.buffer = _aac + _aac_len;
      out.len = OUT_SIZE;
      if (esp_aac_enc_process(_codec, &in, &out) != ESP_AUDIO_ERR_OK || out.encoded_bytes == 0) continue;
      if (_aac_len + out.encoded_bytes > (size_t)BITRATE / 8 * (MAX_SECONDS + 4)) continue;
      _sizes[_frames++] = out.encoded_bytes;
      _aac_len += out.encoded_bytes;
    }
    _done++;
    if (!all) break;
  }
}

uint32_t Voice::recorded() const { return (uint64_t)_done * REC_FRAMES * FRAME * 1000 / RATE; }

uint8_t* Voice::finish(size_t& len) {
  len = 0;
  if (!recording()) return nullptr;
  _state = FULL;
  for (uint32_t t = millis(); M5.Mic.isRecording() && millis() - t < 400; ) delay(5);   // what has just been said
  encode(true);
  M5.Mic.end();
  esp_aac_enc_close(_codec);
  uint8_t* file = _frames ? (uint8_t*)ps_malloc(bitchat::m4aSize(_frames, _aac_len)) : nullptr;
  if (file) len = bitchat::buildM4a(file, _aac, _aac_len, _sizes, _frames, RATE, BITRATE);
  free();
  return file;
}

void Voice::cancel() {
  if (!recording()) return;
  M5.Mic.end();
  esp_aac_enc_close(_codec);
  free();
}

// ------------------------------------------------ playing ------------------------------------------------

bool Voice::play(const uint8_t* file, size_t n) {
  stop();
  cancel();
  if (!_file.open(file, n)) return false;
  esp_aac_dec_cfg_t c = ESP_AAC_DEC_CONFIG_DEFAULT();
  c.sample_rate = _file.sampleRate();
  c.channel = _file.channels();
  c.no_adts_header = true;
  c.aac_plus_enable = _file.plus();
  _pcm = (int16_t*)ps_malloc(PLAY_BUFFERS * PLAY_SIZE * 2);
  if (!_pcm || esp_aac_dec_open(&c, sizeof(c), &_codec) != ESP_AUDIO_ERR_OK) { free(); return false; }
  _buffer = 0;
  _samples = 0;
  _end = 0;
  _last = false;
  _state = PLAYING;
  _start = millis();
  return true;
}

void Voice::feed() {
  if (_end) {
    if (M5.Speaker.isPlaying(CHANNEL) == 0) stop();
    return;
  }
  if (M5.Speaker.isPlaying(CHANNEL) >= 2) return;
  int16_t* pcm = _pcm + _buffer * PLAY_SIZE;
  int n = 0, bad = 0;
  const uint8_t* frame;
  size_t len;
  while (n + 4096 <= PLAY_SIZE) {
    if (!_file.next(frame, len)) { _last = true; break; }
    esp_audio_dec_in_raw_t in = {};
    in.buffer = (uint8_t*)frame;
    in.len = len;
    esp_audio_dec_out_frame_t out = {};
    out.buffer = (uint8_t*)(pcm + n);
    out.len = (PLAY_SIZE - n) * 2;
    esp_audio_dec_info_t info = {};
    if (esp_aac_dec_decode(_codec, &in, &out, &info) != ESP_AUDIO_ERR_OK) { if (++bad > 20) { _last = true; break; } continue; }
    if (info.sample_rate) { _rate = info.sample_rate; _stereo = info.channel == 2; }
    n += out.decoded_size / 2;
  }
  if (n && _rate) {
    M5.Speaker.playRaw(pcm, n, _rate, _stereo, 1, CHANNEL, false);
    _samples += _stereo ? n / 2 : n;
    _buffer = (_buffer + 1) % PLAY_BUFFERS;
  }
  if (_last) _end = millis() | 1;
}

uint32_t Voice::played() const { return _state == PLAYING ? min<uint32_t>(millis() - _start, _file.millis()) : 0; }

void Voice::stop() {
  if (_state != PLAYING) return;
  M5.Speaker.stop();
  for (uint32_t t = millis(); M5.Speaker.isPlaying() && millis() - t < 200; ) delay(2);   // still reads the buffers
  esp_aac_dec_close(_codec);
  free();
}

void Voice::loop() {
  if (recording()) { encode(false); capture(); }
  else if (_state == PLAYING) feed();
}
