#pragma once

#include <M5Unified.h>
#include <helpers/ui/DisplayDriver.h>

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

/** 320x240 colour screen, drawn off-screen (in PSRAM) and shown in one go by endFrame(), so nothing flickers */
class CoreS3Display : public DisplayDriver {
  M5Canvas _canvas;
  ColorVal _color = 0xFFFF;
  bool _on = false;
public:
  CoreS3Display() : DisplayDriver(320, 240), _canvas(&M5.Display) { }

  bool begin();
  M5Canvas& canvas() { return _canvas; }
  void drawSplash();
  void drawNoRadio();
  void setBrightness(uint8_t b) { M5.Display.setBrightness(b); }

  bool isOn() override { return _on; }
  void turnOn() override;
  void turnOff() override;
  void clear() override { _canvas.fillScreen(0); }
  void startFrame(ColorVal bkg = UIColor::window_bkg) override { _canvas.clearClipRect(); _canvas.fillScreen(bkg); }
  void setTextSize(int sz) override { _canvas.setFont(sz > 1 ? &fonts::DejaVu18 : &fonts::DejaVu12); }
  void setColor(ColorVal c) override { _color = c; _canvas.setTextColor(c); }
  void setCursor(int x, int y) override { _canvas.setCursor(x, y); }
  void print(const char* str) override { _canvas.print(str); }
  void fillRect(int x, int y, int w, int h) override { _canvas.fillRect(x, y, w, h, _color); }
  void drawRect(int x, int y, int w, int h) override { _canvas.drawRect(x, y, w, h, _color); }
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override { _canvas.drawBitmap(x, y, bits, w, h, _color); }
  uint16_t getTextWidth(const char* str) override { return _canvas.textWidth(str); }
  void endFrame() override { _canvas.pushSprite(0, 0); }
};
