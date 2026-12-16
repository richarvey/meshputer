#include "M5CardputerDisplay.h"

// Implementation file for M5CardputerDisplay
// Most functionality is inline in the header for efficiency

// Color scheme (RGB565). primary_txt / window_bkg are replaced at runtime by the selected theme.
ColorVal UIColor::window_bkg = TFT_BLACK;
ColorVal UIColor::title_bkg = TFT_BLACK;
ColorVal UIColor::title_txt = TFT_WHITE;
ColorVal UIColor::primary_txt = TFT_WHITE;
ColorVal UIColor::secondary_txt = 0x8410;  // mid-gray
ColorVal UIColor::warning_txt = TFT_YELLOW;
ColorVal UIColor::popup_bkg = TFT_BLACK;
ColorVal UIColor::popup_txt = TFT_WHITE;
ColorVal UIColor::corp_blue = 0x001A;
