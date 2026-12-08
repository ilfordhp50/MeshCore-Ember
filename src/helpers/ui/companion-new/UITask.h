#pragma once

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/BaseChatMesh.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>
#include <helpers/sensors/LPPDataHelpers.h>

#ifndef LED_STATE_ON
  #define LED_STATE_ON 1
#endif

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif
#ifdef PIN_VIBRATION
  #include <helpers/ui/GenericVibration.h>
#endif

#include <helpers/ui/AbstractUITask.h>
#include <helpers/CompanionNodePrefs.h>

#ifdef UI_NO_DISCOVER_SCREEN
  #error "UI_NO_DISCOVER_SCREEN is obsolete - use -D UI_DISCOVER_SCREEN=0 instead"
#endif

#ifndef UI_DISCOVER_SCREEN
  #define UI_DISCOVER_SCREEN  1
#endif

#if UI_DISCOVER_SCREEN
  #ifdef UI_RECENT_LIST_SIZE
    #define DISCOVERED_NODES_TABLE_SIZE UI_RECENT_LIST_SIZE
  #else
    #define DISCOVERED_NODES_TABLE_SIZE 4
  #endif

struct DiscoveredNode {
  float snr_in;
  float snr_out;
  uint8_t pubkey_prefix[9];
  uint8_t type;
  char name[32];
};
#endif

class UITask : public AbstractUITask {
  DisplayDriver* _display;
  SensorManager* _sensors;
  BaseChatMesh* the_mesh;
  uint32_t _ble_pin;
#ifdef PIN_BUZZER
  genericBuzzer buzzer;
#endif
#ifdef PIN_VIBRATION
  GenericVibration vibration;
#endif
  unsigned long _next_refresh, _auto_off;
  NodePrefs* _node_prefs;
  char _alert[80];
  unsigned long _alert_expiry;
  int _msgcount;
  unsigned long ui_started_at, next_batt_chck;
  unsigned long next_backlight_btn_check = 0;
  unsigned long _backlight_off = 0;
#ifdef PIN_STATUS_LED
  int led_state = 0;
  int next_led_change = 0;
  int last_led_increment = 0;
#endif

#ifdef PIN_USER_BTN_ANA
  unsigned long _analogue_pin_read_millis = millis();
#endif
#if UI_HAS_JOYSTICK
  bool _locked = false;
  unsigned long _unlock_until = 0;
#endif

  UIScreen* splash;
  UIScreen* home;
  UIScreen* msg_preview;
  UIScreen* curr;
#if UI_THEMES || UI_MONO
  UIScreen* charge_clock = NULL;
  uint8_t _applied_theme = 255;
  bool _was_powered = false;
  // nodes heard recently (for the charging clock), and repeater clocks (for time sync)
  struct HeardNode { uint32_t key; uint32_t at; };
  HeardNode _heard[24] = {};
  char _last_heard_name[32] = "";
  int16_t _last_heard_rssi = 0;
  struct RepeaterClock { uint32_t key; int64_t base; };
  RepeaterClock _rpt_clock[6] = {};
  uint8_t _rpt_next = 0;
  bool _rpt_synced = false;      // clock already set from repeaters this boot
  bool _app_seen = false;        // phone app has connected this boot
  unsigned long _prefs_save_at = 0;
  // new-message breathing on the charging clock, and the breathing LED
  int  _clock_unseen = 0;         // messages that arrived while on the clock
  bool _breathe_on = false;
  unsigned long _breathe_until = 0; // 0 = until a button press
  bool _led_pwm = false;
  uint8_t _fade_phase = 0;        // 0 none, 1 fading out to the clock, 2 clock fading in,
                                  // 3 fading up to full, 4 fading out before screen off (battery)
  uint8_t _fade_from = 255;
  unsigned long _fade_start = 0;
  UIScreen* _prev_screen = NULL;
  static const int NF_HIST = 60;           // 10 minutes at one sample per 10 s
  int8_t  _nf_hist[NF_HIST];
  uint8_t _nf_n = 0, _nf_head = 0;
  unsigned long _nf_next_at = 0;
  uint32_t _nf_sig = 0;
  int _heap_min = 0x7FFFFFFF;
  uint8_t _led_level = 0;
  bool onMessageWhileCharging();
  void fadeInFromDark();
  void cancelFadeOut();
  void trackHeard(const ContactInfo& contact);
#endif

  void userLedHandler();

  // Button action handlers
  char checkDisplayOn(char c);
  char handleLongPress(char c);
  char handleDoubleClick(char c);
  char handleTripleClick(char c);
#if UI_HAS_JOYSTICK
  int handleLocked(int ev, char key);
  void lockButtons(bool lock);
#endif

  void setCurrScreen(UIScreen* c);

public:

  UITask(mesh::MainBoard* board, DisplayDriver* display = NULL) : AbstractUITask(board), _display(display), _sensors(NULL) {
    next_batt_chck = _next_refresh = 0;
    ui_started_at = 0;
    curr = NULL;
  }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
             BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date);

  void gotoHomeScreen() { setCurrScreen(home); }
#if UI_THEMES || UI_MONO
  void enterChargeClock();
  void exitChargeClock();
  int  heardLastHour() const;
  // noise floor history for the Radio page: one sample every 10 s, oldest first
  int  heapMin() const { return _heap_min; }
  int  noiseHistory(int8_t* out, int max) const {
    int n = _nf_n < max ? _nf_n : max;
    for (int i = 0; i < n; i++) out[i] = _nf_hist[(_nf_head + NF_HIST - n + i) % NF_HIST];
    return n;
  }
  const char* lastHeardName() const { return _last_heard_name; }
  int  lastHeardRssi() const { return _last_heard_rssi; }
  NodePrefs* getPrefs() const { return _node_prefs; }
  int unseenOnClock() const { return _clock_unseen; }
  // settings pages batch their flash writes: save 4 s after the last change
  void savePrefsSoon() { _prefs_save_at = millis() + 4000; if (_prefs_save_at == 0) _prefs_save_at = 1; }
#endif
  void showAlert(const char* text, int duration_millis);
  int  getMsgCount() const { return _msgcount; }
  bool hasDisplay() const { return _display != NULL; }
  bool isButtonPressed() const;
#if UI_HAS_JOYSTICK
  bool isLocked() const { return _locked; }
#endif

  BaseChatMesh* getMesh() const { return the_mesh; }
  uint32_t getBLEPin() const  { return _ble_pin; }

  bool isBuzzerQuiet() { 
#ifdef PIN_BUZZER
    return buzzer.isQuiet();
#else
    return true;
#endif
  }

  void toggleBuzzer();
  bool getGPSState();
  void toggleGPS();
  void triggerGPS();

  // MeshEventListener
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int offline_queue_size) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;

  // from AbstractUITask
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;

  void shutdown(bool restart = false);
};
