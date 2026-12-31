#include "SdCard.h"
#include <M5Unified.h>
#include <SD.h>
#include <SPI.h>
#include <algorithm>
#include <esp32s3/rom/miniz.h>

#define PIN_CS     4
#define PIN_SCK    36
#define PIN_MISO   35      // also tells the screen data from commands, M5GFX switches it over
#define PIN_MOSI   37
#define MAX_ZIP    (2 * 1024 * 1024)

namespace {
  // NOTE: never SPI.end(): the screen would lose its connection too
  struct Mounted {
    bool ok = false;
    Mounted() {
      M5.Display.waitDisplay();
      SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_CS);
      ok = SD.begin(PIN_CS, SPI, 25000000) || SD.begin(PIN_CS, SPI, 4000000);
      if (ok && SD.cardType() == CARD_NONE) ok = false;
    }
    ~Mounted() { SD.end(); }
  };

  void* allocate(size_t size) { return ps_malloc(size); }

  bool inflate(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
    auto d = (tinfl_decompressor*)malloc(sizeof(tinfl_decompressor));   // 11 KB
    if (d == nullptr) return false;
    tinfl_init(d);
    size_t used = in_len, made = out_len;
    tinfl_status s = tinfl_decompress(d, in, &used, out, out, &made, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    return s == TINFL_STATUS_DONE && made == out_len;
  }
}

int SdCard::list(const char* folder, Entry* dest, int max) {
  Mounted card;
  if (!card.ok) return -1;
  File dir = SD.open(folder);
  if (!dir || !dir.isDirectory()) return 0;
  int n = 0;
  for (int looked = 0; n < max && looked < 2000; looked++) {
    boolean is_dir = false;
    String path = dir.getNextFileName(&is_dir);
    if (path.length() == 0) break;
    const char* name = path.c_str() + path.lastIndexOf('/') + 1;
    size_t len = strlen(name);
    if (name[0] == '.' || len >= sizeof(dest->name) || strcmp(name, "System Volume Information") == 0) continue;
    if (!is_dir && (len < 5 || strcasecmp(name + len - 4, ".zip") != 0)) continue;
    dest[n].folder = is_dir;
    strcpy(dest[n++].name, name);
  }
  dir.close();
  std::sort(dest, dest + n, [](const Entry& a, const Entry& b) {
    return a.folder != b.folder ? !a.folder : strcasecmp(a.name, b.name) < 0;   // files first: that is what is looked for
  });
  return n;
}

const char* SdCard::load(const char* path, uint8_t*& data, DfuPackage& package) {
  size_t size = 0;
  data = nullptr;
  {
    Mounted card;
    if (!card.ok) return "The SD card cannot be read";
    File f = SD.open(path);
    if (!f) return "The file cannot be opened";
    size = f.size();
    const char* error = nullptr;
    if (size > MAX_ZIP) error = "Too big for a repeater";
    else if (size < 100) error = "The file is empty";
    else if ((data = (uint8_t*)allocate(size)) == nullptr) error = "Not enough memory";
    for (size_t at = 0; !error && at < size; ) {
      size_t n = f.read(data + at, std::min<size_t>(size - at, 16384));
      if (n == 0 || n > size - at) error = "The SD card cannot be read";
      else at += n;
    }
    f.close();
    if (error) return error;
  }
  return check(data, size, package);
}

const char* SdCard::check(const uint8_t* data, size_t size, DfuPackage& package) { return package.open(data, size, inflate, allocate); }
