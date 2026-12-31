#pragma once

#include <helpers/ui/AbstractUITask.h>
#include <helpers/BaseChatMesh.h>
#include "../CoreS3Display.h"
#include "../CoreS3Keyboard.h"
#include "../CoreS3Leds.h"
#include "../media/Camera.h"
#include "../media/Voice.h"
#include "../bitchat/BleLinks.h"
#include "../updater/BleUpdater.h"
#include "../updater/SdCard.h"

/**
 *  Touch and colour UI for the M5Stack CoreS3 (320x240), also usable from the Faces keyboard.
 *
 *  Drawing is immediate mode: render() (UIRender.cpp) paints the whole frame and registers a Zone for everything
 *  that can be tapped, touch handling (UITask.cpp) looks up the zone under the finger.
 */

#define UI_MAX_MESSAGES   200
#define MESSAGE_LIGHT     0x0030FF   // blue
#define UI_TEXT_LEN       (MAX_TEXT_LEN + 1)

// a contact or a channel that messages belong to
struct Conv {
  bool is_channel = false;
  uint8_t type = 0;        // ADV_TYPE_*, contacts only
  uint8_t key[6] = {0};    // start of the public key / channel secret
  char name[32] = {0};     // plain ASCII
  bool operator==(const Conv& o) const { return is_channel == o.is_channel && memcmp(key, o.key, sizeof(key)) == 0; }
};

struct ChatMessage {
  Conv conv;
  char from[32];           // sender, incoming channel messages only. Plain ASCII, for display
  char from_name[32];      // the same as sent, for replies and to find the contact
  char text[UI_TEXT_LEN];
  uint32_t time;           // our clock
  uint32_t ack;            // expected ACK of an outgoing direct message
  int16_t height;          // layout cache, 0 = not measured yet
  int8_t snr4;
  uint8_t hops;            // 0xFF = direct route
  bool outgoing, failed, delivered, unread;
};

struct ListEntry {
  Conv conv;
  int16_t channel_idx;
  bool fav;
  uint8_t unread;
  uint8_t hops;            // 0xFF = no known path
  uint32_t last_msg;       // time of the last message, 0 = none
  uint32_t heard;
  int16_t msg;             // index of the last message, -1 = none
};

// a repeater, room server or sensor being managed, see UIManage.cpp
struct ManagedNode {
  Conv node;
  bool in, admin;            // logged in / as admin
  enum : uint8_t { IDLE, LOGIN, STATUS, COMMAND } waiting;
  uint32_t until, shown;     // when to give up, seconds left as last drawn
  uint8_t tag;               // of the last command: sent along and repeated in the reply
  bool tag_open;             // not answered yet
  int8_t item;               // setting the last command was about, or -1
  bool setting;              // ... and it was to change it
  bool has_status;
  uint32_t status_at;        // our clock
  uint16_t batt_mv;
  int16_t noise, rssi, snr4;
  uint32_t recv, sent, air_secs, up_secs;
  char values[12][32];       // of the settings, "" = not asked yet
  char new_value[64];
  char note[64];             // what went wrong last
};

// new firmware for a repeater, see UIApps.cpp
struct FirmwareUpdate {
  static const int MAX_FILES = 100;
  enum : uint8_t { FILES, NODES, READY, RUN } step;
  char folder[160];
  SdCard::Entry* files;
  int num_files;
  bool no_card, no_radio;
  char note[32];             // shown instead of the screen while the SD card is read
  // the chosen file
  uint8_t* zip;
  DfuPackage package;        // parts of it, points into zip
  char file[96], board[48], role[48], version[48];
  // nodes in update mode
  BleUpdater::Device nodes[BleUpdater::MAX_DEVICES], target;
  int num_nodes;
  bool known;                // mac and mac_name are those of a node put in update mode from here
  uint8_t mac[6];
  char mac_name[32];
  // as last seen by the UI
  BleUpdater::Phase phase;
  uint32_t sent, seconds;
  bool erased;
  const char* error;
  bool bluetooth;            // lent to the updater
  bool fake;                 // for test pictures
  uint32_t next, drawn;
};

