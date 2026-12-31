#include "DfuPackage.h"
#include <ctype.h>
#include <string.h>

static uint16_t u16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t table[16], c = 0xFFFFFFFF;
  for (uint32_t i = 0; i < 16; i++) {
    table[i] = i;
    for (int k = 0; k < 4; k++) table[i] = table[i] & 1 ? table[i] >> 1 ^ 0xEDB88320 : table[i] >> 1;
  }
  while (n--) {
    c ^= *p++;
    c = c >> 4 ^ table[c & 15];
    c = c >> 4 ^ table[c & 15];
  }
  return ~c;
}

// CRC-16-CCITT, as in Nordic's crc16_compute()
static uint16_t crc16(const uint8_t* p, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) {
    c = (uint8_t)(c >> 8) | c << 8;
    c ^= *p++;
    c ^= (uint8_t)(c & 0xFF) >> 4;
    c ^= c << 8 << 4;
    c ^= (c & 0xFF) << 4 << 1;
  }
  return c;
}

bool DfuPackage::find(const uint8_t* zip, size_t len, const char* name, Entry& e) {
  if (len < 22) return false;
  // end of central directory: at the very end, unless there is a comment
  size_t end = len - 22, stop = end > 0xFFFF ? end - 0xFFFF : 0;
  while (u32(zip + end) != 0x06054b50) {
    if (end == stop) return false;
    end--;
  }
  size_t pos = u32(zip + end + 16), name_len = strlen(name);
  for (int n = u16(zip + end + 10); n > 0; n--) {
    if (pos > end || end - pos < 46 || u32(zip + pos) != 0x02014b50) return false;
    const uint8_t* h = zip + pos;
    size_t nl = u16(h + 28), skip = 46 + nl + u16(h + 30) + u16(h + 32);
    if (skip > end - pos) return false;
    if (nl == name_len && memcmp(h + 46, name, nl) == 0) {
      size_t local = u32(h + 42);
      if (local > end || end - local < 30 || u32(zip + local) != 0x04034b50) return false;
      size_t start = local + 30 + u16(zip + local + 26) + u16(zip + local + 28);
      e.method = u16(h + 10);
      e.crc = u32(h + 16);
      e.packed = u32(h + 20);
      e.size = u32(h + 24);
      if (u16(h + 8) & 1) return false;   // encrypted
      if (start > end || e.packed > end - start) return false;
      e.data = zip + start;
      return true;
    }
    pos += skip;
  }
  return false;
}

// value of a string in the manifest. Its few keys are unique, so there is no need for a real JSON parser
static bool jsonString(const char* json, const char* key, char* value, size_t size) {
  const char* p = strstr(json, key);
  if (p == nullptr) return false;
  p += strlen(key);
  while (*p && isspace((uint8_t)*p)) p++;
  if (*p++ != ':') return false;
  while (*p && isspace((uint8_t)*p)) p++;
  if (*p++ != '"') return false;
  size_t n = 0;
  while (*p && *p != '"') {
    if (*p == '\\' || n + 1 >= size) return false;
    value[n++] = *p++;
  }
  value[n] = 0;
  return *p == '"' && n > 0;
}

