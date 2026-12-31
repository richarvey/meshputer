#include "Camera.h"
#include <M5Unified.h>
#include <driver/i2c.h>
#include <esp_camera.h>

bool Camera::begin() {
  if (_running) return true;
  camera_config_t c = {};
  c.pin_pwdn = c.pin_reset = -1;    // done by the I/O expander, M5Unified has switched it on
  c.pin_xclk = -1;                  // has its own oscillator
  c.pin_sccb_sda = 12;
  c.pin_sccb_scl = 11;
  c.pin_d0 = 39; c.pin_d1 = 40; c.pin_d2 = 41; c.pin_d3 = 42; c.pin_d4 = 15; c.pin_d5 = 16; c.pin_d6 = 48; c.pin_d7 = 47;
  c.pin_vsync = 46;
  c.pin_href = 38;
  c.pin_pclk = 45;
  c.xclk_freq_hz = 16000000;        // the driver takes this as: write to PSRAM directly. Internal memory is short
  c.ledc_timer = LEDC_TIMER_3;
  c.ledc_channel = LEDC_CHANNEL_7;
  c.pixel_format = PIXFORMAT_RGB565;
  c.frame_size = FRAMESIZE_VGA;
  c.fb_count = 2;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;

  // it is on the same I2C bus as touch, keyboard and power chip, which have to wait meanwhile
  M5.In_I2C.release();
  _running = esp_camera_init(&c) == ESP_OK;
  if (_running) {   // a fifth of the speed: at more than a quarter the PSRAM can not keep up, and parts of the picture are lost
    sensor_t* sensor = esp_camera_sensor_get();
    sensor->set_reg(sensor, 0x28, 0xFF, 0x42);
  }
  i2c_driver_delete(I2C_NUM_1);
  M5.In_I2C.begin(I2C_NUM_1, 12, 11);
  if (!_running) esp_camera_deinit();
  return _running;
}

void Camera::end() {
  if (!_running) return;
  M5.In_I2C.release();     // the driver switches the whole I2C controller off
  esp_camera_deinit();
  M5.In_I2C.begin(I2C_NUM_1, 12, 11);
  _running = false;
}

bool Camera::preview(uint16_t* dest) {
  camera_fb_t* f = _running ? esp_camera_fb_get() : nullptr;
  if (f == nullptr) return false;
  auto src = (const uint16_t*)f->buf;
  for (int y = 0; y < HEIGHT; y += 2) {
    const uint16_t* row = src + y * WIDTH + WIDTH - 2;
    for (int x = 0; x < WIDTH / 2; x++, row -= 2) *dest++ = *row;
  }
  esp_camera_fb_return(f);
  return true;
}

uint8_t* Camera::shoot(size_t max, size_t& len) {
  camera_fb_t* f = _running ? esp_camera_fb_get() : nullptr;
  if (f == nullptr) return nullptr;
  uint8_t* jpeg = nullptr;
  for (int quality = 80; ; quality -= 20) {
    len = 0;
    if (!fmt2jpg(f->buf, f->len, f->width, f->height, f->format, quality, &jpeg, &len)) { jpeg = nullptr; break; }
    if (len <= max || quality <= 40) break;
    free(jpeg);
  }
  esp_camera_fb_return(f);
  if (jpeg) {   // its buffer is larger than needed
    auto fit = (uint8_t*)ps_realloc(jpeg, len);
    if (fit) jpeg = fit;
  }
  return jpeg;
}
