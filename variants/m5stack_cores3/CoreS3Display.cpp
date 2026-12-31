#include "CoreS3Display.h"

ColorVal UIColor::window_bkg = rgb(11, 16, 28);
ColorVal UIColor::title_bkg = rgb(24, 32, 50);
ColorVal UIColor::title_txt = 0xFFFF;
ColorVal UIColor::primary_txt = rgb(236, 240, 248);
ColorVal UIColor::secondary_txt = rgb(140, 152, 176);
ColorVal UIColor::warning_txt = rgb(255, 184, 48);
ColorVal UIColor::popup_bkg = rgb(24, 32, 50);
ColorVal UIColor::popup_txt = 0xFFFF;
ColorVal UIColor::corp_blue = rgb(40, 120, 255);

bool CoreS3Display::begin() {
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(M5.Display.getRotation() ^ 1);   // the panel is landscape by default
  M5.Display.fillScreen(0);
  _canvas.setColorDepth(16);
  _canvas.setPsram(true);
  if (_canvas.createSprite(320, 240) == nullptr) return false;
  _canvas.setTextWrap(false);
  M5.Display.setBrightness(160);
  _on = true;
  return true;
}

void CoreS3Display::turnOn() {
  if (_on) return;
  M5.Display.wakeup();
  _on = true;
}

void CoreS3Display::turnOff() {
  if (!_on) return;
  M5.Display.sleep();
  _on = false;
}

void CoreS3Display::drawSplash() {
  // a small mesh of coloured nodes above the name
  static const int16_t n[5][2] = { {160, 52}, {104, 78}, {216, 78}, {130, 118}, {190, 118} };
  static const uint8_t link[7][2] = { {0,1}, {0,2}, {1,3}, {2,4}, {3,4}, {0,3}, {0,4} };
  static const uint16_t col[5] = { rgb(40,120,255), rgb(0,200,170), rgb(255,150,40), rgb(180,90,255), rgb(255,80,120) };
  for (auto& l : link)
    _canvas.drawWideLine(n[l[0]][0], n[l[0]][1], n[l[1]][0], n[l[1]][1], 1.5f, rgb(70, 84, 116));
  for (int i = 0; i < 5; i++) _canvas.fillSmoothCircle(n[i][0], n[i][1], i ? 11 : 15, col[i]);
  _canvas.setTextDatum(textdatum_t::top_center);
  _canvas.setTextColor(0xFFFF);
  _canvas.setFont(&fonts::DejaVu24);
  _canvas.drawString("MeshCore", 160, 150);
  _canvas.setTextColor(UIColor::secondary_txt);
  _canvas.setFont(&fonts::DejaVu12);
  _canvas.drawString("M5Stack CoreS3", 160, 184);
  _canvas.setTextDatum(textdatum_t::top_left);
}

void CoreS3Display::drawNoRadio() {
  startFrame();
  _canvas.fillSmoothCircle(160, 58, 28, rgb(230, 60, 70));
  _canvas.setTextDatum(textdatum_t::top_center);
  _canvas.setTextColor(0xFFFF);
  _canvas.setFont(&fonts::DejaVu24);
  _canvas.drawString("!", 160, 46);
  _canvas.setFont(&fonts::DejaVu18);
  _canvas.drawString("No LoRa module", 160, 100);
  _canvas.setFont(&fonts::DejaVu12);
  _canvas.setTextColor(UIColor::secondary_txt);
  _canvas.drawString("Module LoRaWAN-EU868 (M148):", 160, 136);
  _canvas.drawString("DIP switches 2, 7 and 12 ON", 160, 156);
  _canvas.drawString("MeshCore KISS modem firmware", 160, 176);
  _canvas.setTextColor(UIColor::warning_txt);
  _canvas.drawString("Trying again...", 160, 206);
  _canvas.setTextDatum(textdatum_t::top_left);
  endFrame();
}
