#pragma once

#include <stdint.h>

/**
 *  Notices the magnetic charger of the Faces Bottom3 base. The base has its own charger chip (TP4057), whose status
 *  pins are not connected, so the battery voltage is all there is to go by: it steps up by about 50 mV when the
 *  charger is attached, and down again when it is removed. Screen, LEDs and radio move it by less than 20 mV.
 *
 *  Not noticed: a charger that was already attached when the device was switched on or USB was unplugged.
 */
class BaseCharger {
  static const int WINDOW = 20;    // seconds in which the step up has to happen, a resting battery recovers slowly
  static const int STEP_UP = 32, STEP_DOWN = 32;   // mV
  int16_t _recent[5] = {0}, _hist[WINDOW] = {0};
  int _num_recent = 0, _num_hist = 0, _above = 0;
  int16_t _peak = 0;
  bool _attached = false;

public:
  bool isAttached() const { return _attached; }

  void reset(bool attached = false) {
    _num_recent = _num_hist = _above = _peak = 0;
    _attached = attached;
  }

  // once per second, while on battery
  bool update(int mv) {
    for (int i = 0; i < 4; i++) _recent[i] = _recent[i + 1];
    _recent[4] = mv;
    if (_num_recent < 5 && ++_num_recent < 5) return _attached;
    int lo = mv, hi = mv, sum = 0;
    for (int r : _recent) { sum += r; if (r < lo) lo = r; if (r > hi) hi = r; }
    int v = (sum - lo - hi) / 3;   // average without the extremes: sending takes a gulp of power

    if (_attached) {
      if (v > _peak) _peak = v;
      if (v <= _peak - STEP_DOWN) reset();   // or the battery has run down since: wrong guesses do not last
      return _attached;
    }
    bool above = false;
    for (int i = 0; i < _num_hist; i++) above |= v >= _hist[i] + STEP_UP;
    _above = above ? _above + 1 : 0;
    if (_above == 3) { _attached = true; _peak = v; return true; }
    if (_num_hist == WINDOW) {
      for (int i = 1; i < WINDOW; i++) _hist[i - 1] = _hist[i];
      _num_hist--;
    }
    _hist[_num_hist++] = v;
    return false;
  }
};
