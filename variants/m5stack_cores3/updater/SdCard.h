#pragma once

#include <Arduino.h>
#include "DfuPackage.h"

/**
 *  The microSD card of the CoreS3. It shares its connection with the screen, so it is only used in one go: nothing may be
 *  drawn meanwhile, and the card can be taken out at any other time.
 */
namespace SdCard {
  struct Entry { bool folder; char name[96]; };

  // Folders and .zip files in a folder, sorted. \returns their number, or -1 without a card
  int list(const char* folder, Entry* dest, int max);

  // Reads a firmware file and checks it. The caller frees 'data' and package.owned[].
  // \returns nullptr, or what is wrong
  const char* load(const char* path, uint8_t*& data, DfuPackage& package);

  // The same for a file that is in memory already
  const char* check(const uint8_t* data, size_t size, DfuPackage& package);
}
