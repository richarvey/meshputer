#pragma once

// Sizes, colours and icons shared by UIRender.cpp and UIManage.cpp

#include "../CoreS3Display.h"

#define W            320
#define H            240
#define HEADER_H     32
#define TABS_H       44
#define ROW_H        46
#define SETTING_H    42
#define LINE_H       15
#define OSK_KEY_H    29
#define OSK_H        (4 * OSK_KEY_H)
#define BUBBLE_W     232     // widest text in a message bubble

#define BG           UIColor::window_bkg
#define TXT          UIColor::primary_txt
#define MUTED        UIColor::secondary_txt
static const uint16_t C_SURFACE = rgb(24, 32, 50);
static const uint16_t C_RAISED  = rgb(40, 51, 76);
static const uint16_t C_LINE    = rgb(34, 44, 66);
static const uint16_t C_WHITE   = 0xFFFF;
static const uint16_t C_GREEN   = rgb(56, 200, 100);
static const uint16_t C_AMBER   = rgb(255, 184, 48);
static const uint16_t C_ORANGE  = rgb(255, 130, 30);
static const uint16_t C_RED     = rgb(226, 60, 70);
static const uint16_t C_BLUE    = rgb(40, 120, 255);
static const uint16_t C_TEAL    = rgb(0, 168, 150);
static const uint16_t C_PURPLE  = rgb(140, 90, 240);
static const uint16_t C_PINK    = rgb(232, 70, 150);

static const lgfx::IFont* const SMALL = &fonts::DejaVu9;
static const lgfx::IFont* const BODY = &fonts::DejaVu12;
static const lgfx::IFont* const TITLE = &fonts::DejaVu18;

enum Icon { IC_CHAT, IC_PERSON, IC_NODE, IC_GEAR, IC_BACK, IC_SEND, IC_SEARCH, IC_MORE, IC_CLOSE, IC_CHECK, IC_PLUS, IC_APPS, IC_CAMERA, IC_MIC, IC_PLAY, IC_STOP };
