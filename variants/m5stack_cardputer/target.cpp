#include <Arduino.h>
#include "target.h"

M5CardputerBoard board;

static SPIClass spi;
RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_1, P_LORA_RESET, P_LORA_BUSY, spi, SPISettings());

// RF switch control pins (only for modules with external RF switch like DX-LR30)
// Support both old (P_LORA_*) and new (SX126X_*) naming conventions
#if defined(SX126X_RXEN)
  static const int RXEN_PIN = SX126X_RXEN;
#elif defined(P_LORA_RXEN)
  static const int RXEN_PIN = P_LORA_RXEN;
#else
  static const int RXEN_PIN = -1;  // Not used
#endif

#if defined(SX126X_TXEN)
  static const int TXEN_PIN = SX126X_TXEN;
#elif defined(P_LORA_TXEN)
  static const int TXEN_PIN = P_LORA_TXEN;
#else
  static const int TXEN_PIN = -1;  // Not used
#endif

WRAPPER_CLASS radio_driver(radio, board);

ESP32RTCClock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);

#if ENV_INCLUDE_GPS
  // Cap LoRa-1262 GPS (ATGM336H-6N) on Serial1: pins/baud come from PIN_GPS_RX, PIN_GPS_TX, GPS_BAUD_RATE
  #include <helpers/sensors/MicroNMEALocationProvider.h>
  NmeaGpsDriver gps_driver(Serial1);
  MicroNMEALocationProvider nmea(gps_driver, &rtc_clock);
  EnvironmentSensorManager sensors = EnvironmentSensorManager(nmea);
#else
  EnvironmentSensorManager sensors;
#endif

#ifdef DISPLAY_CLASS
  DISPLAY_CLASS display;
  MomentaryButton user_btn(PIN_USER_BTN, 1000, true);
  UITask ui_task(&board);
#endif

#ifndef LORA_CR
  #define LORA_CR      5
#endif

bool radio_init() {
  fallback_clock.begin();
  rtc_clock.begin(Wire);
  
  // Hardware reset sequence for LoRa module
  // This ensures proper initialization even if module is connected after power-on
  pinMode(P_LORA_RESET, OUTPUT);
  digitalWrite(P_LORA_RESET, LOW);   // Assert reset
  delay(10);                          // Hold for 10ms
  digitalWrite(P_LORA_RESET, HIGH);  // Release reset
  delay(100);                         // Wait for module to boot (SX1262 needs ~50ms)
  
  // Configure RF switch pins only if using external RF switch (DX-LR30)
  // Support both old (P_LORA_*) and new (SX126X_*) naming conventions
  #if defined(SX126X_RXEN) && defined(SX126X_TXEN)
    DBG_SERIAL.println("[LoRa] Configuring external RF switch (DX-LR30)");
    pinMode(RXEN_PIN, OUTPUT);
    pinMode(TXEN_PIN, OUTPUT);
    digitalWrite(RXEN_PIN, LOW);
    digitalWrite(TXEN_PIN, LOW);
    
    // Set RF switch control function
    radio.setRfSwitchPins(RXEN_PIN, TXEN_PIN);
    DBG_SERIAL.printf("[LoRa] RF switch pins: RXEN=%d, TXEN=%d\n", RXEN_PIN, TXEN_PIN);
  #elif defined(P_LORA_RXEN) && defined(P_LORA_TXEN)
    DBG_SERIAL.println("[LoRa] Configuring external RF switch (legacy P_LORA naming)");
    pinMode(RXEN_PIN, OUTPUT);
    pinMode(TXEN_PIN, OUTPUT);
    digitalWrite(RXEN_PIN, LOW);
    digitalWrite(TXEN_PIN, LOW);
    
    // Set RF switch control function
    radio.setRfSwitchPins(RXEN_PIN, TXEN_PIN);
    DBG_SERIAL.printf("[LoRa] RF switch pins: RXEN=%d, TXEN=%d\n", RXEN_PIN, TXEN_PIN);
  #else
    // No external RF switch - DIO2 handles it (Cap LoRa868)
    DBG_SERIAL.println("[LoRa] Using DIO2 for RF switch (Cap LoRa868)");
  #endif
  
  DBG_SERIAL.println("[LoRa] Initializing SX1262...");
  bool init_result = radio.std_init(&spi);
  
  if (init_result) {
    DBG_SERIAL.println("[LoRa] SX1262 initialized successfully");
    // Configure PA for Cap LoRa868 with MAX2659 amplifier
    // PA config: paDutyCycle=0x04, hpMax=0x07, deviceSel=0x00 (SX1262), paLut=0x01
    DBG_SERIAL.println("[LoRa] Configuring PA for Cap LoRa868 (MAX2659)");
    int16_t pa_result = radio.setPaConfig(0x04, 0x07, 0x00, 0x01);
    if (pa_result == 0) {
      DBG_SERIAL.println("[LoRa] PA configured successfully");
    } else {
      DBG_SERIAL.printf("[LoRa] PA config failed: %d\n", pa_result);
    }
  } else {
    DBG_SERIAL.println("[LoRa] ERROR: SX1262 initialization failed!");
  }
  
  return init_result;
}

uint32_t radio_get_rng_seed() {
  return radio.random(0x7FFFFFFF);
}

void radio_set_params(float freq, float bw, uint8_t sf, uint8_t cr) {
  radio.setFrequency(freq);
  radio.setSpreadingFactor(sf);
  radio.setBandwidth(bw);
  radio.setCodingRate(cr);
}

void radio_set_tx_power(int8_t dbm) {
  DBG_SERIAL.printf("[LoRa] Setting TX power to %d dBm\n", dbm);
  int16_t result = radio.setOutputPower(dbm);
  if (result == 0) {
    DBG_SERIAL.printf("[LoRa] TX power set successfully to %d dBm\n", dbm);
  } else {
    DBG_SERIAL.printf("[LoRa] TX power set failed: %d\n", result);
  }
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng);  // create new random identity
}
