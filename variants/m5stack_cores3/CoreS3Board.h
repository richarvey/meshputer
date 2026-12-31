#pragma once

#include <Arduino.h>
#include <M5Unified.h>
#include <helpers/ESP32Board.h>
#include "BaseCharger.h"

class CoreS3Board : public ESP32Board {
  BaseCharger _base_charger;
public:
  void begin() {
    ESP32Board::begin();

    auto cfg = M5.config();
    cfg.serial_baudrate = 0;       // USB serial belongs to the companion protocol
    cfg.output_power = true;       // 5V to the M5-Bus: powers the LoRa module
    cfg.internal_imu = false;
    cfg.internal_mic = false;
    M5.begin(cfg);
    M5.Power.setExtOutput(true);
  }

  // 0 = no battery fitted
  uint16_t getBattMilliVolts() override {
    // the voltage reading floats when there is none, so ask the power chip (AXP2101 status 1, bit 3)
    if (!(M5.Power.Axp2101.readRegister8(0x00) & 0x08)) return 0;
    int mv = M5.Power.getBatteryVoltage();
    return mv > 2500 ? mv : 0;
  }

  enum PowerState : uint8_t { ON_BATTERY, PLUGGED_IN, CHARGING, CHARGED, ON_BASE_CHARGER };
  // of the battery, ON_BATTERY if there is none. Call once per second, the magnetic charger is recognised over time
  PowerState getPowerState() {
    uint8_t s = M5.Power.Axp2101.readRegister8(0x00);   // AXP2101 status 1: bit 5 = USB power good, bit 3 = battery present
    if ((s & 0x28) == 0x08) {   // battery, no USB
      int mv = 0;
      for (int i = 0; i < 4; i++) mv += M5.Power.getBatteryVoltage();
      return _base_charger.update(mv / 4) ? ON_BASE_CHARGER : ON_BATTERY;
    }
    _base_charger.reset();
    if ((s & 0x28) != 0x28) return ON_BATTERY;
    if (M5.Power.Axp2101.isCharging()) return CHARGING;
    return (M5.Power.Axp2101.readRegister8(0x01) & 7) == 4 ? CHARGED : PLUGGED_IN;   // status 2, bits 2-0: 4 = charge done
  }

  const char* getManufacturerName() const override { return "M5Stack CoreS3"; }
};

// Sets itself from the internet (NTP) whenever WiFi is connected, and keeps the CoreS3's battery-backed clock
// in step, so the time survives a power cycle
class CoreS3Clock : public ESP32RTCClock {
public:
  void begin();
  void setCurrentTime(uint32_t time) override;
  void tick() override;
private:
  bool _ntp_started = false;
};
