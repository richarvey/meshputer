#pragma once

#include <stdint.h>

// Radio preset structure
struct RadioPreset {
    const char* name;
    float freq_mhz;
    uint8_t sf;
    float bw_khz;
    uint8_t cr;
    uint8_t path_hash_size;   // path hash size (bytes) used by this mesh, 0 = not specified (keep current)
};

// Radio presets list (community suggested settings, see docs: radio presets)
static const RadioPreset RADIO_PRESETS[] = {
    {"EU/UK (Narrow)", 869.618f, 8, 62.5f, 8, 0},
    {"EU/UK (Deprecated)", 869.525f, 11, 250.0f, 5, 0},
    {"Czech Rep (Narrow)", 869.432f, 7, 62.5f, 5, 2},
    {"Hungary", 869.618f, 7, 62.5f, 5, 2},
    {"Netherlands", 869.618f, 7, 62.5f, 5, 0},
    {"NL (Limburg)", 869.618f, 8, 62.5f, 8, 2},
    {"Portugal 868", 869.618f, 7, 62.5f, 6, 2},
    {"Slovakia", 869.618f, 7, 62.5f, 5, 2},
    {"Switzerland", 869.618f, 8, 62.5f, 8, 0},
    {"USA", 910.525f, 7, 62.5f, 5, 0},
    {"USA: SoCal", 927.875f, 7, 62.5f, 5, 3},
    {"Canada", 910.525f, 7, 62.5f, 5, 3},
    {"Costa Rica", 910.525f, 11, 125.0f, 5, 0},
    {"Brazil", 923.125f, 8, 62.5f, 8, 0},
    {"Australia", 915.800f, 10, 250.0f, 5, 2},
    {"Australia (Narrow)", 916.575f, 7, 62.5f, 7, 2},
    {"Australia (Mid)", 915.075f, 9, 125.0f, 5, 2},
    {"Australia: SA, WA", 923.125f, 8, 62.5f, 8, 2},
    {"Australia: QLD", 923.125f, 8, 62.5f, 5, 2},
    {"New Zealand (Nrrw)", 917.375f, 7, 62.5f, 5, 2},
    {"NZ (Gisborne)", 917.375f, 11, 250.0f, 5, 1},
    {"Thailand", 921.000f, 7, 62.5f, 5, 0},
    {"Vietnam (Narrow)", 920.250f, 8, 62.5f, 5, 0},
    {"Vietnam (Deprec.)", 920.250f, 11, 250.0f, 5, 0}
};
#define NUM_RADIO_PRESETS ((int)(sizeof(RADIO_PRESETS) / sizeof(RADIO_PRESETS[0])))