// a picture or voice message
struct BitchatMedia {
  enum Kind : uint8_t { PHOTO, VOICE, OTHER } kind;
  uint8_t* data;                // nullptr = forgotten, to make room for newer ones
  size_t len;
  M5Canvas* small;              // the picture as shown in the chat
  uint32_t millis;              // length of a voice message
};

struct BitchatMessage {
  bitchat::PeerID chat, from;   // chat: the other person, or all 0xFF for everybody
  char name[24], text[241];     // plain ASCII
  uint32_t time;
  uint32_t ref;                 // to hear about its delivery
  int16_t height;               // layout cache, 0 = not measured yet
  uint8_t state;                // Mesh::Delivery
  BitchatMedia* media;          // text describes it then
  bool outgoing, unread;
};

// see UIBitchat.cpp. All of it stays in memory only, apart from identity, name and settings
struct Bitchat {
  bitchat::Mesh* mesh;
  BleLinks* links;
  BitchatMessage* msgs;
  int num_msgs;
  bool ready;                   // the mesh has its identity
  bool bluetooth;               // lent to bitchat
  bool background;              // setting: keep running
  bool person_me;               // the fingerprint shown is our own
  char nick[16];
  char input[241];
  bitchat::PeerID chat, picked;
  char chat_name[24];
  uint8_t rows[bitchat::Mesh::MAX_PEERS];
  int num_rows;
  uint32_t next, second, second_at;

  // the picture being viewed, or just taken
  M5Canvas* view;
  uint8_t* shot;                // taken, not sent yet
  size_t shot_len;
  uint32_t camera_at;           // when to start it
  const uint8_t* playing;       // data of the voice message
  int scroll;                   // of the chat, while a picture is open
};

struct LogLine { char text[UI_TEXT_LEN]; bool ours; };
#define UI_MAX_LOG   60

enum class Screen : uint8_t { HOME, CHAT, EDIT, PICK, QR, INFO, MANAGE, CONSOLE, APPS, UPDATE, BITCHAT, BC_CHAT, BC_SETTINGS, BC_CAMERA, BC_PHOTO, BC_PERSON };
enum class Tab : uint8_t { CHATS, CONTACTS, NODES, SETTINGS };
enum class Modal : uint8_t { NONE, SHEET, CONFIRM, MESSAGE };

// what a tap on a zone does
enum Act : uint8_t {
  A_NONE, A_TAB, A_ROW, A_BACK, A_SEND, A_FIELD, A_KEY, A_SETTING, A_PICK, A_SLIDER, A_SHEET, A_MORE, A_SEARCH,
  A_SAVE, A_DISMISS, A_CONFIRM, A_TOAST, A_MESSAGE, A_REPLY, A_DIRECT, A_CANCEL_REPLY, A_ADD_CHANNEL, A_MANAGE,
  A_APPS, A_APP, A_UPDATE, A_BITCHAT
};

enum Setting : uint8_t {
  S_ADVERT, S_ADVERT_FLOOD, S_QR, S_NAME, S_PRESET, S_TX_POWER, S_REGION, S_BLUETOOTH, S_WIFI, S_SSID, S_PASSWORD,
  S_RESTART, S_BRIGHTNESS, S_ACCENT, S_TIMEOUT, S_TIMEZONE, S_SND_DM, S_SND_CHANNEL, S_SND_MENTION, S_VOLUME, S_LEDS, S_INFO,
  S_CHANNEL, S_CH_HASHTAG, S_CH_JOIN, S_CH_KEY, S_CH_CREATE,   // steps of adding a channel, not in the settings list
  S_M_PASSWORD, S_M_VALUE, S_M_REBOOT, S_M_OTA, S_M_REPEAT,    // managing another node
  S_U_START,                                                   // updating the firmware of a node
  S_BC_NICK, S_BC_ERASE,                                       // bitchat
  S_FACTORY_RESET
};

// arguments of A_BITCHAT. Rows of the list are counted from 0, messages from B_MESSAGE
enum BitchatAct : int16_t { B_SETTINGS = 200, B_PERSON, B_REPLY, B_DIRECT, B_NICK, B_BACKGROUND, B_ME, B_ERASE, B_CAMERA, B_MIC, B_SHOOT, B_AGAIN, B_SEND_SHOT, B_STOP_MIC, B_SEND_MIC, B_MESSAGE = 1000 };

