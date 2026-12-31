#pragma once

#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/MomentaryButton.h>
#include <Mesh.h>
#include <helpers/SensorManager.h>
#include <helpers/AutoDiscoverRTCClock.h>
#include <helpers/ContactInfo.h>
#include <helpers/ChannelDetails.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/MultiSerialInterface.h>
#include <helpers/CompanionNodePrefs.h>
#include <helpers/ui/AbstractUITask.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include "RadioPresets.h"

class UIScreen;

enum class MenuScreen {
    CONTACTS,
    ROOMS,
    CHANNELS,
    FAVOURITES,
    REPEATERS,
    PIN,
    CHAT,
    SETTINGS
};

// One row of a home list screen
struct HomeEntry {
    bool is_channel;
    int16_t idx;      // contact list index, or channel slot index
};
#define MAX_HOME_ENTRIES  (MAX_CONTACTS + MAX_GROUP_CHANNELS)

// Settings categories
enum class SettingsCategory {
    MAIN_MENU,      // Main settings menu with categories
    THEME,          // Brightness, Main Color, Secondary Color
    PUBLIC_INFO,    // Public user info
    RADIO_SETUP,    // Radio configuration
    OTHER,          // Other settings
    DEVICE_INFO,    // Device information
    RADIO_PRESET,   // Radio preset selection
    CONNECTIVITY,   // Bluetooth / WiFi companion interfaces
    SOUNDS          // Notification beeps
};

// Message structure for chat history
struct ChatMessage {
    char text[128];
    char from_name[32];
    char contact_or_channel[32]; // Contact name or channel name this message belongs to
    bool is_outgoing;
    bool is_channel; // true if channel message, false if contact message
    uint32_t timestamp;
};

#define MAX_CHAT_MESSAGES 100 // Increased to store more messages

// Color definitions
struct ColorOption {
    const char* name;
    uint16_t rgb565;
};

// Available colors
static const ColorOption COLORS[] = {
    {"White", 0xFFFF},
    {"Black", 0x0000},
    {"Red", 0xF800},
    {"Green", 0x07E0},
    {"Blue", 0x001F},
    {"Yellow", 0xFFE0},
    {"Cyan", 0x07FF},
    {"Magenta", 0xF81F},
    {"Orange", 0xFD20},
    {"Pink", 0xFE19},
    {"Purple", 0x8010},
    {"Brown", 0x8200},
    {"Gray", 0x8410},
    {"Light Blue", 0x051D},
    {"Light Green", 0x07F0},
    {"Dark Blue", 0x0010},
    {"Dark Green", 0x0320},
    {"Dark Red", 0x7800}
};
#define NUM_COLORS 18

class UITask : public AbstractUITask {
private:
    DisplayDriver* _display;
    SensorManager* _sensors;
    NodePrefs* _node_prefs;
    uint32_t _ble_pin;
    MenuScreen _menu_state;
    
    unsigned long _next_refresh;
    unsigned long _auto_off;
    unsigned long _screen_timeout_millis;  // Current screen timeout in ms
    bool _screen_sleeping;  // True when in light sleep mode
    bool _ignore_next_keypress;  // True to ignore next keypress (used after wake)
    bool _need_refresh;
    char _alert[128];
    unsigned long _alert_expiry;
    
    // Notification system
    char _notification_from[32];
    char _notification_text[128];
    unsigned long _notification_expiry;
    bool _has_notification;
    
    // Keyboard input buffer
    char _input_buffer[256];
    int _input_length;
    bool _input_mode;
    
    // Search filter for contact/channel lists
    char _search_filter[32];
    int _search_filter_length;
    
    // Backspace hold tracking
    unsigned long _backspace_hold_start;
    bool _backspace_was_held;
    unsigned long _last_backspace_delete; // For fast repeat deletion
    
    // Deletion tracking (to prevent repeated deletions on key hold)
    bool _delete_processed;

    // "Delete ...?" box over a list. Remembers the entry itself: the list may be re-sorted meanwhile
    bool _show_delete_confirm;
    bool _delete_yes;              // Yes is selected
    bool _delete_is_channel;
    uint8_t _delete_key[PUB_KEY_SIZE];   // public key of the contact / secret of the channel
    char _delete_name[32];
    
    // Settings icon selection
    bool _settings_selected;
    SettingsCategory _settings_category; // Current settings category
    int _settings_menu_idx; // 0 = Save, 1 = Back
    int _settings_item_idx; // Selected setting item (-1 = bottom menu, 0+ = items in category)
    int _settings_scroll_pos; // Scroll position for settings categories
    int _public_info_scroll_pos; // Scroll position for Public Info options
    int _radio_preset_scroll_pos; // Scroll position for Radio Preset list
    int _radio_setup_scroll_pos; // Scroll position for Radio Setup list
    
