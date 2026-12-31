#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 *  A firmware package for nRF52 nodes: the .zip file made by adafruit-nrfutil, as published in the MeshCore releases.
 *
 *  The bootloader of such a node erases the firmware it has as soon as an update starts, and only finds out at the end
 *  that the new one is no good. So everything it will check, and more, is checked here first.
 *
 *  Does not depend on Arduino, so that it can be tested on a computer.
 */
class DfuPackage {
public:
  static const uint32_t MAX_FIRMWARE = 0xF4000 - 0x26000;   // flash between SoftDevice and bootloader of an nRF52840

  // Inflates raw deflate data. \returns false unless it makes exactly out_len bytes
  typedef bool (*Inflate)(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len);
  typedef void* (*Alloc)(size_t size);

  const uint8_t* init = nullptr;       // init packet (.dat)
  uint32_t init_len = 0;
  const uint8_t* firmware = nullptr;   // .bin
  uint32_t firmware_len = 0;

  // Takes a zip file in memory. The result points into 'zip', or to memory from 'alloc' for compressed files,
  // which the caller releases by freeing owned[]. \returns nullptr, or what is wrong with it
  const char* open(const uint8_t* zip, size_t len, Inflate inflate, Alloc alloc);

  uint8_t* owned[2] = {nullptr, nullptr};

  // Splits "RAK_4631_repeater-v1.19.0-a292187.zip" in board, role and version. Parts that are not there become ""
  static void parseName(const char* file, char* board, char* role, char* version, size_t size);

  enum Match { UNKNOWN, SAME, DIFFERENT };
  // Compares the board in a file name with the name a node has in update mode, such as "RAK4631_OTA"
  static Match matchBoard(const char* board, const char* device_name);

private:
  struct Entry { const uint8_t* data; uint32_t packed, size, crc; uint16_t method; };
  static bool find(const uint8_t* zip, size_t len, const char* name, Entry& e);
};