enum SheetItem : uint8_t { I_OPEN, I_FAVOURITE, I_RESET_PATH, I_DELETE, I_SHARE, I_MANAGE };

struct Zone { int16_t x, y, w, h; uint8_t act; int16_t arg; };

class UITask : public AbstractUITask, bitchat::Mesh::Listener {
  CoreS3Display* _display = nullptr;
  M5Canvas* _g = nullptr;
  NodePrefs* _prefs = nullptr;
  CoreS3Keyboard _keyboard;
  CoreS3Leds _leds;
  uint32_t _ble_pin = 0;
  const char* _version = "";
  const char* _build_date = "";

  // navigation
  Screen _screen = Screen::APPS;
  uint8_t _app = 0;                             // last opened
  Tab _tab = Tab::CHATS;
  Modal _modal = Modal::NONE;
  uint8_t _edit = 0, _pick = 0, _confirm = 0;   // Setting being edited / picked, action to confirm
  int _scroll = 0, _max_scroll = 0;             // pixels. In a chat: distance from the newest message
  int _home_scroll = 0;                         // of the tab a screen was opened from
  int _sel = -1;                                // row selected with the arrow keys
  float _fling = 0;                             // pixels per ms
  uint32_t _fling_at = 0;

  // touch
  Zone _zones[80];
  int _num_zones = 0;
  struct { bool down, ignore, drag, vertical, held; int x0, y0, x, y; uint32_t t0, moved; float speed; Zone zone; } _touch = {};

  // text entry
  bool _osk = false, _osk_shift = false, _osk_sym = false;   // on-screen keyboard
  char _input[UI_TEXT_LEN] = {0};                            // message being written
  char _reply_to[32] = {0};                                  // sender being replied to, "" = none
  char _edit_text[64] = {0};
  char _channel_name[32] = {0};                              // of a channel being joined, while its key is asked
  char _filter[24] = {0};

  // data
  Conv _chat;                // open conversation
  Conv _sheet;               // conversation the action sheet is about
  bool _qr_channel = false;  // the QR screen shows the channel in _sheet, not this node
  ChatMessage _picked;       // message the message menu is about (a copy, the list moves on)
  ChatMessage* _msgs = nullptr;
  int _num_msgs = 0;
  ListEntry* _list = nullptr;
  int _num_list = 0;
  bool _list_dirty = true;
  uint32_t _fav_channels = 0;
  ManagedNode _mg = {};
  int _manage_scroll = 0;
  LogLine* _log = nullptr;
  int _num_log = 0;
  char _command[120] = {0};                                  // being typed in the console
  BleUpdater _ble;
  FirmwareUpdate _up = {};
  Bitchat _bc = {};
  Camera _camera;
  Voice _voice;

  // status
  struct { char title[32]; char text[UI_TEXT_LEN]; uint16_t color; uint32_t until; bool has_conv; Conv conv; bool bitchat; bitchat::PeerID peer; } _toast = {};
  uint32_t _last_recv = 0, _last_sent = 0, _rx_flash = 0, _tx_flash = 0;
  int _batt = -1;
  uint8_t _power = 0;        // CoreS3Board::PowerState
  uint32_t _next_power = 0;
  uint32_t _next_status = 0;

  // settings
  uint8_t _brightness = 160, _accent = 0, _volume = 5;
  bool _bt_enabled = true, _wifi_dirty = false;
  bool _snd_dm = false, _snd_channel = false, _snd_mention = false, _led_dm = true;

  bool _dirty = true;
  uint32_t _next_frame = 0, _last_active = 0;
  uint8_t _char_w[95];       // widths of the message font

