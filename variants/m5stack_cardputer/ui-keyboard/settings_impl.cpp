// Settings implementation - load/save using Preferences
#include "UITask.h"
#include <Preferences.h>
#include <M5Cardputer.h>
#include <helpers/ui/M5CardputerDisplay.h>

void UITask::loadSettings() {
    Preferences prefs;
    
    // Default values
    _brightness = 128;
    _main_color_idx = 0; // White
    _secondary_color_idx = 1; // Black
    _bt_enabled = true;
    
    // Open preferences in read-only mode
    if (!prefs.begin("ui_settings", true)) {
        DBG_SERIAL.println("Failed to open preferences");
        applyTheme();
        M5Cardputer.Display.setBrightness(_brightness);
        return;
    }
    
    // Read settings with defaults
    _brightness = prefs.getUChar("brightness", 128);
    _main_color_idx = prefs.getUChar("main_color", 0);
    _secondary_color_idx = prefs.getUChar("sec_color", 1);
    _bt_enabled = prefs.getUChar("bt_on", 1) != 0;
    _fav_channels = prefs.getUInt("fav_ch", 0);
    _snd_dm = prefs.getUChar("snd_dm", 0) != 0;
    _snd_channel = prefs.getUChar("snd_ch", 0) != 0;
    _snd_mention = prefs.getUChar("snd_men", 0) != 0;
    _snd_volume = constrain(prefs.getUChar("snd_vol", 5), 1, 10);
    
    prefs.end();
    
    // Validate
    if (_brightness > 255) _brightness = 255;
    if (_main_color_idx < 0 || _main_color_idx >= NUM_COLORS) _main_color_idx = 0;
    if (_secondary_color_idx < 0 || _secondary_color_idx >= NUM_COLORS) _secondary_color_idx = 1;
    
    DBG_SERIAL.printf("Loaded settings: brightness=%d, main=%d, sec=%d\n", 
                  _brightness, _main_color_idx, _secondary_color_idx);
    
    // Apply loaded settings
    applyTheme();
    M5Cardputer.Display.setBrightness(_brightness);
}

void UITask::saveSettings() {
    Preferences prefs;
    
    // Open preferences in write mode
    if (!prefs.begin("ui_settings", false)) {
        DBG_SERIAL.println("Failed to save settings");
        return;
    }
    
    prefs.putUChar("brightness", _brightness);
    prefs.putUChar("main_color", _main_color_idx);
    prefs.putUChar("sec_color", _secondary_color_idx);
    prefs.putUChar("bt_on", _bt_enabled ? 1 : 0);
    prefs.putUInt("fav_ch", _fav_channels);
    prefs.putUChar("snd_dm", _snd_dm ? 1 : 0);
    prefs.putUChar("snd_ch", _snd_channel ? 1 : 0);
    prefs.putUChar("snd_men", _snd_mention ? 1 : 0);
    prefs.putUChar("snd_vol", _snd_volume);
    
    prefs.end();
    
    DBG_SERIAL.printf("Saved settings: brightness=%d, main=%d, sec=%d\n", 
                  _brightness, _main_color_idx, _secondary_color_idx);
}

void UITask::applyTheme() {
    if (_main_color_idx < 0 || _main_color_idx >= NUM_COLORS) {
        _main_color_idx = 0;
    }
    if (_secondary_color_idx < 0 || _secondary_color_idx >= NUM_COLORS) {
        _secondary_color_idx = 1;
    }
    
    const ColorOption& main_color = COLORS[_main_color_idx];
    const ColorOption& secondary_color = COLORS[_secondary_color_idx];
    
    // Update DisplayDriver colors - cast to M5CardputerDisplay
    if (_display) {
        M5CardputerDisplay* m5_display = static_cast<M5CardputerDisplay*>(_display);
        m5_display->setLightColor(main_color.rgb565);
        m5_display->setDarkColor(secondary_color.rgb565);
    }
    
    DBG_SERIAL.printf("Applied colors: %s (0x%04X) on %s (0x%04X)\n", 
                  main_color.name, main_color.rgb565,
                  secondary_color.name, secondary_color.rgb565);
}