    // Public Info editing state
    bool _editing_name;
    bool _editing_region;   // region (default flood scope) editor, re-uses the name editor
    bool _editing_wifi_ssid; // WiFi network name editor, re-uses the name editor
    bool _editing_wifi_pwd;  // WiFi password editor, re-uses the name editor

    // Connectivity (companion interfaces)
    bool _bt_enabled;        // Bluetooth companion interface on/off (persisted with the UI settings)
    bool _wifi_dirty;        // WiFi settings changed, restart needed to apply
    int _conn_scroll_pos;    // Scroll position for Connectivity list
    bool _show_qr_code;
    char _edit_buffer[64]; // For editing name/radio params
    int _edit_buffer_length;
    
    // Radio parameter editing state
    bool _editing_frequency;
    bool _editing_bandwidth;
    bool _editing_spreading_factor;
    bool _editing_coding_rate;
    bool _editing_tx_power;
    int _manual_setup_step; // 0=frequency, 1=bandwidth, 2=SF, 3=CR, 4=TX power, -1=not in manual setup
    
    // Factory reset confirmation
    bool _show_factory_reset_confirm;
    
    // Settings values
    uint8_t _brightness; // 0-255
    int _main_color_idx; // Index into COLORS array (foreground)
    int _secondary_color_idx; // Index into COLORS array (background)
    
    MenuScreen _home_screen;   // list screen a chat was opened from
    bool _snd_dm, _snd_channel, _snd_mention;   // beep on new direct message / channel message / mention (all off by default)
    uint8_t _snd_volume;                        // 1..10
    uint32_t _fav_channels;    // favourite channels, one bit per channel slot (persisted with the UI settings)

    // List scrolling
    int _scroll_pos;
    int _selected_idx;
    
    // Currently selected contact/channel for chat
    ContactInfo _chat_contact;
    ChannelDetails _chat_channel;
    bool _chat_is_channel;
    
    // Chat message history
    ChatMessage _chat_history[MAX_CHAT_MESSAGES];
    int _chat_history_count;
    int _chat_scroll;
    int _chat_msg_scroll_index; // Index of first message to display (0 = newest)
    
    // Unread channels tracking
    bool _channel_has_unread[MAX_GROUP_CHANNELS];
    char _last_read_channel[32];
    
    void renderHomeHeader();
    void renderHomeList();
    int buildHomeList(HomeEntry* out);
    bool isFavChannel(int mesh_idx) const;
    void toggleFavourite();
    void askDeleteSelectedEntry();
    void deletePendingEntry();
    void renderDeleteConfirm();
    void renderYesNoBar(bool yes);
    void reselectHomeEntry(const HomeEntry* target);
    void showNote(const char* title, const char* text);
    void playBeep(int kind);
    bool mentionsMe(const char* text) const;
    void renderChatScreen();
    void renderPinScreen();
    void renderBatteryLevel();
    int getBattPercent();
    void renderSettingsMenu();
    void renderBottomBar();
    void renderNotification();
    
    void handleKeyPress(Keyboard_Class::KeysState& status);
    void handleNavigation(Keyboard_Class::KeysState& status);
    void sendMessage();
    void loadSettings();
    void saveSettings();
    void applyTheme();
    void addMessageToHistory(const char* from_name, const char* text, bool is_outgoing, 
                            const char* contact_or_channel, bool is_channel);
    void filterDisplayText(const char* input, char* output, int max_len);
    void wakeDisplayForMessage();
    void applyScreenTimeout();
    void sendAdvert();
    void leaveConnectivity();
    void wifiStatusText(char* dest, size_t max_len);

public:
    UITask(mesh::MainBoard* board);

    void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
               BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

    // MeshEventListener
    void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
    void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
    void onQueueSizeChanged(int offline_queue_size) override;

    // from AbstractUITask
    void loop() override;
    void notify(UIEventType t = UIEventType::none) override;

    void enterLightSleep();  // Power management: light sleep mode
    
    void showAlert(const char* msg);
    void gotoScreen(MenuScreen screen);
    void requestRefresh() { _need_refresh = true; }  // Force screen refresh
    
    uint16_t getBattMilliVolts();
    bool isButtonPressed();
    
    SensorManager* getSensors() { return _sensors; }
    NodePrefs* getNodePrefs() { return _node_prefs; }
};