  // ---- UITask.cpp
  void loadSettings();
  void saveSettings();
  void go(Screen s);
  void setTab(Tab t);
  void back();
  void openChat(const Conv& c);
  void openSheet(const Conv& c);
  bool wake();                                 // true if the screen was off
  void handleTouch(bool down, int x, int y);
  void handleKey(uint8_t key);
  void onTap(const Zone& z);
  void onHold(const Zone& z);
  void onSwipe(int dx);
  void scrollBy(int dy);
  void setSlider(const Zone& z, int x);
  void onSetting(int id);
  void onPick(int idx);
  void onSheet(int item);
  void onConfirm();
  void saveEdit();
  void saveChannelEdit();
  bool addChannel(const char* name, const uint8_t* secret);   // 128-bit secret
  // ---- UIManage.cpp
  void openManage(const Conv& c);
  void manageLoop(uint32_t now);
  void manageTap(int id);
  void manageLogin(const char* password);
  void manageStatus();
  bool manageSend(const char* command, int item = -1, bool setting = false);
  void manageSaveValue();
  void manageConfirmed();
  ContactInfo* managedContact();
  bool manageBusy();
  void manageWait(uint8_t what, int result, uint32_t est_timeout);
  void log(const char* text, bool ours);
  void manageEditText(const char*& title, const char*& hint) const;
  size_t manageEditSize() const;
  void manageConfirmText(char* q, size_t size, const char*& detail, const char*& yes) const;
  void renderManage();
  void renderConsole();

  // ---- UIApps.cpp
  void openApp(int app);
  void renderApps();
  void updateFree();
  void updateReadCard();
  void updateOpenFile(int i);
  void updateStep(uint8_t step);
  void updateLoop(uint32_t now);
  void updateNodeReady(const char* reply);
  const char* updateNodeName(const BleUpdater::Device& d) const;
  bool updateBusy() const;
  void updateBack();
  void updateTap(int id);
  void updateConfirmed();
  void updateKey(uint8_t key);
  void updateFileTitle(char* dest, size_t size) const;
  void renderUpdate();

  // ---- UIBitchat.cpp
  void bitchatLoad();
  void bitchatSave();
  bool bitchatBegin();
  void bitchatErase();
  bool bitchatShown() const;
  void bitchatLoop(uint32_t now);
  uint64_t bitchatTime(uint32_t now);
  int bitchatUnread(const bitchat::PeerID* chat = nullptr) const;
  void bitchatRead();
  BitchatMessage& bitchatAdd(const bitchat::PeerID& chat, const char* text, uint32_t time, bool outgoing);
  void bitchatSend(const char* text);
  void bitchatOpen(const bitchat::PeerID& chat);
  void bitchatTap(int id);
  void bitchatMenu(int i);
  void bitchatStopMedia();
  void bitchatNick(const char* nick);
  void bitchatBack();
  void bitchatKey(uint8_t key);
  void bitchatState(char* dest, size_t size, const bitchat::Mesh::Peer* p) const;
  void renderBitchat();
  void renderBitchatChat();
  void renderBitchatSettings();
  void renderBitchatPerson();
  void onText(const bitchat::PeerID& from, const char* nick, const char* text, uint64_t time, bool is_private, bool old) override;
  void onDelivery(uint32_t ref, bitchat::Mesh::Delivery state) override;
  void onFile(const bitchat::PeerID& from, const char* nick, const bitchat::File& file, uint64_t time, bool is_private) override;
  // ---- UIBitchatMedia.cpp
  void bitchatNotify(const bitchat::PeerID& chat, const char* name, const char* text, bool is_private, bool mention, int height);
  BitchatMedia* bitchatMedia(uint8_t* data, size_t len);
  void bitchatForget(BitchatMedia*& media);
  void bitchatMakeRoom();
  void bitchatSendMedia(uint8_t* data, size_t len);
  void bitchatSendAgain(BitchatMessage& m);
  void bitchatMediaLoop(uint32_t now);
  void bitchatOpenMedia(BitchatMessage& m);
  void bitchatShoot();
  bool bitchatView();
  void bitchatRecord();
  void bitchatSendVoice();
  int bitchatHeight(const BitchatMessage& m) const;
  void renderMedia(const BitchatMessage& m, const char* foot, int y);
  void renderRecording(int bottom);
  void renderBitchatCamera();
  void renderBitchatPhoto();
  void onPeers() override { _dirty = true; }