const char* DfuPackage::open(const uint8_t* zip, size_t len, Inflate inflate, Alloc alloc) {
  init = firmware = nullptr;
  init_len = firmware_len = 0;
  if (len < 4 || u32(zip) != 0x04034b50) return "This is not a zip file";

  Entry e;
  if (!find(zip, len, "manifest.json", e)) return "No firmware package, or damaged";
  char json[1024];
  if (e.size >= sizeof(json)) return "Its manifest is too long";
  if (e.method == 0 && e.packed == e.size) memcpy(json, e.data, e.size);
  else if (e.method != 8 || !inflate(e.data, e.packed, (uint8_t*)json, e.size)) return "The file is damaged";
  if (crc32((uint8_t*)json, e.size) != e.crc) return "The file is damaged";
  json[e.size] = 0;

  // updates of the bootloader itself are left to those who can get at the node when it goes wrong
  if (strstr(json, "\"bootloader\"") || strstr(json, "\"softdevice\"") || strstr(json, "\"softdevice_bootloader\""))
    return "This is a bootloader, not firmware";
  if (strstr(json, "\"application\"") == nullptr) return "There is no firmware in it";

  const char* const keys[2] = { "\"dat_file\"", "\"bin_file\"" };
  for (int i = 0; i < 2; i++) {
    char name[64];
    if (!jsonString(json, keys[i], name, sizeof(name)) || !find(zip, len, name, e)) return "A part of the firmware is missing";
    if (e.size == 0 || e.size > (i ? MAX_FIRMWARE : 512)) return i ? "Too big for an nRF52 node" : "Its init packet is not valid";
    const uint8_t* data = e.data;
    if (e.method == 8) {
      uint8_t* buf = owned[i] = (uint8_t*)alloc(e.size);
      if (buf == nullptr) return "Not enough memory";
      if (!inflate(e.data, e.packed, buf, e.size)) return "The file is damaged";
      data = buf;
    } else if (e.method != 0 || e.packed != e.size) {
      return "Its compression is not supported";
    }
    if (crc32(data, e.size) != e.crc) return "The file is damaged";
    if (i) { firmware = data; firmware_len = e.size; } else { init = data; init_len = e.size; }
  }

  // init packet: device type, revision, application version, number of SoftDevices, their ids, CRC of the firmware
  if (init_len < 14) return "Its init packet is not valid";
  size_t crc_at = 10 + 2 * (size_t)u16(init + 8);
  if (crc_at + 2 != init_len) return "Its init packet is not valid";
  if (u16(init) != 0x0052) return "Not for nodes with an nRF52";
  if (firmware_len % 4) return "The firmware is incomplete";
  if (crc16(firmware, firmware_len) != u16(init + crc_at)) return "The firmware is damaged";

  // vector table of a Cortex-M4: stack in RAM, reset handler in the firmware itself
  uint32_t stack = u32(firmware), reset = u32(firmware + 4);
  if (firmware_len < 1024 || stack <= 0x20000000 || stack > 0x20040000) return "This is not nRF52 firmware";
  if (!(reset & 1) || reset < 0x26000 || reset >= 0x27000 + firmware_len) return "This is not nRF52 firmware";
  return nullptr;
}

void DfuPackage::parseName(const char* file, char* board, char* role, char* version, size_t size) {
  board[0] = role[0] = version[0] = 0;
  const char* slash = strrchr(file, '/');
  if (slash) file = slash + 1;
  size_t n = strlen(file);
  if (n > 4 && strcasecmp(file + n - 4, ".zip") == 0) n -= 4;

  const char* v = nullptr;
  for (const char* p = file; p + 2 < file + n && !v; p++) {
    if (p[0] == '-' && p[1] == 'v' && isdigit((uint8_t)p[2])) v = p;
  }
  size_t head = v ? v - file : n;
  if (v) {
    v++;
    size_t vn = 0;
    while (v + vn < file + n && v[vn] != '-' && vn + 1 < size) vn++;
    memcpy(version, v, vn);
    version[vn] = 0;
  }
  static const char* const roles[] = { "_repeater", "_room_server", "_companion_radio", "_companion", "_sensor" };
  for (auto r : roles) {
    size_t rn = strlen(r);
    for (size_t i = 1; i + rn <= head; i++) {
      if (strncasecmp(file + i, r, rn) != 0) continue;
      size_t k = 0;
      for (; k + 1 < rn && k + 1 < size; k++) role[k] = r[k + 1] == '_' ? ' ' : r[k + 1];
      role[k] = 0;
      head = i;
      break;
    }
    if (role[0]) break;
  }
  if (head >= size) head = size - 1;
  memcpy(board, file, head);
  board[head] = 0;
}

DfuPackage::Match DfuPackage::matchBoard(const char* board, const char* device_name) {
  char a[48], b[48];
  auto squash = [](char* dest, size_t size, const char* s, size_t len) {
    size_t n = 0;
    for (size_t i = 0; i < len && n + 1 < size; i++) if (isalnum((uint8_t)s[i])) dest[n++] = tolower((uint8_t)s[i]);
    dest[n] = 0;
    return n;
  };
  size_t len = strlen(device_name);
  if (len < 5 || strcasecmp(device_name + len - 4, "_OTA") != 0) return UNKNOWN;   // "AdaDFU" and the like
  size_t na = squash(a, sizeof(a), board, strlen(board));
  size_t nb = squash(b, sizeof(b), device_name, len - 4);
  if (na < 3 || nb < 3) return UNKNOWN;
  bool same = strstr(a, b) || strstr(b, a);
  if (same && !strstr(a, "v2") != !strstr(b, "v2")) return UNKNOWN;                    // Mesh Pocket and Mesh Pocket V2
  if (!same && (strcmp(b, "xiaonrf52") == 0 || strcmp(b, "promicro") == 0)) return UNKNOWN;   // modules, other boards are made with them
  return same ? SAME : DIFFERENT;
}