  void typeKey(char* buf, size_t size, uint8_t key);
  size_t inputLimit() const;
  void sendMessage();
  int buildOutgoing(char* dest, size_t size) const;
  ChatMessage& addMessage(const Conv& c, const char* from, const char* text, bool outgoing);
  void markRead(const Conv& c);
  void incoming(const Conv& c, const char* from, const char* text, mesh::Packet* pkt);
  void buildList();
  int countUnread() const;
  void toast(uint16_t color, const char* title, const char* text, const Conv* conv = nullptr);
  void beep(int kind);
  bool mentionsMe(const char* text) const;
  bool isFavourite(const Conv& c);
  uint32_t localTime(uint32_t t) const;
  void timeText(char* dest, size_t size, uint32_t t) const;
  void agoText(char* dest, size_t size, uint32_t t) const;
  static bool contactAt(int idx, ContactInfo& c);
  static int channelIdx(const Conv& c);
  static bool findPerson(const char* name, ContactInfo& found);
  static Conv convOf(const ContactInfo& c);
  static Conv convOf(const ChannelDetails& c);
  static void plainText(char* dest, size_t size, const char* src);

  // ---- UIRender.cpp
  void render();
  void zone(int x, int y, int w, int h, Act act, int arg = 0);
  bool pressed(Act act, int arg = 0) const;
  uint16_t accent() const;
  static uint16_t nameColor(const char* name);
  static uint16_t mix(uint16_t a, uint16_t b, uint8_t part);   // part/255 of b
  void text(int x, int y, const char* s, uint16_t color, const lgfx::IFont* font, int max_w = 0, textdatum_t datum = textdatum_t::middle_left);
  int wrap(const char* s, int max_w, uint8_t* start, uint8_t* len, int max_lines) const;
  void avatar(int cx, int cy, int r, const Conv& c);
  void icon(int cx, int cy, int which, uint16_t color);
  void star(int cx, int cy, int r, uint16_t color);
  void toggle(int x, int cy, bool on);
  void button(int x, int y, int w, int h, const char* label, uint16_t color, Act act, int arg = 0);
  void clampScroll(int content, int visible);
  void scrollbar(int y, int h, int content);
  void renderHeader(const char* title, const char* subtitle, bool back);
  int renderStatus();
  void renderTabs();
  void renderList(int top, int bottom);
  void renderSettings(int top, int bottom);
  void renderChat();
  int messageHeight(ChatMessage& m);
  void renderMessage(ChatMessage& m, int y);
  int bubbleHeight(const char* from, const char* txt) const;
  void renderBubble(const char* from, const char* txt, const char* foot, bool outgoing, bool failed, bool delivered, int height, int y);
  int inputBarHeight(const char* input) const;
  void renderInputBar(const char* input, int limit, bool media = false);
  void renderEdit();
  void renderPick();
  void renderQR();
  void renderInfo();
  void renderKeyboard(int y);
  void renderSheet();
  void renderConfirm();
  void renderMessageMenu();
  void renderToast();

#ifdef UI_REMOTE
  friend class UIRemote;
#endif

public:
  UITask(mesh::MainBoard* board) : AbstractUITask(board) { }

  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* prefs, MultiSerialInterface* serial,
             BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

  void loop() override;
  void notify(UIEventType t = UIEventType::none) override { _list_dirty = _dirty = true; }

  // MeshEventListener
  void onMessageRecv(mesh::Packet* pkt, const ContactInfo& from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet* pkt, ChannelDetails& channel, const char* text) override;
  void onQueueSizeChanged(int msgcount) override { }
  void onDiscoveredContact(ContactInfo& contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onACKRecv(uint32_t ack_crc) override;
  void onLoginResult(const ContactInfo& contact, bool ok, bool is_admin) override;
  void onStatusRecv(const ContactInfo& contact, const uint8_t* data, uint8_t len) override;
  bool onCommandReply(const ContactInfo& contact, const char* text) override;
};

// choices offered by the pickers
struct AccentColor { const char* name; uint16_t color; };
extern const AccentColor ACCENTS[];
extern const int NUM_ACCENTS;
extern const uint16_t TIMEOUTS[];      // seconds, 0 = never
extern const int NUM_TIMEOUTS;
#define TZ_FIRST   (-12)
#define NUM_TZ     27
