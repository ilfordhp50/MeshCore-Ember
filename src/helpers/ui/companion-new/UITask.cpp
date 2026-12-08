#include "UITask.h"
#include <helpers/TxtDataHelpers.h>
#include "target.h"
#include <time.h>
#include <RTClib.h>
#if UI_THEMES
  #include "Themes.h"
  #ifdef ST7789_COLOR_FB
    #define UI_CHARGE_CLOCK 1
    #include "ClockFont.h"
    typedef ST7789Display PanelT;     // backlight, flip
  #else
    #error "UI_THEMES needs a colour display driver (ST7789_COLOR_FB)"
  #endif
#elif UI_MONO
  // Ember for 128x64 mono OLEDs (Wio Tracker L1 / N37): same clock features, no colour themes
  #include <helpers/ui/SH1106Display.h>
  #include "MonoFont.h"
  #define UI_CHARGE_CLOCK 1
  typedef SH1106Display PanelT;       // "backlight" = OLED contrast
  #define CHARGE_CLOCK_DIM_DAY     40   // OLED contrast while the standby clock shows
  #define CHARGE_CLOCK_DIM_NIGHT    1
  #define CHARGE_CLOCK_PULSE_NIGHT 40
#endif
#if UI_THEMES || UI_MONO
  #define EMBER_UI 1
#else
  #define EMBER_UI 0
#endif

#if EMBER_UI && defined(NRF52_PLATFORM)
  #include <HardwarePWM.h>
#endif
#if defined(EMBER_MEM_READOUT) && defined(NRF52_PLATFORM)
  #include <utility/debug.h>    // dbgHeapFree(): test builds show free memory on the Radio page
#endif
#if EMBER_UI
// ---- local time helpers (time zone offset + optional US daylight saving) ----
static uint8_t dayOfWeek(int y, int m, int d) {   // 0 = Sunday
  static const uint8_t t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  return (y + y/4 - y/100 + y/400 + t[m-1] + d) % 7;
}
// is US daylight saving in effect, given local *standard* time?
static bool isUSDaylightSaving(const DateTime& std_local) {
  int y = std_local.year(), m = std_local.month(), d = std_local.day(), h = std_local.hour();
  if (m < 3 || m > 11) return false;
  if (m > 3 && m < 11) return true;
  if (m == 3) {   // starts second Sunday of March, 2:00 standard time
    int start = 8 + (7 - dayOfWeek(y, 3, 8)) % 7;
    return d > start || (d == start && h >= 2);
  }
  // ends first Sunday of November, 2:00 daylight time (= 1:00 standard time)
  int end = 1 + (7 - dayOfWeek(y, 11, 1)) % 7;
  return d < end || (d == end && h < 1);
}
static uint32_t toLocalTime(uint32_t utc, const NodePrefs* prefs) {
  uint32_t local = (uint32_t)((int64_t)utc + (int64_t)(prefs->tz_offset * 3600.0f));
  // US/Canada rules, so only for North American offsets (Newfoundland..Alaska; not Hawaii)
  bool na_zone = prefs->tz_offset >= -9.0f && prefs->tz_offset <= -3.5f;
  if (prefs->ui_dst && na_zone && isUSDaylightSaving(DateTime(local))) local += 3600;
  return local;
}
// time zones offered on the Time zone page, US zones first so they're a press or two away
static const float TZ_LIST[] = {
  -8, -7, -6, -5, -9, -10, -4, -3.5f,
  -3, -2, -1, 0, 1, 2, 3, 3.5f, 4, 4.5f, 5, 5.5f, 5.75f, 6, 6.5f, 7, 8, 9, 9.5f, 10, 10.5f, 11, 12, 13, 14,
  -12, -11,
};
static float nextTimeZone(float current) {
  const int n = sizeof(TZ_LIST) / sizeof(TZ_LIST[0]);
  for (int i = 0; i < n; i++) {
    if (TZ_LIST[i] == current) return TZ_LIST[(i + 1) % n];
  }
  return TZ_LIST[0];
}
static void formatTimeZone(float tz, char* out, size_t n) {
  if (tz == -8) { snprintf(out, n, "Pacific"); return; }
  if (tz == -7) { snprintf(out, n, "Mountain"); return; }
  if (tz == -6) { snprintf(out, n, "Central"); return; }
  if (tz == -5) { snprintf(out, n, "Eastern"); return; }
  if (tz == -9) { snprintf(out, n, "Alaska"); return; }
  if (tz == -10) { snprintf(out, n, "Hawaii"); return; }
  int mins = (int)(tz * 60 + (tz < 0 ? -0.5f : 0.5f));
  int a = mins < 0 ? -mins : mins;
  if (a % 60) snprintf(out, n, "UTC%c%d:%02d", mins < 0 ? '-' : '+', a / 60, a % 60);
  else snprintf(out, n, mins == 0 ? "UTC" : "UTC%c%d", mins < 0 ? '-' : '+', a / 60);
}

// smooth 0..1..0 "breathing" curve between lo and hi, one cycle per period_ms
static uint8_t breatheLevel(uint8_t lo, uint8_t hi, uint32_t period_ms) {
  if (hi <= lo) return lo;
  uint32_t ph = millis() % period_ms;
  float t = (float)ph / (float)period_ms;           // 0..1
  float tri = t < 0.5f ? t * 2.0f : (1.0f - t) * 2.0f;
  float eased = tri * tri * (3.0f - 2.0f * tri);     // smoothstep
  return (uint8_t)(lo + (hi - lo) * eased + 0.5f);
}

// eased step from 'from' to 'to' over 'dur' ms, t ms in
static uint8_t fadeLevel(uint8_t from, uint8_t to, uint32_t t, uint32_t dur) {
  if (t >= dur) return to;
  float x = (float)t / (float)dur;
  x = x * x * (3.0f - 2.0f * x);                     // smoothstep
  return (uint8_t)(from + ((int)to - (int)from) * x + 0.5f);
}

// detach a pin from the nRF52 PWM peripherals so digitalWrite controls it again
static void releasePwmPin(uint8_t pin) {
#ifdef NRF52_PLATFORM
  for (int i = 0; i < HWPWM_MODULE_NUM; i++) HwPWMx[i]->removePin(pin);
#endif
}

// seconds since boot that keep counting past the 49-day millis() wrap
static uint32_t uptimeSecs() {
  static uint32_t last_ms = 0, wraps = 0;
  uint32_t ms = millis();
  if (ms < last_ms) wraps++;
  last_ms = ms;
  return (uint32_t)((((uint64_t)wraps << 32) | ms) / 1000);
}

// "7:25" / "19:25" (am_pm gets "AM"/"PM" or "" in 24-hour mode)
static void formatClock(const DateTime& dt, bool h24, char* hhmm, size_t n, const char** am_pm) {
  if (h24) {
    snprintf(hhmm, n, "%02d:%02d", dt.hour(), dt.minute());
    if (am_pm) *am_pm = "";
  } else {
    int h = dt.hour() % 12;  if (h == 0) h = 12;
    snprintf(hhmm, n, "%d:%02d", h, dt.minute());
    if (am_pm) *am_pm = dt.hour() < 12 ? "AM" : "PM";
  }
}
#endif
#ifdef ENABLE_WIFI_INTERFACE
  #include <WiFi.h>
#endif

#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS     15000   // 15 seconds
#endif
#define BOOT_SCREEN_MILLIS   3000   // 3 seconds

#ifdef PIN_STATUS_LED
#define LED_ON_MILLIS     20
#define LED_ON_MSG_MILLIS 200
#define LED_CYCLE_MILLIS  4000
#endif

#define LONG_PRESS_MILLIS   1200

// Used both for recent adverts and discovered nodes
#ifndef UI_RECENT_LIST_SIZE
  #define UI_RECENT_LIST_SIZE 4
#endif

#if UI_HAS_JOYSTICK || UI_HAS_ROTARY_INPUT
  #define PRESS_LABEL "press Enter"
#else
  #define PRESS_LABEL "long press"
#endif

// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

#include "icons.h"

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long dismiss_after;
  char _version_info[12];
  const char* _build_date;

public:
  SplashScreen(UITask* task, const char* ver, const char* build_date) : _task(task) {
    // strip off dash and commit hash by changing dash to null terminator
    // e.g: v1.2.3-abcdef -> v1.2.3
    const char *dash = strchr(ver, '-');

    int len = dash ? dash - ver : strlen(ver);
    if (len >= sizeof(_version_info)) len = sizeof(_version_info) - 1;
    memcpy(_version_info, ver, len);
    _version_info[len] = 0;

    _build_date = build_date;

    dismiss_after = millis() + BOOT_SCREEN_MILLIS;
  }

  long msLeft() const { return (long)(dismiss_after - millis()); }

#if UI_THEMES && defined(ST7789_COLOR_FB)
  // Ember boot screen: a flickering flame with a breathing glow, the Ember wordmark, and
  // "built on MeshCore". Colours are registered in a fixed order every frame so only the
  // flame's rows change between frames (and get sent to the panel).
  int render(DisplayDriver& display) override {
    ST7789Display& d = (ST7789Display&) display;
    static const ColorVal FL[4] = { RGB565(0x6E,0x16,0x06), RGB565(0xE6,0x50,0x0A), RGB565(0xFF,0x96,0x28), RGB565(0xFF,0xE8,0xAA) };
    static const ColorVal CORE_MID = RGB565(0xFF,0xC0,0x70), FL_MID = RGB565(0xF2,0x73,0x19);
    // pick halo shades that sit between the theme background and the fire
    ColorVal bg = UIColor::window_bkg;
    auto mix = [](ColorVal a, ColorVal b, int num, int den) -> ColorVal {
      int r = ((a >> 11) & 31) + ((((b >> 11) & 31) - ((a >> 11) & 31)) * num) / den;
      int g = ((a >> 5) & 63) + ((((b >> 5) & 63) - ((a >> 5) & 63)) * num) / den;
      int bl = (a & 31) + (((b & 31) - (a & 31)) * num) / den;
      return (ColorVal)((r << 11) | (g << 5) | bl);
    };
    ColorVal HALO1 = mix(bg, FL[0], 1, 3), HALO2 = mix(bg, FL[0], 2, 3);
    ColorVal pre[] = { bg, UIColor::primary_txt, UIColor::secondary_txt, FL[0], FL[1], FL[2], FL[3], CORE_MID, FL_MID, HALO1, HALO2 };
    for (ColorVal c : pre) d.setColor(c);

    float t = (float)(millis() % 3000) / 3000.0f * 6.2832f;
    const float cx = 58, base = 86, s = 46;
    // glow halo that breathes
    float g = 0.5f + 0.5f * sinf(t * 2);
    d.setColor(HALO1);
    d.canvasFillEllipse((int)(cx - 36 - 4 * g), (int)(base - 58 - 4 * g), (int)(cx + 36 + 4 * g), (int)(base + 7 + 2 * g));
    d.setColor(HALO2);
    d.canvasFillEllipse((int)(cx - 27 - 3 * g), (int)(base - 47 - 3 * g), (int)(cx + 27 + 3 * g), (int)(base + 4));
    // flame: four nested layers that sway, each a little out of step
    static const float BX[13] = { 0, 0.22f, 0.42f, 0.50f, 0.42f, 0.20f, 0, -0.20f, -0.42f, -0.50f, -0.38f, -0.18f, -0.12f };
    static const float BY[13] = { -1.0f, -0.62f, -0.30f, 0.05f, 0.36f, 0.52f, 0.56f, 0.52f, 0.36f, 0.05f, -0.22f, -0.12f, -0.55f };
    static const float SC[4] = { 1.0f, 0.80f, 0.56f, 0.30f }, DY[4] = { 0, 0.07f, 0.17f, 0.27f };
    for (int k = 0; k < 4; k++) {
      float xs[13], ys[13];
      for (int j = 0; j < 13; j++) {
        float up = BY[j] < 0 ? -BY[j] : 0;
        float sway = 0.10f * up * sinf(t * 3 + k * 0.7f) + 0.04f * up * sinf(t * 7 + j);
        float stretch = 1 + 0.06f * up * sinf(t * 5 + k);
        xs[j] = cx + (BX[j] + sway) * s * SC[k];
        ys[j] = base - s * 0.56f + BY[j] * stretch * s * SC[k] + DY[k] * s;
      }
      ColorVal c = FL[k];
      if (k == 3) c = sinf(t * 4) > 0.3f ? FL[3] : CORE_MID;          // core shimmers
      if (k == 2 && sinf(t * 3 + 1) < -0.5f) c = FL_MID;
      d.setColor(c);
      d.canvasFillPolygon(xs, ys, 13);
    }
    d.setColor(FL[0]);                                                // bed of coals
    d.canvasRoundRect((int)(cx - s * 0.55f), (int)base - 2, (int)(s * 1.1f), 6, 2, true);
    d.setColor(sinf(t * 3) > 0 ? FL[2] : FL[1]);
    d.canvasFill((int)(cx - s * 0.35f), (int)base - 1, (int)(s * 0.7f), 2);

    d.setColor(UIColor::primary_txt);
    d.canvasXbm(98, 34, ember_wordmark, EMBER_WORDMARK_W, EMBER_WORDMARK_H);
    d.setColor(UIColor::secondary_txt);
    d.canvasText(99, 70, "built on MeshCore", ArialMT_Plain_10);
    char line[48], mc[16];
    // "v1.19.0-ember0.3" -> "1.19.0"
    const char* v = _version_info[0] == 'v' ? _version_info + 1 : _version_info;
    int n = 0;
    while (v[n] && v[n] != '-' && n < (int)sizeof(mc) - 1) { mc[n] = v[n]; n++; }
    mc[n] = 0;
#ifdef EMBER_VERSION
    snprintf(line, sizeof(line), "Ember %s  |  MeshCore %s", EMBER_VERSION, mc);
#else
    snprintf(line, sizeof(line), "MeshCore %s", mc);
#endif
    d.canvasText(120, 98, line, ArialMT_Plain_16, 1);
    d.canvasText(120, 118, _build_date, ArialMT_Plain_10, 1);
    return 100;   // ~10 frames a second
  }
#elif UI_MONO
  // Ember boot screen for mono OLEDs: a swaying 1-bit flame, the Ember wordmark and versions
  int render(DisplayDriver& display) override {
    SH1106Display& d = (SH1106Display&) display;
    Adafruit_SH1106G& g = d.gfx();
    float t = (float)(millis() % 3000) / 3000.0f * 6.2832f;
    const float cx = 20, base = 52, s = 32;
    static const float BX[13] = { 0, 0.22f, 0.42f, 0.50f, 0.42f, 0.20f, 0, -0.20f, -0.42f, -0.50f, -0.38f, -0.18f, -0.12f };
    static const float BY[13] = { -1.0f, -0.62f, -0.30f, 0.05f, 0.36f, 0.52f, 0.56f, 0.52f, 0.36f, 0.05f, -0.22f, -0.12f, -0.55f };
    static const float SC[3] = { 1.0f, 0.72f, 0.46f }, DY[3] = { 0, 0.08f, 0.16f };
    for (int k = 0; k < 3; k++) {             // white, black, white: a flame with a hot core
      int16_t xs[13], ys[13];
      for (int j = 0; j < 13; j++) {
        float up = BY[j] < 0 ? -BY[j] : 0;
        float sway = 0.10f * up * sinf(t * 3 + k * 0.7f) + 0.04f * up * sinf(t * 7 + j);
        float stretch = 1 + 0.06f * up * sinf(t * 5 + k);
        xs[j] = (int16_t)(cx + (BX[j] + sway) * s * SC[k]);
        ys[j] = (int16_t)(base - s * 0.56f + BY[j] * stretch * s * SC[k] + DY[k] * s);
      }
      // triangle fan from a point inside the flame body
      int16_t fx = (int16_t)cx, fy = (int16_t)(base - s * 0.56f + (0.2f * SC[k] + DY[k]) * s);
      uint16_t col = (k == 1) ? SH110X_BLACK : SH110X_WHITE;
      for (int j = 0; j < 13; j++) {
        int n = (j + 1) % 13;
        g.fillTriangle(fx, fy, xs[j], ys[j], xs[n], ys[n], col);
      }
    }
    g.fillRect((int)(cx - 12), (int)base + 2, 25, 3, SH110X_WHITE);     // bed of coals
    g.drawBitmap(44, 6, ember_wordmark_m, EMBER_WORDMARK_M_W, EMBER_WORDMARK_M_H, SH110X_WHITE);
    d.setColor(SH110X_WHITE);
    d.setTextSize(1);
    d.setCursor(44, 30);
    d.print("built on");
    d.setCursor(44, 39);
    d.print("MeshCore");
  #ifdef EMBER_VERSION
    d.setCursor(44, 52);
    d.print("v" EMBER_VERSION);
  #endif
    return 100;   // ~10 frames a second
  }
#else
  int render(DisplayDriver& display) override {
    // meshcore logo
    display.setColor(UIColor::corp_blue);
    int logoWidth = 128;
    display.drawXbm((display.width() - logoWidth) / 2, 3, meshcore_logo, logoWidth, 13);

    // meshcore website
    const char* website = "https://meshcore.io";
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    uint16_t websiteWidth = display.getTextWidth(website);
    display.setCursor((display.width() - websiteWidth) / 2, 22);
    display.print(website);

    // version info
    display.setColor(UIColor::primary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 35, _version_info);

    display.setColor(UIColor::secondary_txt);
    display.setTextSize(1);
    display.drawTextCentered(display.width()/2, 48, _build_date);

    return 1000;
  }
#endif

  void poll() override {
    if (millis() >= dismiss_after) {
      _task->gotoHomeScreen();
    }
  }
};

#if ENV_INCLUDE_GPS == 1
// exact period with the largest unit that divides it: "30s", "5m", "2h"
static void formatGpsPeriod(char* buf, size_t size, uint32_t seconds) {
  if (seconds % 3600 == 0) {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  } else if (seconds % 60 == 0) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  }
}

// age of the last fix, rounded down to a single unit: "45s", "12m", "3h"
static void formatFixAge(char* buf, size_t size, uint32_t seconds) {
  if (seconds < 60) {
    snprintf(buf, size, "%lus", (unsigned long)seconds);
  } else if (seconds < 3600) {
    snprintf(buf, size, "%lum", (unsigned long)(seconds / 60));
  } else {
    snprintf(buf, size, "%luh", (unsigned long)(seconds / 3600));
  }
}
#endif

struct AdvertPath {
  char    name[32];
  uint32_t recv_timestamp;
#if EMBER_UI
  uint8_t key[4];       // public key prefix, so a node heard again updates its row
  uint8_t type;         // ADV_TYPE_*
  uint8_t hops;         // 0 = heard directly
  int16_t rssi;         // signal of the last hop
  uint32_t seen_s;      // uptime seconds when heard: ages and order survive clock changes
#endif
};
#if EMBER_UI
  #define RECENT_KEEP 8   // graphical Recent page: up to 5 shown, newest first, one row per node
#else
  #define RECENT_KEEP UI_RECENT_LIST_SIZE
#endif

class HomeScreen : public UIScreen {
  enum HomePage {
    FIRST,
    RECENT,
    RADIO,
#ifdef BLE_PIN_CODE
    BLUETOOTH,
#endif
    ADVERT,
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#if UI_SENSORS_PAGE == 1
    SENSORS,
#endif
#if UI_DISCOVER_SCREEN
    DISCOVERY,
#endif
#if EMBER_UI
  #if UI_THEMES
    THEME,
  #endif
    CLOCK_FMT,
    TIME_ZONE,
    RPT_TIME,
  #if defined(UI_CHARGE_CLOCK) && defined(P_LORA_TX_LED)
    LED_BREATHE,
  #endif
  #ifdef UI_CHARGE_CLOCK
    CHARGE_CLOCK,
    #if UI_MONO
    CLOCK_BATT,
    CLOCK_SPEED,
    #endif
    SCREEN_FLIP,
  #endif
#endif
#ifndef UI_NO_HIBERNATE
    SHUTDOWN,
#endif
    Count    // keep as last
  };

  UITask* _task;
  mesh::RTCClock* _rtc;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
  uint8_t _page;
  bool _shutdown_init;
  int recent_next_idx;
  AdvertPath recent[RECENT_KEEP];
#if UI_DISCOVER_SCREEN
  DiscoveredNode discovered[DISCOVERED_NODES_TABLE_SIZE]; // not circular, latest discovered nodes are not kept
  uint32_t disc_node_req_tag = 0;
  uint32_t disc_nodes_count = 0;
  uint32_t discovery_req_time = 0;
#endif

#if EMBER_UI
  void renderSettingPage(DisplayDriver& display, const char* title, const char* value) {
    display.setColor(UIColor::corp_blue);
    display.setTextSize(1);
    display.drawTextCentered(display.width() / 2, 18, title);
    display.setColor(UIColor::primary_txt);
    display.setTextSize(2);
  #if UI_MONO
    // the built-in font is 12 px per character at size 2; measure by length, since the GFX
    // text bounds wrap at the screen edge and never report more than the screen width
    if ((int)strlen(value) * 12 > display.width()) display.setTextSize(1);   // e.g. "5 (fastest)"
  #endif
    display.drawTextCentered(display.width() / 2, 29, value);
    display.setTextSize(1);
    display.setColor(UIColor::secondary_txt);
    display.drawTextCentered(display.width() / 2, 64 - 11, "change: " PRESS_LABEL);
  }
#endif

#if UI_THEMES
  // ---- graphical Radio / GPS / Recent pages, drawn in panel pixels below the header ----
  static ColorVal mix565(ColorVal a, ColorVal b, int num, int den) {
    int r = ((a >> 11) & 31) + ((((b >> 11) & 31) - ((a >> 11) & 31)) * num) / den;
    int g = ((a >> 5) & 63) + ((((b >> 5) & 63) - ((a >> 5) & 63)) * num) / den;
    int bl = (a & 31) + (((b & 31) - (a & 31)) * num) / den;
    return (ColorVal)((r << 11) | (g << 5) | bl);
  }
  // status colours, darker on light themes so they stay readable
  static bool gpLightBg() {
    ColorVal c = UIColor::window_bkg;
    return ((c >> 11) & 31) * 2 + ((c >> 5) & 63) + (c & 31) * 2 > 150;   // ~ luminance above half
  }
  #define GP_GOOD  (gpLightBg() ? RGB565(0x1E,0x8C,0x3C) : RGB565(0x50,0xDC,0x78))
  #define GP_FAIR  (gpLightBg() ? RGB565(0xC0,0x80,0x00) : RGB565(0xFA,0xD2,0x3C))
  #define GP_POOR  (gpLightBg() ? RGB565(0xC0,0x30,0x28) : RGB565(0xF0,0x5A,0x50))
  #define GP_PILLTXT RGB565(0x10,0x10,0x10)
  #define GP_TOP   36        // first free panel row below the page dots (active dot ends at row 34)
  ColorVal gpCard()  { return mix565(UIColor::window_bkg, UIColor::primary_txt, 1, 7); }
  ColorVal gpTrack() { return mix565(UIColor::window_bkg, UIColor::secondary_txt, 1, 2); }

  // signal bars: n bars, 'lit' of them in col, the rest in the track colour
  void gpBars(ST7789Display& d, int x, int bottom, int n, int lit, ColorVal col, int w, int step, int h0, int dh) {
    for (int i = 0; i < n; i++) {
      d.setColor(i < lit ? col : gpTrack());
      int h = h0 + i * dh;
      d.canvasFill(x + i * step, bottom - h + 1, w, h);
    }
  }
  // ASCII copy of a name, shortened with ".." until it fits max_w pixels
  void gpFitText(ST7789Display& d, char* out, size_t n, const char* src, const uint8_t* font, int max_w) {
    char tmp[34];
    StrHelper::strncpy(tmp, src, sizeof(tmp));
    char* w = tmp;                                     // one '?' per non-ASCII character
    for (const char* p = tmp; *p; p++) {
      uint8_t c = (uint8_t)*p;
      if (c >= 0x80 && c < 0xC0) continue;             // UTF-8 continuation byte
      *w++ = (c >= 0x80 || c < 0x20) ? '?' : (char)c;
    }
    *w = 0;
    int len = strlen(tmp);
    StrHelper::strncpy(out, tmp, n);
    while (len > 1 && d.canvasTextWidth(out, font) > max_w) {
      tmp[--len] = 0;
      snprintf(out, n, "%s..", tmp);
    }
  }

  void renderRadioG(ST7789Display& d) {
    char b[24];
    const int W = 240;
    // frequency
    snprintf(b, sizeof(b), "%.3f", _node_prefs->freq);
    d.setColor(UIColor::primary_txt);
    int fw = d.canvasText(4, GP_TOP, b, ArialMT_Plain_24);
    d.setColor(UIColor::secondary_txt);
    d.canvasText(4 + fw + 4, GP_TOP + 12, "MHz", ArialMT_Plain_10);
    // TX power, with a bar meter (22 dBm = full)
    d.canvasText(152, GP_TOP, "TX power", ArialMT_Plain_10);
    snprintf(b, sizeof(b), "%d dBm", _node_prefs->tx_power_dbm);
    d.setColor(UIColor::primary_txt);
    d.canvasText(152, GP_TOP + 11, b, ArialMT_Plain_16);
    int tx = _node_prefs->tx_power_dbm;
    int lit = tx <= 0 ? 0 : (tx * 8 + 21) / 22;
    if (lit > 8) lit = 8;
    gpBars(d, 152, GP_TOP + 57, 8, lit, UIColor::corp_blue, 7, 10, 5, 2);
    // BW / SF / CR tiles
    char bw[12];
    snprintf(bw, sizeof(bw), "%.2f", _node_prefs->bw);        // 31.25, 62.5, 125
    for (int bl = strlen(bw); bl > 0 && (bw[bl - 1] == '0' || bw[bl - 1] == '.'); bl--) {
      char last = bw[bl - 1];
      bw[bl - 1] = 0;
      if (last == '.') break;
    }
    StrHelper::strncpy(b, bw, sizeof(b));
    char sf[6], cr[8];
    snprintf(sf, sizeof(sf), "%d", _node_prefs->sf);
    snprintf(cr, sizeof(cr), "4/%d", _node_prefs->cr);
    const char* lab[3] = { "BW kHz", "SF", "CR" };
    const char* val[3] = { b, sf, cr };
    for (int i = 0; i < 3; i++) {
      int x = 4 + i * 48;
      d.setColor(gpCard());
      d.canvasRoundRect(x, GP_TOP + 29, 44, 31, 4, true);
      d.setColor(UIColor::secondary_txt);
      d.canvasText(x + 22, GP_TOP + 29, lab[i], ArialMT_Plain_10, 1);
      d.setColor(UIColor::primary_txt);
      d.canvasText(x + 22, GP_TOP + 40, val[i], ArialMT_Plain_16, 1);
    }
    // noise floor: value, a gauge (-130 quiet .. -90 noisy) and the last 10 minutes
    int nf = radio_driver.getNoiseFloor();
    int gy = GP_TOP + 62;
    d.setColor(UIColor::secondary_txt);
    d.canvasText(4, gy, "Noise floor", ArialMT_Plain_10);
#if defined(EMBER_MEM_READOUT) && defined(NRF52_PLATFORM)
    {   // test builds: free heap now, and the lowest seen since boot
      int hf = dbgHeapFree();
      int lo = _task->heapMin() < hf ? _task->heapMin() : hf;
      snprintf(b, sizeof(b), "free %dk / min %dk", hf / 1024, lo / 1024);
      d.canvasText(124, gy, b, ArialMT_Plain_10, 1);
    }
#endif
    d.setColor(UIColor::primary_txt);
    if (nf < 0) snprintf(b, sizeof(b), "%d dBm", nf); else StrHelper::strncpy(b, "--", sizeof(b));
    d.canvasText(W - 4, gy, b, ArialMT_Plain_10, 2);
    int bx0 = 4, bx1 = W - 4, by = gy + 14;
    int z1 = bx0 + (bx1 - bx0) * 18 / 40, z2 = bx0 + (bx1 - bx0) * 28 / 40;   // -112, -102 dBm
    d.setColor(GP_GOOD); d.canvasFill(bx0, by, z1 - bx0, 4);
    d.setColor(GP_FAIR); d.canvasFill(z1, by, z2 - z1, 4);
    d.setColor(GP_POOR); d.canvasFill(z2, by, bx1 - z2, 4);
    if (nf < 0) {
      int v = nf < -130 ? -130 : nf > -90 ? -90 : nf;
      int mx = bx0 + (bx1 - bx0) * (v + 130) / 40;
      d.setColor(UIColor::primary_txt);
      for (int r = 0; r < 4; r++) d.canvasFill(mx - r, by + 5 + r, 2 * r + 1, 1);   // little up-arrow
    }
    int8_t hist[60];
    int n = _task->noiseHistory(hist, 60);
    int top = by + 10, bot = 134;
    if (n < 2) {
      d.setColor(UIColor::secondary_txt);
      d.canvasText(W / 2, top - 1, "collecting history...", ArialMT_Plain_10, 1);
    } else {
      int lo = hist[0], hi = hist[0];
      for (int i = 1; i < n; i++) { if (hist[i] < lo) lo = hist[i]; if (hist[i] > hi) hi = hist[i]; }
      if (hi - lo < 10) { int mid = (hi + lo) / 2; lo = mid - 5; hi = mid + 5; }
      d.setColor(UIColor::corp_blue);
      int px = 0, py = 0;
      for (int i = 0; i < n; i++) {
        int x = bx1 - (n - 1 - i) * (bx1 - bx0) / 59;
        int y = bot - (hist[i] - lo) * (bot - top) / (hi - lo);
        if (i > 0) d.canvasLine(px, py, x, y);
        px = x; py = y;
      }
    }
  }

  void renderRecentG(ST7789Display& d) {
    int order[RECENT_KEEP], n = 0;
    for (int i = 0; i < RECENT_KEEP; i++) {          // newest first
      if (recent[i].name[0] == 0) continue;
      int j = n++;
      while (j > 0 && recent[order[j - 1]].seen_s < recent[i].seen_s) { order[j] = order[j - 1]; j--; }
      order[j] = i;
    }
    if (n == 0) {
      d.setColor(UIColor::secondary_txt);
      d.canvasText(120, 70, "No recent adverts", ArialMT_Plain_16, 1);
      return;
    }
    uint32_t now = uptimeSecs();
    for (int r = 0; r < n && r < 5; r++) {
      const AdvertPath* a = &recent[order[r]];
      int y = GP_TOP + r * 19;
      if ((r & 1) == 0) { d.setColor(gpCard()); d.canvasFill(0, y, 240, 19); }
      // type icon
      int ix = 4;
      d.setColor(UIColor::corp_blue);
      if (a->type == ADV_TYPE_REPEATER) {
        d.canvasLine(ix + 1, y + 17, ix + 6, y + 4); d.canvasLine(ix + 11, y + 17, ix + 6, y + 4);
        d.canvasLine(ix + 3, y + 12, ix + 9, y + 12);
        d.canvasFillEllipse(ix + 4, y + 1, ix + 8, y + 5);
      } else if (a->type == ADV_TYPE_ROOM) {
        float xs[3] = { (float)ix, (float)ix + 6, (float)ix + 12 }, ys[3] = { (float)y + 9, (float)y + 2, (float)y + 9 };
        d.canvasFillPolygon(xs, ys, 3);
        d.canvasFill(ix + 2, y + 9, 9, 8);
      } else if (a->type == ADV_TYPE_SENSOR) {
        d.canvasFillEllipse(ix + 1, y + 4, ix + 11, y + 14);
        d.setColor((r & 1) == 0 ? gpCard() : UIColor::window_bkg);
        d.canvasFillEllipse(ix + 4, y + 7, ix + 8, y + 11);
      } else {
        d.canvasFillEllipse(ix + 3, y + 2, ix + 9, y + 8);
        d.canvasRoundRect(ix + 1, y + 10, 11, 8, 3, true);
      }
      // age pill: green under 5 min, yellow under 30, grey after
      char age[8];
      uint32_t secs = now - a->seen_s;
      if (secs < 60) snprintf(age, sizeof(age), "%lus", (unsigned long)secs);
      else if (secs < 3600) snprintf(age, sizeof(age), "%lum", (unsigned long)(secs / 60));
      else if (secs < 100UL * 3600) snprintf(age, sizeof(age), "%luh", (unsigned long)(secs / 3600));
      else snprintf(age, sizeof(age), "%lud", (unsigned long)(secs / 86400));
      int aw = d.canvasTextWidth(age, ArialMT_Plain_10) + 10;
      int px = 236 - aw;
      d.setColor(secs < 300 ? GP_GOOD : secs < 1800 ? GP_FAIR : gpTrack());
      d.canvasRoundRect(px, y + 3, aw, 15, 7, true);
      d.setColor(secs >= 1800 ? UIColor::primary_txt : gpLightBg() ? UIColor::window_bkg : GP_PILLTXT);
      d.canvasText(px + aw / 2, y + 4, age, ArialMT_Plain_10, 1);
      // signal bars when heard directly; hop count when it came through repeaters
      int sx;
      if (a->hops == 0) {
        sx = px - 6 - 19;
        int bars = a->rssi == 0 ? 0 : a->rssi > -80 ? 4 : a->rssi > -95 ? 3 : a->rssi > -108 ? 2 : 1;
        gpBars(d, sx, y + 16, 4, bars, bars >= 3 ? GP_GOOD : bars == 2 ? GP_FAIR : GP_POOR, 3, 5, 4, 3);
      } else {
        char h[10];
        snprintf(h, sizeof(h), "%d hop%s", a->hops, a->hops == 1 ? "" : "s");
        d.setColor(UIColor::secondary_txt);
        int hw = d.canvasText(px - 6, y + 4, h, ArialMT_Plain_10, 2);
        sx = px - 6 - hw;
      }
      char name[36];
      gpFitText(d, name, sizeof(name), a->name, ArialMT_Plain_16, sx - 6 - 20);
      d.setColor(UIColor::primary_txt);
      d.canvasText(20, y, name, ArialMT_Plain_16);
    }
  }

#if ENV_INCLUDE_GPS == 1
  void renderGpsG(ST7789Display& d) {
    LocationProvider* nmea = sensors.getLocationProvider();
    char buf[40], b2[24];
    bool gps_state = _task->getGPSState();
    bool hw_gps_state = nmea != NULL && nmea->isHardwareEnabled();
    uint32_t period = nmea != NULL ? nmea->getGpsPeriod() : 0;
    bool hasFix = false;
    char age[12] = "";
    if (nmea != NULL) {
      uint32_t fix_age = nmea->getLastFixAge();
      if (fix_age != UINT32_MAX) { formatFixAge(age, sizeof(age), fix_age); hasFix = true; }
    }
    bool on = gps_state && !(nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state);
    if (nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state) {
      strcpy(buf, gps_state ? "gps off (hw)" : "gps off (sw)");
    } else if (!gps_state) {
      strcpy(buf, "gps off");
    } else if (period == 0) {
      strcpy(buf, "gps on");
    } else {
      char per[12];
      formatGpsPeriod(per, sizeof(per), period);
      snprintf(buf, sizeof(buf), "%s (%s)", nmea != NULL && nmea->isActive() ? "active" : "sleep", per);
    }
    // status line
    ColorVal dot = nmea == NULL ? GP_POOR : !on ? gpTrack() : hasFix ? GP_GOOD : GP_FAIR;
    const char* title = nmea == NULL ? "No GPS" : !on ? "GPS off" : hasFix ? "GPS fix" : "Searching";
    d.setColor(dot);
    d.canvasFillEllipse(4, GP_TOP + 4, 15, GP_TOP + 15);
    d.setColor(UIColor::primary_txt);
    d.canvasText(21, GP_TOP, title, ArialMT_Plain_16);
    if (hasFix) {
      snprintf(b2, sizeof(b2), "updated %s ago", age);
      d.setColor(UIColor::secondary_txt);
      d.canvasText(236, GP_TOP + 4, b2, ArialMT_Plain_10, 2);
    }
    if (nmea == NULL) {
      d.setColor(UIColor::secondary_txt);
      d.canvasText(120, 70, "Can't access GPS", ArialMT_Plain_16, 1);
      return;
    }
    // satellites
    int sats = nmea->satellitesCount();
    int cy = GP_TOP + 22;
    d.setColor(gpCard());
    d.canvasRoundRect(4, cy, 70, 60, 4, true);
    snprintf(b2, sizeof(b2), "%d", sats);
    d.setColor(UIColor::primary_txt);
    d.canvasText(39, cy, b2, ArialMT_Plain_24, 1);
    d.setColor(UIColor::secondary_txt);
    d.canvasText(39, cy + 27, "satellites", ArialMT_Plain_10, 1);
    int sb = sats <= 0 ? 0 : sats < 4 ? 1 : sats < 7 ? 2 : sats < 10 ? 3 : sats < 13 ? 4 : 5;
    gpBars(d, 14, cy + 55, 5, sb, sb >= 3 ? GP_GOOD : sb == 2 ? GP_FAIR : GP_POOR, 7, 11, 3, 2);
    // position
    d.setColor(gpCard());
    d.canvasRoundRect(80, cy, 156, 60, 4, true);
    if (hasFix) {
      const char* lab[2] = { "LAT", "LON" };
      double v[2] = { nmea->getLatitude() / 1000000., nmea->getLongitude() / 1000000. };
      for (int i = 0; i < 2; i++) {
        d.setColor(UIColor::secondary_txt);
        d.canvasText(86, cy + 4 + i * 19, lab[i], ArialMT_Plain_10);
        snprintf(b2, sizeof(b2), "%.4f", v[i]);
        d.setColor(UIColor::primary_txt);
        d.canvasText(230, cy + 1 + i * 19, b2, ArialMT_Plain_16, 2);
      }
      float mx[5] = { 86, 92, 95, 97, 102 }, my[5] = { (float)cy + 55, (float)cy + 45, (float)cy + 50, (float)cy + 48, (float)cy + 55 };
      d.setColor(UIColor::corp_blue);
      d.canvasFillPolygon(mx, my, 5);
      snprintf(b2, sizeof(b2), "%.0f m", nmea->getAltitude() / 1000.);
      d.setColor(UIColor::primary_txt);
      d.canvasText(230, cy + 39, b2, ArialMT_Plain_16, 2);
    } else {
      d.setColor(UIColor::secondary_txt);
      d.canvasText(158, cy + 22, on ? "Waiting for fix" : "GPS is off", ArialMT_Plain_10, 1);
    }
    // mode and how to toggle
    d.setColor(UIColor::secondary_txt);
    d.canvasText(4, 121, buf, ArialMT_Plain_10);
    d.canvasText(236, 121, "toggle: " PRESS_LABEL, ArialMT_Plain_10, 2);
  }
#endif
#endif
#if UI_MONO
  // ---- graphical Radio / GPS / Recent pages for 128x64 mono OLEDs (content below the
  // header and page dots, rows 18-63) ----
  #define GM_TOP 18
  void gmText(SH1106Display& d, int x, int y, const char* s, uint8_t align = 0, uint16_t col = SH110X_WHITE) {
    d.setTextSize(1);
    d.setColor(col);
    int w = d.getTextWidth(s);
    d.setCursor(align == 1 ? x - w / 2 : align == 2 ? x - w : x, y);
    d.print(s);
  }
  // filled bars for the lit part, outlines for the rest
  void gmBars(SH1106Display& d, int x, int bottom, int n, int lit, int w, int step, int h0, int dh) {
    Adafruit_SH1106G& g = d.gfx();
    for (int i = 0; i < n; i++) {
      int h = h0 + i * dh;
      if (i < lit) g.fillRect(x + i * step, bottom - h + 1, w, h, SH110X_WHITE);
      else g.drawRect(x + i * step, bottom - h + 1, w, h, SH110X_WHITE);
    }
  }
  // ASCII copy of a name (one '?' per non-ASCII character), shortened with ".." to fit
  void gmFit(SH1106Display& d, char* out, size_t n, const char* src, int max_w) {
    char tmp[34];
    char* w = tmp;
    for (const char* p = src; *p && w < tmp + sizeof(tmp) - 1; p++) {
      uint8_t c = (uint8_t)*p;
      if (c >= 0x80 && c < 0xC0) continue;
      *w++ = (c >= 0x80 || c < 0x20) ? '?' : (char)c;
    }
    *w = 0;
    int len = strlen(tmp);
    StrHelper::strncpy(out, tmp, n);
    d.setTextSize(1);
    while (len > 1 && d.getTextWidth(out) > max_w) {
      tmp[--len] = 0;
      snprintf(out, n, "%s..", tmp);
    }
  }

  void renderRadioM(SH1106Display& d) {
    Adafruit_SH1106G& g = d.gfx();
    char b[24];
    snprintf(b, sizeof(b), "%.3f MHz", _node_prefs->freq);
    gmText(d, 0, GM_TOP, b);
    snprintf(b, sizeof(b), "%ddBm", _node_prefs->tx_power_dbm);
    gmText(d, 127, GM_TOP, b, 2);
    // BW / SF / CR chips
    char bw[12];
    snprintf(bw, sizeof(bw), "%.2f", _node_prefs->bw);
    for (int bl = strlen(bw); bl > 0 && (bw[bl - 1] == '0' || bw[bl - 1] == '.'); bl--) {
      char last = bw[bl - 1];
      bw[bl - 1] = 0;
      if (last == '.') break;
    }
    char chips[3][12];
    snprintf(chips[0], sizeof(chips[0]), "BW%s", bw);
    snprintf(chips[1], sizeof(chips[1]), "SF%d", _node_prefs->sf);
    snprintf(chips[2], sizeof(chips[2]), "CR4/%d", _node_prefs->cr);
    int x = 0;
    for (int i = 0; i < 3; i++) {
      d.setTextSize(1);
      int w = d.getTextWidth(chips[i]) + 4;
      g.drawRoundRect(x, GM_TOP + 10, w, 11, 2, SH110X_WHITE);
      gmText(d, x + 2, GM_TOP + 12, chips[i]);
      x += w + 3;
    }
    // noise floor: value, a gauge filled up to the reading (-130 quiet .. -90 noisy), history
    int nf = radio_driver.getNoiseFloor();
    int y = GM_TOP + 24;
    gmText(d, 0, y, "Noise");
    if (nf < 0) snprintf(b, sizeof(b), "%d", nf); else StrHelper::strncpy(b, "--", sizeof(b));
    gmText(d, 127, y, b, 2);
    int gx0 = 33, gx1 = 98;
    g.drawRect(gx0, y + 1, gx1 - gx0, 6, SH110X_WHITE);
    if (nf < 0) {
      int v = nf < -130 ? -130 : nf > -90 ? -90 : nf;
      int fill = (gx1 - gx0 - 2) * (v + 130) / 40;
      if (fill > 0) g.fillRect(gx0 + 1, y + 2, fill, 4, SH110X_WHITE);
    }
    int8_t hist[60];
    int n = _task->noiseHistory(hist, 60);
    int top = y + 10, bot = 63;
    if (n < 2) {
      gmText(d, 64, top + 2, "collecting...", 1);
    } else {
      int lo = hist[0], hi = hist[0];
      for (int i = 1; i < n; i++) { if (hist[i] < lo) lo = hist[i]; if (hist[i] > hi) hi = hist[i]; }
      if (hi - lo < 10) { int mid = (hi + lo) / 2; lo = mid - 5; hi = mid + 5; }
      int px = 0, py = 0;
      for (int i = 0; i < n; i++) {
        int xx = 127 - (n - 1 - i) * 127 / 59;
        int yy = bot - (hist[i] - lo) * (bot - top) / (hi - lo);
        if (i > 0) g.drawLine(px, py, xx, yy, SH110X_WHITE);
        px = xx; py = yy;
      }
    }
  }

  void renderRecentM(SH1106Display& d) {
    Adafruit_SH1106G& g = d.gfx();
    int order[RECENT_KEEP], n = 0;
    for (int i = 0; i < RECENT_KEEP; i++) {          // newest first
      if (recent[i].name[0] == 0) continue;
      int j = n++;
      while (j > 0 && recent[order[j - 1]].seen_s < recent[i].seen_s) { order[j] = order[j - 1]; j--; }
      order[j] = i;
    }
    if (n == 0) { gmText(d, 64, 36, "No recent adverts", 1); return; }
    uint32_t now = uptimeSecs();
    for (int r = 0; r < n && r < 4; r++) {
      const AdvertPath* a = &recent[order[r]];
      int y = GM_TOP + r * 11 + 1;
      // type icon (5 px wide)
      if (a->type == ADV_TYPE_REPEATER) {
        g.drawLine(0, y + 8, 2, y, SH110X_WHITE); g.drawLine(4, y + 8, 2, y, SH110X_WHITE);
        g.drawFastHLine(1, y + 5, 3, SH110X_WHITE);
      } else if (a->type == ADV_TYPE_ROOM) {
        g.fillTriangle(0, y + 4, 2, y + 1, 4, y + 4, SH110X_WHITE);
        g.fillRect(1, y + 4, 3, 4, SH110X_WHITE);
      } else if (a->type == ADV_TYPE_SENSOR) {
        g.drawCircle(2, y + 4, 2, SH110X_WHITE);
      } else {
        g.fillCircle(2, y + 2, 1, SH110X_WHITE);
        g.fillRect(0, y + 5, 5, 3, SH110X_WHITE);
      }
      // age: newest (under 5 min) in a filled pill
      char age[8];
      uint32_t secs = now - a->seen_s;
      if (secs < 60) snprintf(age, sizeof(age), "%lus", (unsigned long)secs);
      else if (secs < 3600) snprintf(age, sizeof(age), "%lum", (unsigned long)(secs / 60));
      else if (secs < 100UL * 3600) snprintf(age, sizeof(age), "%luh", (unsigned long)(secs / 3600));
      else snprintf(age, sizeof(age), "%lud", (unsigned long)(secs / 86400));
      d.setTextSize(1);
      int aw = d.getTextWidth(age);
      int ax = 127 - aw;
      if (secs < 300) {
        g.fillRoundRect(ax - 3, y - 1, aw + 4, 10, 3, SH110X_WHITE);
        gmText(d, ax - 1, y, age, 0, SH110X_BLACK);
        ax -= 3;
      } else {
        gmText(d, ax, y, age);
      }
      // signal bars when heard directly, hop count when relayed
      int sx;
      if (a->hops == 0) {
        sx = ax - 4 - 15;
        int bars = a->rssi == 0 ? 0 : a->rssi > -80 ? 4 : a->rssi > -95 ? 3 : a->rssi > -108 ? 2 : 1;
        gmBars(d, sx, y + 7, 4, bars, 3, 4, 2, 2);
      } else {
        char h[8];
        snprintf(h, sizeof(h), "%dhop", a->hops);
        int hw = d.getTextWidth(h);
        sx = ax - 4 - hw;
        gmText(d, sx, y, h);
      }
      char name[36];
      gmFit(d, name, sizeof(name), a->name, sx - 3 - 8);
      gmText(d, 8, y, name);
    }
  }

  #if ENV_INCLUDE_GPS == 1
  void renderGpsM(SH1106Display& d) {
    Adafruit_SH1106G& g = d.gfx();
    LocationProvider* nmea = sensors.getLocationProvider();
    char b[24];
    bool gps_state = _task->getGPSState();
    bool hw_mismatch = nmea != NULL && nmea->hasHardwareEnableState() && gps_state != nmea->isHardwareEnabled();
    bool on = gps_state && !hw_mismatch;
    bool hasFix = false;
    char age[12] = "";
    if (nmea != NULL) {
      uint32_t fix_age = nmea->getLastFixAge();
      if (fix_age != UINT32_MAX) { formatFixAge(age, sizeof(age), fix_age); hasFix = true; }
    }
    // status: solid dot = fix, ring = searching, small dash = off
    const char* title = nmea == NULL ? "No GPS" : !on ? "GPS off" : hasFix ? "Fix" : "Searching";
    if (nmea != NULL && on && hasFix) g.fillCircle(3, GM_TOP + 3, 3, SH110X_WHITE);
    else if (nmea != NULL && on) g.drawCircle(3, GM_TOP + 3, 3, SH110X_WHITE);
    else g.drawFastHLine(0, GM_TOP + 3, 7, SH110X_WHITE);
    gmText(d, 10, GM_TOP, title);
    if (hasFix) { snprintf(b, sizeof(b), "%s ago", age); gmText(d, 127, GM_TOP, b, 2); }
    if (nmea == NULL) return;
    // satellites box
    int sats = nmea->satellitesCount();
    g.drawRoundRect(0, GM_TOP + 10, 34, 36, 3, SH110X_WHITE);
    snprintf(b, sizeof(b), "%d", sats);
    d.setTextSize(2);
    d.setColor(SH110X_WHITE);
    int w = d.getTextWidth(b);
    d.setCursor(17 - w / 2, GM_TOP + 13);
    d.print(b);
    gmText(d, 17, GM_TOP + 29, "sats", 1);
    int sb = sats <= 0 ? 0 : sats < 4 ? 1 : sats < 7 ? 2 : sats < 10 ? 3 : sats < 13 ? 4 : 5;
    gmBars(d, 5, GM_TOP + 43, 5, sb, 3, 5, 1, 1);
    // position
    if (hasFix) {
      snprintf(b, sizeof(b), "%.4f", nmea->getLatitude() / 1000000.);
      gmText(d, 38, GM_TOP + 11, "LAT"); gmText(d, 127, GM_TOP + 11, b, 2);
      snprintf(b, sizeof(b), "%.4f", nmea->getLongitude() / 1000000.);
      gmText(d, 38, GM_TOP + 22, "LON"); gmText(d, 127, GM_TOP + 22, b, 2);
      g.fillTriangle(38, GM_TOP + 41, 43, GM_TOP + 34, 48, GM_TOP + 41, SH110X_WHITE);   // mountain
      snprintf(b, sizeof(b), "%.0f m", nmea->getAltitude() / 1000.);
      gmText(d, 127, GM_TOP + 34, b, 2);
    } else {
      gmText(d, 81, GM_TOP + 22, on ? "Waiting for fix" : "GPS is off", 1);
    }
  }
  #endif
#endif

  void renderBatteryIndicator(DisplayDriver& display, uint16_t batteryMilliVolts) {
    // Convert millivolts to percentage
#ifndef BATT_MIN_MILLIVOLTS
  #define BATT_MIN_MILLIVOLTS 3000
#endif
#ifndef BATT_MAX_MILLIVOLTS
  #define BATT_MAX_MILLIVOLTS 4200
#endif
    const int minMilliVolts = BATT_MIN_MILLIVOLTS;
    const int maxMilliVolts = BATT_MAX_MILLIVOLTS;
    int batteryPercentage = ((batteryMilliVolts - minMilliVolts) * 100) / (maxMilliVolts - minMilliVolts);
    if (batteryPercentage < 0) batteryPercentage = 0; // Clamp to 0%
    if (batteryPercentage > 100) batteryPercentage = 100; // Clamp to 100%

    // battery icon
    int iconWidth = 24;
    int iconHeight = 10;
    int iconX = display.width() - iconWidth - 5; // Position the icon near the top-right corner
    int iconY = 0;
    display.setColor(UIColor::title_txt);

    // battery outline
    display.drawRect(iconX, iconY, iconWidth, iconHeight);

    // battery "cap"
    display.fillRect(iconX + iconWidth, iconY + (iconHeight / 4), 3, iconHeight / 2);

    // fill the battery based on the percentage
    int fillWidth = (batteryPercentage * (iconWidth - 4)) / 100;
    display.fillRect(iconX + 2, iconY + 2, fillWidth, iconHeight - 4);

    // while charging, show a bolt (or a plug once full) just left of the battery,
    // keeping the fill bar itself clean and uninterrupted
    bool charging = board.isExternalPowered();
    if (charging) {
      // There's no charge-complete signal on most boards, so "full" is a high
      // voltage band rather than an exact 100% (a real pack rarely reads 4.2V).
      const int BATT_FULL_PCT = 95;
      const uint8_t* symbol = (batteryPercentage >= BATT_FULL_PCT) ? plug_icon : charging_icon;
      display.setColor(UIColor::title_txt);
      display.drawXbm(iconX - 9, iconY + 1, symbol, 8, 8);
    }

    // show muted icon if buzzer is muted (shifted further left when the charging
    // icon already occupies the slot immediately left of the battery)
#ifdef PIN_BUZZER
    if (_task->isBuzzerQuiet()) {
      display.setColor(UIColor::warning_txt);
      display.drawXbm(iconX - (charging ? 18 : 9), iconY + 1, muted_icon, 8, 8);
    }
#endif

#if UI_HAS_JOYSTICK
    // show lock icon left of the other icons when buttons are locked
    if (_task->isLocked()) {
      int x = iconX - (charging ? 18 : 9);
  #ifdef PIN_BUZZER
      if (_task->isBuzzerQuiet()) x -= 9;
  #endif
      display.setColor(UIColor::title_txt);
      display.drawXbm(x, iconY + 1, lock_icon, 8, 8);
    }
#endif
  }

  CayenneLPP sensors_lpp;
  int sensors_nb = 0;
  bool sensors_scroll = false;
  int sensors_scroll_offset = 0;
  int next_sensors_refresh = 0;

  void refresh_sensors() {
    if (millis() > next_sensors_refresh) {
      sensors_lpp.reset();
      sensors_nb = 0;
      sensors_lpp.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      sensors.querySensors(0xFF, sensors_lpp);
      LPPReader reader (sensors_lpp.getBuffer(), sensors_lpp.getSize());
      uint8_t channel, type;
      while(reader.readHeader(channel, type)) {
        reader.skipData(type);
        sensors_nb ++;
      }
      sensors_scroll = sensors_nb > UI_RECENT_LIST_SIZE;
      if (display.isEink()) // preserve eink displays
        next_sensors_refresh = millis() + 60000; // refresh sensor values every 1 min
      else
        next_sensors_refresh = millis() + 5000; // refresh sensor values every 5 sec
    }
  }

public:
  HomeScreen(UITask* task, mesh::RTCClock* rtc, SensorManager* sensors, NodePrefs* node_prefs)
     : _task(task), _rtc(rtc), _sensors(sensors), _node_prefs(node_prefs), _page(0),
       _shutdown_init(false), sensors_lpp(200)
  {
    memset(recent, 0, sizeof(recent));
    recent_next_idx = 0;
  }

#if EMBER_UI
  void addToRecents(ContactInfo &contact, uint8_t hops = 0, int16_t rssi = 0) {
    // same node again: update its row; otherwise reuse an empty or the oldest row
    int slot = -1, oldest = 0;
    for (int i = 0; i < RECENT_KEEP; i++) {
      if (recent[i].name[0] && memcmp(recent[i].key, contact.id.pub_key, 4) == 0) { slot = i; break; }
      if (recent[oldest].name[0] && (!recent[i].name[0] || recent[i].seen_s < recent[oldest].seen_s))
        oldest = i;
    }
    AdvertPath* p = &recent[slot >= 0 ? slot : oldest];
    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    if (p->name[0] == 0) StrHelper::strncpy(p->name, "?", sizeof(p->name));
    memcpy(p->key, contact.id.pub_key, 4);
    p->recv_timestamp = _rtc->getCurrentTime();
    p->seen_s = uptimeSecs();
    p->type = contact.type;
    p->hops = hops;
    p->rssi = rssi;
  }
#else
  void addToRecents(ContactInfo &contact) {
    auto p = &recent[recent_next_idx];
    recent_next_idx = (recent_next_idx + 1) % UI_RECENT_LIST_SIZE;

    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    p->recv_timestamp = _rtc->getCurrentTime();
  }
#endif

#if UI_DISCOVER_SCREEN
  bool sendDiscoverRequest() {
    uint8_t cmd_bytes[6];
    cmd_bytes[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1; // DISCOVER_REQ | prefix only
    cmd_bytes[1] = 0xFF;     // Repeaters
    _task->getMesh()->getRNG()->random((uint8_t *) &disc_node_req_tag, 4);  // generate random tag
    memcpy(&cmd_bytes[2], &disc_node_req_tag, 4);
    disc_nodes_count = 0;
    mesh::Packet* req = _task->getMesh()->createControlData(cmd_bytes, sizeof(cmd_bytes));
    if (req) {
      _task->getMesh()->sendZeroHop(req);
      discovery_req_time = millis();
      return true;
    }
    return false;
  }

  void handleDiscoverResponse(const mesh::Packet* packet) {
    if (disc_nodes_count < DISCOVERED_NODES_TABLE_SIZE && memcmp(&packet->payload[2], &disc_node_req_tag, 4) == 0) {
      auto d = &discovered[disc_nodes_count++];
      memcpy(d->pubkey_prefix, &packet->payload[6], 8);
      d->type = packet->payload[0] & 0xF;
      d->snr_out = ((int8_t)packet->payload[1]) / 4.0;
      d->snr_in = radio_driver.getLastSNR();
      ContactInfo* c = _task->getMesh()->lookupContactByPubKey(&packet->payload[6], 8);
      if (c != NULL) {
        strncpy(d->name, c->name, 32);
      } else {
        d->name[0] = 0;
      }
    }
  }
#endif

  void poll() override {
    if (_shutdown_init && !_task->isButtonPressed()) {  // must wait for USR button to be released
      _task->shutdown();
    }
  }

  int render(DisplayDriver& display) override {
    display.setColor(UIColor::title_bkg);
    display.fillRect(0, 0, display.width(), 12);
    char tmp[80];
    // node name
    display.setTextSize(1);
    display.setColor(UIColor::title_txt);
    char filtered_name[sizeof(_node_prefs->node_name)];
    display.translateUTF8ToBlocks(filtered_name, _node_prefs->node_name, sizeof(filtered_name));
    display.setCursor(0, 2);
    display.print(filtered_name);

    // battery voltage
    renderBatteryIndicator(display, _task->getBattMilliVolts());

    // curr page indicator
#if UI_THEMES
    display.setColor(UIColor::corp_blue);   // accent colour so dots stay visible on every theme
#else
    if (UIColor::title_bkg == UIColor::window_bkg) {
      display.setColor(UIColor::title_txt);
    } else {
      display.setColor(UIColor::title_bkg);
    }
#endif
    int y = 14;
#if EMBER_UI
    // more pages in this build: tighten the dot spacing so they all fit
    int step = (HomePage::Count > 1 && 120 / (HomePage::Count - 1) < 10) ? 120 / (HomePage::Count - 1) : 10;
#else
    int step = 10;
#endif
    int x = display.width() / 2 - (step * (HomePage::Count-1)) / 2;
    for (uint8_t i = 0; i < HomePage::Count; i++, x += step) {
      if (i == _page) {
        display.fillRect(x-1, y-1, 4, 4);
      } else {
        display.fillRect(x, y, 2, 2);
      }
    }

    if (_page == HomePage::FIRST) {
      static constexpr uint32_t MIN_VALID_RTC_EPOCH = 1735689600UL; // 2025-01-01 00:00:00 UTC
      uint32_t raw_now = _rtc->getCurrentTime();
      bool rtc_valid = (raw_now >= MIN_VALID_RTC_EPOCH);
      const bool compact_screen = (display.height() < 120);

      char time_str[12] = "--:--";
      char date_str[12] = "";
      if (_node_prefs->ui_show_clock) {
        if (rtc_valid) {
#if EMBER_UI
          DateTime dt (toLocalTime(raw_now, _node_prefs));
          const char* ampm;
          char hhmm[8];
          formatClock(dt, _node_prefs->ui_clock24, hhmm, sizeof(hhmm), &ampm);
          snprintf(time_str, sizeof(time_str), *ampm ? "%s %s" : "%s", hhmm, ampm);
          if (!_node_prefs->ui_clock24) {   // US style date with the 12-hour clock
            snprintf(date_str, sizeof(date_str), compact_screen ? "%02d/%02d/%02d" : "%02d/%02d/%d",
                     dt.month(), dt.day(), compact_screen ? dt.year() % 100 : dt.year());
          } else
#else
          uint32_t local_now = (uint32_t)((int64_t)raw_now + (int64_t)(_node_prefs->tz_offset * 3600.0f));
          DateTime dt (local_now);
          snprintf(time_str, sizeof(time_str), "%02d:%02d", dt.hour(), dt.minute());
#endif
          if (compact_screen) {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%02d", dt.day(), dt.month(), dt.year() % 100);
          } else {
            snprintf(date_str, sizeof(date_str), "%02d/%02d/%d", dt.day(), dt.month(), dt.year());
          }
        } else {
          strcpy(date_str, compact_screen ? "--/--/--" : "--/--/----");
        }
      }

      if (_node_prefs->ui_show_clock && compact_screen) {
        display.setColor(UIColor::primary_txt);
        display.setTextSize(1);
        snprintf(tmp, sizeof(tmp), "MSG:%d", _task->getMsgCount());
        display.drawTextLeftAlign(0, 19, tmp);
        display.setColor(UIColor::secondary_txt);
        display.drawTextRightAlign(display.width() - 1, 19, date_str);

        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        display.setTextSize(1);
        display.drawTextCentered(display.width() / 2, 29, time_str);
        IPAddress ip = WiFi.localIP();
        snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        display.drawTextCentered(display.width() / 2, 40, tmp);
        #else
        display.setTextSize(2);
        display.drawTextCentered(display.width() / 2, 30, time_str);
        #endif

        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 51, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          snprintf(tmp, sizeof(tmp), "Pin:%lu", (unsigned long)_task->getBLEPin());
          display.drawTextCentered(display.width() / 2, 51, tmp);
        }
      } else {
        display.setColor(UIColor::primary_txt);
        #ifdef ENABLE_WIFI_INTERFACE
        // smaller unread message ui for wifi variants
        display.setTextSize(1);
        sprintf(tmp, "Unread Msg: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #else
        // larger unread message ui for non wifi variants
        display.setTextSize(2);
        sprintf(tmp, "MSG: %d", _task->getMsgCount());
        display.drawTextCentered(display.width() / 2, 22, tmp);
        #endif
        if (_node_prefs->ui_show_clock) {
          display.setTextSize(3);
          display.drawTextCentered(display.width() / 2, 60, time_str);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 80, date_str);
        }
        #ifdef ENABLE_WIFI_INTERFACE
          IPAddress ip = WiFi.localIP();
          snprintf(tmp, sizeof(tmp), "IP: %d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
          display.setTextSize(1);
          display.drawTextCentered(display.width() / 2, 32, tmp);
        #endif
        if (_task->hasConnection()) {
          display.setColor(UIColor::warning_txt);
          display.setTextSize(1);
          if (_node_prefs->ui_show_clock)
            display.drawTextCentered(display.width() / 2, 110, "< Connected >");
          else
            display.drawTextCentered(display.width() / 2, 43, "< Connected >");
        } else if (_task->getBLEPin() != 0) { // BT pin
          display.setColor(UIColor::warning_txt);
          sprintf(tmp, "Pin:%lu", (unsigned long)_task->getBLEPin());
          if (_node_prefs->ui_show_clock) {
            display.setTextSize(1);
            display.drawTextCentered(display.width() / 2, 110, tmp);
          } else {
            display.setTextSize(2);
            display.drawTextCentered(display.width() / 2, 43, tmp);
          }
        }
      }
    } else if (_page == HomePage::RECENT) {
#if UI_THEMES
      renderRecentG((ST7789Display&) display);
#elif UI_MONO
      renderRecentM((SH1106Display&) display);
#else
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0, k = recent_next_idx; i < UI_RECENT_LIST_SIZE; i++, k = (k + 1) % UI_RECENT_LIST_SIZE) {
        auto a = &recent[k];
        if (a->name[0] == 0) continue;  // empty slot
        int secs = _rtc->getCurrentTime() - a->recv_timestamp;
        if (secs < 60) {
          sprintf(tmp, "%ds", secs);
        } else if (secs < 60*60) {
          sprintf(tmp, "%dm", secs / 60);
        } else {
          sprintf(tmp, "%dh", secs / (60*60));
        }

        int timestamp_width = display.getTextWidth(tmp);
        int max_name_width = display.width() - timestamp_width - 1;

        char filtered_recent_name[sizeof(a->name)];
        display.translateUTF8ToBlocks(filtered_recent_name, a->name, sizeof(filtered_recent_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_recent_name);
        display.setCursor(display.width() - timestamp_width - 1, y);
        display.print(tmp);
        y += 11;
      }
      if (y == 20) {
        display.drawTextCentered(display.width() / 2, 32, "No recent adverts");
      }
#endif
    } else if (_page == HomePage::RADIO) {
#if UI_THEMES
      renderRadioG((ST7789Display&) display);
#elif UI_MONO
      renderRadioM((SH1106Display&) display);
#else
      display.setColor(UIColor::primary_txt);
      display.setTextSize(1);
      // freq / sf
      display.setCursor(0, 20);
      sprintf(tmp, "FQ: %06.3f   SF: %d", _node_prefs->freq, _node_prefs->sf);
      display.print(tmp);

      display.setCursor(0, 31);
      sprintf(tmp, "BW: %03.2f     CR: %d", _node_prefs->bw, _node_prefs->cr);
      display.print(tmp);

      // tx power,  noise floor
      display.setCursor(0, 42);
      sprintf(tmp, "TX: %ddBm", _node_prefs->tx_power_dbm);
      display.print(tmp);
      display.setCursor(0, 53);
      sprintf(tmp, "Noise floor: %d", radio_driver.getNoiseFloor());
      display.print(tmp);
#endif
#ifdef BLE_PIN_CODE
    } else if (_page == HomePage::BLUETOOTH) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18,
          _task->isBluetoothEnabled() ? bluetooth_on : bluetooth_off,
          32, 32);
      display.setColor(UIColor::secondary_txt);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, 64 - 11, "toggle: " PRESS_LABEL);
#endif
    } else if (_page == HomePage::ADVERT) {
      display.setColor(UIColor::corp_blue);
      display.drawXbm((display.width() - 32) / 2, 18, advert_icon, 32, 32);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, 64 - 11, "advert: " PRESS_LABEL);
#if ENV_INCLUDE_GPS == 1
    } else if (_page == HomePage::GPS) {
  #if UI_THEMES
      renderGpsG((ST7789Display&) display);
  #elif UI_MONO
      renderGpsM((SH1106Display&) display);
  #else
      LocationProvider* nmea = sensors.getLocationProvider();
      char buf[50];
      int y = 18;
      bool gps_state = _task->getGPSState();
      bool hw_gps_state = nmea != NULL && nmea->isHardwareEnabled();
      uint32_t period = nmea != NULL ? nmea->getGpsPeriod() : 0;
      char fix_buf[12] = "";
      bool hasFix = false;
      if (nmea != NULL) {
        uint32_t fix_age = nmea->getLastFixAge();
        if (fix_age == UINT32_MAX) {
          strcpy(fix_buf, "no fix");
        } else {
          formatFixAge(fix_buf, sizeof(fix_buf), fix_age);
          hasFix = true;
        }
      }
      if (nmea != NULL && nmea->hasHardwareEnableState() && gps_state != hw_gps_state) {
        strcpy(buf, gps_state ? "gps off(hw)" : "gps off(sw)");
      } else if (!gps_state) {
        strcpy(buf, "gps off");
      } else if (period == 0) {
        strcpy(buf, "gps on");
      } else {
        char per[12];
        formatGpsPeriod(per, sizeof(per), period);
        snprintf(buf, sizeof(buf), "%s (%s)", nmea != NULL && nmea->isActive() ? "active" : "sleep", per);
      }
      display.setColor(UIColor::primary_txt);
      display.drawTextLeftAlign(0, y, buf);
      if (nmea == NULL) {
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "Can't access GPS");
      } else {
        display.setColor(UIColor::primary_txt);
        display.drawTextRightAlign(display.width()-1, y, fix_buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "sat");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%d", nmea->satellitesCount());
        display.drawTextRightAlign(display.width()-1, y, buf);
        if (!hasFix) return 5000;
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "pos");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.4f %.4f",
          nmea->getLatitude()/1000000., nmea->getLongitude()/1000000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
        display.setColor(UIColor::secondary_txt);
        display.drawTextLeftAlign(0, y, "alt");
        display.setColor(UIColor::primary_txt);
        sprintf(buf, "%.2f", nmea->getAltitude()/1000.);
        display.drawTextRightAlign(display.width()-1, y, buf);
        y = y + 12;
      }
  #endif
#endif
#if UI_SENSORS_PAGE == 1
    } else if (_page == HomePage::SENSORS) {
      int y = 18;
      refresh_sensors();
      if (sensors_nb == 0) {
        display.setColor(UIColor::primary_txt);
        display.drawTextCentered(display.width() / 2, 32, "No sensor readings");
        return 5000;
      }
      char buf[30];
      char name[30];
      LPPReader r(sensors_lpp.getBuffer(), sensors_lpp.getSize());

      for (int i = 0; i < sensors_scroll_offset; i++) {
        uint8_t channel, type;
        r.readHeader(channel, type);
        r.skipData(type);
      }

      for (int i = 0; i < (sensors_scroll?UI_RECENT_LIST_SIZE:sensors_nb); i++) {
        uint8_t channel, type;
        if (!r.readHeader(channel, type)) { // reached end, reset
          r.reset();
          r.readHeader(channel, type);
        }

        display.setCursor(0, y);
        float v;
        switch (type) {
          case LPP_GPS: // GPS
            float lat, lon, alt;
            r.readGPS(lat, lon, alt);
            strcpy(name, "gps"); sprintf(buf, "%.4f %.4f", lat, lon);
            break;
          case LPP_VOLTAGE:
            r.readVoltage(v);
            strcpy(name, "voltage"); sprintf(buf, "%6.2f", v);
            break;
          case LPP_CURRENT:
            r.readCurrent(v);
            strcpy(name, "current"); sprintf(buf, "%.3f", v);
            break;
          case LPP_TEMPERATURE:
            r.readTemperature(v);
            strcpy(name, "temperature"); sprintf(buf, "%.2f", v);
            break;
          case LPP_RELATIVE_HUMIDITY:
            r.readRelativeHumidity(v);
            strcpy(name, "humidity"); sprintf(buf, "%.2f", v);
            break;
          case LPP_BAROMETRIC_PRESSURE:
            r.readPressure(v);
            strcpy(name, "pressure"); sprintf(buf, "%.2f", v);
            break;
          case LPP_ALTITUDE:
            r.readAltitude(v);
            strcpy(name, "altitude"); sprintf(buf, "%.0f", v);
            break;
          case LPP_POWER:
            r.readPower(v);
            strcpy(name, "power"); sprintf(buf, "%6.2f", v);
            break;
          default:
            r.skipData(type);
            strcpy(name, "unk"); sprintf(buf, "");
        }
        display.setCursor(0, y);
        display.setColor(UIColor::secondary_txt);
        display.print(name);
        display.setColor(UIColor::primary_txt);
        display.setCursor(
          display.width()-display.getTextWidth(buf)-1, y
        );
        display.print(buf);
        y = y + 12;
      }
      if (sensors_scroll) sensors_scroll_offset = (sensors_scroll_offset+1)%sensors_nb;
      else sensors_scroll_offset = 0;
#endif
#if UI_DISCOVER_SCREEN
    } else if (_page == HomePage::DISCOVERY) {
      int count = disc_nodes_count;
      display.setColor(UIColor::primary_txt);
      int y = 20;
      for (int i = 0; i < count; i++, y += 11) {
        char name[32];
        auto a = &discovered[i];
        if ((a->name[0] == 0) || !_node_prefs->ui_nd_name) {
          mesh::Utils::toHex(name, a->pubkey_prefix, 4);
        } else {
          strncpy(name, a->name, 32);
        }
        char filtered_name[sizeof(name)];
        char snr_s[12];
        if (strlen(name) <= 8) { // display snr_o
          sprintf(snr_s, "%02.1f>%02.1f", a->snr_out, a->snr_in);
        } else {
          sprintf(snr_s, "%02.1f", a->snr_in);
        }
        int snr_width = display.getTextWidth(snr_s);
        int max_name_width = display.width() - snr_width - 1;
        display.translateUTF8ToBlocks(filtered_name, name, sizeof(filtered_name));
        display.drawTextEllipsized(0, y, max_name_width, filtered_name);
        display.setCursor(display.width() - snr_width - 1, y);
        display.print(snr_s);
      }
      if (millis() < discovery_req_time + 5000) {
        return 1000; // more frequent updates just after req
      } else if (count < DISCOVERED_NODES_TABLE_SIZE -1) { // show only 5 sec after last disc
        y = 10 + 11 * DISCOVERED_NODES_TABLE_SIZE;
        display.drawTextCentered(display.width() / 2, y, "discover: " PRESS_LABEL);
      }
#endif
#if EMBER_UI
  #if UI_THEMES
    } else if (_page == HomePage::THEME) {
      uint8_t t = _node_prefs->ui_theme < UI_THEME_COUNT ? _node_prefs->ui_theme : 0;
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      display.drawTextCentered(display.width() / 2, 18, "Theme");
      display.setColor(UIColor::primary_txt);
      display.setTextSize(2);
      display.drawTextCentered(display.width() / 2, 29, UI_THEMES_LIST[t].name);
      display.setTextSize(1);
      display.setColor(UIColor::secondary_txt);
      display.drawTextCentered(display.width() / 2, 64 - 11, "next: " PRESS_LABEL);
  #endif
    } else if (_page == HomePage::CLOCK_FMT) {
      static const char* fmt_names[] = { "12h + DST", "12h", "24h + DST", "24h" };
      renderSettingPage(display, "Clock", fmt_names[(_node_prefs->ui_clock24 ? 2 : 0) + (_node_prefs->ui_dst ? 0 : 1)]);
    } else if (_page == HomePage::TIME_ZONE) {
      char tz[24];
      formatTimeZone(_node_prefs->tz_offset, tz, sizeof(tz));
      renderSettingPage(display, "Time zone", tz);
    } else if (_page == HomePage::RPT_TIME) {
      renderSettingPage(display, "Time from repeaters", _node_prefs->ui_rpt_time ? "On" : "Off");
  #if defined(UI_CHARGE_CLOCK) && defined(P_LORA_TX_LED)
    } else if (_page == HomePage::LED_BREATHE) {
      renderSettingPage(display, "LED on USB", _node_prefs->ui_led_breathe ? "Breathe" : "Normal");
  #endif
  #ifdef UI_CHARGE_CLOCK
    } else if (_page == HomePage::CHARGE_CLOCK) {
    #if UI_MONO
      static const char* cc_names[] = { "Off", "Classic", "Flip" };
      renderSettingPage(display, "Standby clock", cc_names[_node_prefs->ui_charge_clock < 3 ? _node_prefs->ui_charge_clock : 1]);
    } else if (_page == HomePage::CLOCK_BATT) {
      renderSettingPage(display, "Clock on battery", _node_prefs->ui_clock_batt ? "On" : "Off");
    } else if (_page == HomePage::CLOCK_SPEED) {
      static const char* sp_names[] = { "1 (slowest)", "2", "3", "4", "5 (fastest)" };
      uint8_t sp = _node_prefs->ui_drift_speed;
      renderSettingPage(display, "Clock drift speed", sp_names[(sp >= 1 && sp <= 5 ? sp : 3) - 1]);
    #else
      static const char* cc_names[] = { "Off", "Wide", "Tall", "Flip", "Tall flip", "Nixie", "Tall nixie" };
      renderSettingPage(display, "Charging clock", cc_names[_node_prefs->ui_charge_clock < 7 ? _node_prefs->ui_charge_clock : 1]);
    #endif
    } else if (_page == HomePage::SCREEN_FLIP) {
      renderSettingPage(display, "Screen", _node_prefs->ui_flip ? "Upside down" : "Normal");
  #endif
#endif
#ifndef UI_NO_HIBERNATE
    } else if (_page == HomePage::SHUTDOWN) {
      display.setColor(UIColor::corp_blue);
      display.setTextSize(1);
      if (_shutdown_init) {
        display.setColor(UIColor::warning_txt);
        display.drawTextCentered(display.width() / 2, 34, "hibernating...");
      } else {
        display.setColor(UIColor::secondary_txt);
        display.drawXbm((display.width() - 32) / 2, 18, power_icon, 32, 32);
        display.drawTextCentered(display.width() / 2, 64 - 11, "hibernate:" PRESS_LABEL);
      }
#endif
    }
    return 5000;   // next render after 5000 ms
  }

  bool handleInput(char c) override {
    if (c == KEY_LEFT || c == KEY_PREV) {
      _page = (_page + HomePage::Count - 1) % HomePage::Count;
      return true;
    }
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      _page = (_page + 1) % HomePage::Count;
      if (_page == HomePage::RECENT) {
        _task->showAlert("Recent adverts", 800);
      }
#if UI_DISCOVER_SCREEN
      if (_page == HomePage::DISCOVERY) {
        _task->showAlert("Repeater disc", 800);
      }
#endif
      return true;
    }
#ifdef BLE_PIN_CODE
    if (c == KEY_ENTER && _page == HomePage::BLUETOOTH) {
      if (_task->isBluetoothEnabled()) {  // toggle Bluetooth on/off
        _task->disableBluetooth();
      } else {
        _task->enableBluetooth();
      }
      return true;
    }
#endif
    if (c == KEY_ENTER && _page == HomePage::ADVERT) {
      _task->notify(UIEventType::ack);

      mesh::Packet* pkt;
      if (_node_prefs->advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name);
      } else {
        pkt = _task->getMesh()->createSelfAdvert(_node_prefs->node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        _task->getMesh()->sendZeroHop(pkt);
        _task->showAlert("Advert sent!", 1000);
      } else {
        _task->showAlert("Advert failed..", 1000);
      }
      return true;
    }
#if ENV_INCLUDE_GPS == 1
    if (c == KEY_ENTER && _page == HomePage::GPS) {
      if (_node_prefs->ui_gps_action == 1) _task->triggerGPS(); else _task->toggleGPS();
      return true;
    }
#endif
#if UI_SENSORS_PAGE == 1
    if (c == KEY_ENTER && _page == HomePage::SENSORS) {
      _task->toggleGPS();
      next_sensors_refresh=0;
      return true;
    }
#endif
#if UI_DISCOVER_SCREEN
    if (c == KEY_ENTER && _page == HomePage::DISCOVERY) {
      if (millis() > discovery_req_time + 5000) { // rate limiter
        sendDiscoverRequest();
      }
      return true;
    }
    if (c == KEY_SELECT && _page == HomePage::DISCOVERY) {
      _node_prefs->ui_nd_name = !_node_prefs->ui_nd_name;
      return true;
    }
#endif
#if EMBER_UI
  #if UI_THEMES
    if (c == KEY_ENTER && _page == HomePage::THEME) {
      _node_prefs->ui_theme = applyUITheme((_node_prefs->ui_theme + 1) % UI_THEME_COUNT);
      _task->savePrefsSoon();
      return true;
    }
  #endif
    if (c == KEY_ENTER && _page == HomePage::CLOCK_FMT) {
      // cycle: 12h + DST -> 12h -> 24h + DST -> 24h
      int s = ((_node_prefs->ui_clock24 ? 2 : 0) + (_node_prefs->ui_dst ? 0 : 1) + 1) % 4;
      _node_prefs->ui_clock24 = s >= 2;
      _node_prefs->ui_dst = (s % 2) == 0;
      _task->savePrefsSoon();
      return true;
    }
    if (c == KEY_ENTER && _page == HomePage::TIME_ZONE) {
      _node_prefs->tz_offset = nextTimeZone(_node_prefs->tz_offset);
      _task->savePrefsSoon();
      return true;
    }
  #ifdef UI_CHARGE_CLOCK
    if (c == KEY_ENTER && _page == HomePage::CHARGE_CLOCK) {
    #if UI_MONO
      // cycle: Classic -> Flip -> Off
      _node_prefs->ui_charge_clock = (_node_prefs->ui_charge_clock + 1) % 3;
    #else
      // cycle: Wide -> Tall -> Flip -> Tall flip -> Nixie -> Tall nixie -> Off
      _node_prefs->ui_charge_clock = (_node_prefs->ui_charge_clock + 1) % 7;
    #endif
      _task->savePrefsSoon();
      return true;
    }
    #if UI_MONO
    if (c == KEY_ENTER && _page == HomePage::CLOCK_BATT) {
      _node_prefs->ui_clock_batt = !_node_prefs->ui_clock_batt;
      _task->savePrefsSoon();
      return true;
    }
    if (c == KEY_ENTER && _page == HomePage::CLOCK_SPEED) {
      uint8_t sp = _node_prefs->ui_drift_speed;
      _node_prefs->ui_drift_speed = (sp >= 1 && sp < 5) ? sp + 1 : 1;   // 1 -> 2 -> ... -> 5 -> 1
      _task->savePrefsSoon();
      return true;
    }
    #endif
    if (c == KEY_ENTER && _page == HomePage::SCREEN_FLIP) {
      _node_prefs->ui_flip = !_node_prefs->ui_flip;
      _task->savePrefsSoon();
      return true;
    }
    if (c == KEY_ENTER && _page == HomePage::RPT_TIME) {
      _node_prefs->ui_rpt_time = !_node_prefs->ui_rpt_time;
      _task->savePrefsSoon();
      return true;
    }
  #if defined(UI_CHARGE_CLOCK) && defined(P_LORA_TX_LED)
    if (c == KEY_ENTER && _page == HomePage::LED_BREATHE) {
      _node_prefs->ui_led_breathe = !_node_prefs->ui_led_breathe;
      _task->savePrefsSoon();
      return true;
    }
  #endif
  #endif
#endif
#ifndef UI_NO_HIBERNATE
    if (c == KEY_ENTER && _page == HomePage::SHUTDOWN) {
      _shutdown_init = true;  // need to wait for button to be released
      return true;
    }
#endif
    return false;
  }
};

#ifndef UI_MSG_PREVIEW_SIZE
  #define UI_MSG_PREVIEW_SIZE 78
#endif

class MsgPreviewScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;

  struct MsgEntry {
    uint32_t timestamp;
    char origin[62];
    char msg[UI_MSG_PREVIEW_SIZE];
  };
  #define MAX_UNREAD_MSGS   32
  int num_unread;
  int head = MAX_UNREAD_MSGS - 1; // index of latest unread message
  MsgEntry unread[MAX_UNREAD_MSGS];

public:
  MsgPreviewScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { num_unread = 0; }

  void addPreview(uint8_t path_count, const char* from_name, const char* msg) {
    head = (head + 1) % MAX_UNREAD_MSGS;
    if (num_unread < MAX_UNREAD_MSGS) num_unread++;

    auto p = &unread[head];
    p->timestamp = _rtc->getCurrentTime();
    if (path_count == 0xFF) {
      snprintf(p->origin, sizeof(p->origin), "(D) %s:", from_name);
    } else {
      snprintf(p->origin, sizeof(p->origin), "(%d) %s:", (uint32_t) path_count, from_name);
    }
    StrHelper::strncpy(p->msg, msg, sizeof(p->msg));
  }

  int render(DisplayDriver& display) override {
    char tmp[16];
    display.setCursor(0, 0);
    display.setTextSize(1);
    display.setColor(UIColor::corp_blue);
    sprintf(tmp, "Unread: %d", num_unread);
    display.print(tmp);

    auto p = &unread[head];

    int secs = _rtc->getCurrentTime() - p->timestamp;
    if (secs < 60) {
      sprintf(tmp, "%ds", secs);
    } else if (secs < 60*60) {
      sprintf(tmp, "%dm", secs / 60);
    } else {
      sprintf(tmp, "%dh", secs / (60*60));
    }
    display.setCursor(display.width() - display.getTextWidth(tmp) - 2, 0);
    display.print(tmp);

    display.drawRect(0, 11, display.width(), 1);  // horiz line

    display.setCursor(0, 14);
    display.setColor(UIColor::secondary_txt);
    char filtered_origin[sizeof(p->origin)];
    display.translateUTF8ToBlocks(filtered_origin, p->origin, sizeof(filtered_origin));
    display.print(filtered_origin);

    display.setCursor(0, 25);
    display.setColor(UIColor::primary_txt);
    char filtered_msg[sizeof(p->msg)];
    display.translateUTF8ToBlocks(filtered_msg, p->msg, sizeof(filtered_msg));
    display.printWordWrap(filtered_msg, display.width());

    return display.isEink() ? 10000 : 1000; // 10 s for eink
  }

  bool handleInput(char c) override {
    if (c == KEY_NEXT || c == KEY_RIGHT) {
      head = (head + MAX_UNREAD_MSGS - 1) % MAX_UNREAD_MSGS;
      num_unread--;
      if (num_unread == 0) {
        _task->gotoHomeScreen();
      }
      return true;
    }
    if (c == KEY_ENTER) {
      num_unread = 0;  // clear unread queue
      _task->gotoHomeScreen();
      return true;
    }
    return false;
  }
};

#ifdef UI_CHARGE_CLOCK
// ---------------------------------------------------------------------------
// Charging clock: shown (dimmed) instead of switching the screen off while on USB power
// ---------------------------------------------------------------------------
#ifndef CHARGE_CLOCK_DIM_DAY
  #define CHARGE_CLOCK_DIM_DAY    70    // backlight level 0-255
#endif
#ifndef CHARGE_CLOCK_DIM_NIGHT
  #define CHARGE_CLOCK_DIM_NIGHT  14    // 10 PM - 7 AM
#endif
#define CC_FADE_OUT_MS  700     // current screen dims to dark
#define CC_FADE_IN_MS   1200    // clock fades up to its dim level
#define CC_FADE_UP_MS   250     // button press: back up to full brightness
#ifndef CHARGE_CLOCK_PULSE_NIGHT
  #define CHARGE_CLOCK_PULSE_NIGHT 60   // peak of the new-message breathing at night
#endif
static constexpr uint32_t CC_MIN_VALID_EPOCH = 1735689600UL;   // 2025-01-01

#if UI_THEMES
// clock styles (NodePrefs::ui_charge_clock)
enum ChargeClockStyle : uint8_t { CC_OFF = 0, CC_WIDE, CC_TALL, CC_FLIP, CC_FLIP_TALL, CC_NIXIE, CC_NIXIE_TALL, CC_STYLE_COUNT };

// nixie tube colours (fixed: real nixies are always orange)
#define NX_BG       RGB565(0x08,0x05,0x04)
#define NX_DEPTH1   RGB565(0x22,0x08,0x0E)
#define NX_DEPTH2   RGB565(0x3A,0x0C,0x12)
#define NX_MESH     RGB565(0x30,0x0E,0x0C)
#define NX_MESH_LIT RGB565(0x78,0x24,0x0E)
#define NX_GLASS    RGB565(0x46,0x28,0x28)
#define NX_GLOW1    RGB565(0x6E,0x16,0x06)
#define NX_GLOW2    RGB565(0xC8,0x3C,0x0A)
#define NX_STROKE   RGB565(0xFF,0x82,0x1E)
#define NX_CORE     RGB565(0xFF,0xE8,0xAA)
#define NX_SOCKET   NX_DEPTH1  // shares the tube shade (keeps a palette slot free)
#define NX_AMBER    RGB565(0xD2,0x78,0x32)
#define NX_DIM      RGB565(0x82,0x48,0x24)
#define NX_GHOST    RGB565(0x34,0x14,0x10)

#define CC_FLIP_ANIM_MS   360   // card flip on a minute change
#define CC_NIXIE_ANIM_MS  560   // tube switch-over with a flicker
#define CC_ANIM_FRAME_MS  40

class ChargeClockScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;
  char _shown[5] = "    ";     // digits currently on the cards/tubes (HHMM)
  bool _have_shown = false;
  char _from[5] = "    ";
  unsigned long _anim_start = 0;
  bool _animating = false;

  int battPercent() {
    int mv = _task->getBattMilliVolts();
    int pct = ((mv - BATT_MIN_MILLIVOLTS) * 100) / (BATT_MAX_MILLIVOLTS - BATT_MIN_MILLIVOLTS);
    return pct < 0 ? 0 : pct > 100 ? 100 : pct;
  }
  // "<prefix><name><suffix>", shortening the name until it fits max_w pixels (ASCII only:
  // the bitmap fonts can't measure multi-byte characters)
  void fitName(ST7789Display& d, char* out, size_t n, const char* prefix, const char* name,
               const char* suffix, const uint8_t* font, int max_w) {
    char nm[32];
    StrHelper::strncpy(nm, name, sizeof(nm));
    for (char* p = nm; *p; p++) if ((uint8_t)*p >= 0x80) *p = '?';
    int len = strlen(nm);
    while (true) {
      snprintf(out, n, "%s%s%s", prefix, nm, suffix);
      if (len <= 1 || d.canvasTextWidth(out, font) <= max_w) break;
      nm[--len] = 0;
    }
  }

  // envelope + unread count, right-aligned at x_right (dim at 0, bright when there's mail)
  void drawMailBadge(ST7789Display& d, int x_right, int y, int msgs, ColorVal dim, ColorVal lit) {
    char n[8];
    snprintf(n, sizeof(n), "%d", msgs > 99 ? 99 : msgs);
    d.setColor(msgs > 0 ? lit : dim);
    int w = d.canvasTextWidth(n, ArialMT_Plain_16);
    d.canvasText(x_right, y, n, ArialMT_Plain_16, 2);
    d.canvasXbm(x_right - w - 20, y + 3, envelope_icon, 8, 8, 2);
  }

  void drawStatus(ST7789Display& d, int W, bool tall, int pct, bool full, int msgs,
                  ColorVal bolt, ColorVal text, ColorVal dim, ColorVal lit, ColorVal accent) {
    char line[16];
    d.setColor(bolt);
    d.canvasXbm(4, 3, full ? plug_icon : charging_icon, 8, 8, 2);
    d.setColor(text);
    snprintf(line, sizeof(line), full ? "Full" : "%d%%", pct);
    d.canvasText(24, 1, line, ArialMT_Plain_16);
    if (tall) {                              // battery icon at the right, mail badge before it
      d.setColor(accent);
      d.canvasRect(W - 32, 4, 24, 13);
      d.canvasFill(W - 8, 8, 3, 5);
      d.canvasFill(W - 30, 6, (20 * pct) / 100, 9);
      drawMailBadge(d, W - 38, 1, msgs, dim, lit);
    } else {
      drawMailBadge(d, W - 4, 1, msgs, dim, lit);
    }
  }

  // ---- flip cards ----
  void drawCard(ST7789Display& d, int x, int y, int w, int h, char from, char to, float p,
                const uint8_t* font, ColorVal card, ColorVal digit) {
    char sf[2] = { from, 0 }, st[2] = { to, 0 };
    int fh = pgm_read_byte(font + 1);
    int gy = y + (h - fh) / 2;       // glyph top
    int hy = y + h / 2;              // hinge
    int sy = hy - gy;                // hinge, in glyph rows
    int cx = x + w / 2;
    d.setColor(card);
    d.canvasRoundRect(x, y, w, h, 3, true);
    d.setColor(digit);
    if (p >= 1.0f || from == to) {
      d.canvasTextRows(cx, st, font, 1, 0, fh, gy, gy + fh);
    } else {
      d.canvasTextRows(cx, st, font, 1, 0, sy, gy, hy);          // new top half, behind the flap
      d.canvasTextRows(cx, sf, font, 1, sy, fh, hy, gy + fh);    // old bottom half
      if (p < 0.5f) {                                            // old top half folding down
        float k = 1.0f - p * 2.0f;
        int top = hy - (int)((hy - y) * k);
        if (top < y + 3) top = y + 3;                            // keep the rounded corners
        d.setColor(card);
        d.canvasFill(x + 1, top, w - 2, hy - top);
        d.setColor(digit);
        d.canvasTextRows(cx, sf, font, 1, 0, sy, hy - (int)(sy * k), hy);
      } else {                                                   // new bottom half unfolding
        float k = (p - 0.5f) * 2.0f;
        int bot = hy + (int)((y + h - hy) * k);
        if (bot > y + h - 3) bot = y + h - 3;
        d.setColor(card);
        d.canvasFill(x + 1, hy, w - 2, bot - hy);
        d.setColor(digit);
        d.canvasTextRows(cx, st, font, 1, sy, fh, hy, hy + (int)((fh - sy) * k));
      }
    }
    d.setColor(UIColor::window_bkg);                             // the split and hinge notches
    d.canvasFill(x, hy, w, 2);
    d.canvasFill(x, hy - 3, 1, 8);
    d.canvasFill(x + w - 1, hy - 3, 1, 8);
  }

  // ---- nixie tubes ----  level: 0 = off, 1 = dim, 2 = lit
  void drawTube(ST7789Display& d, int x, int y, int w, int h, char ch, int level, const uint8_t* font) {
    d.setColor(NX_DEPTH1);
    d.canvasRoundRect(x, y, w, h - 6, 6, true);
    d.setColor(NX_DEPTH2);
    d.canvasFillEllipse(x + 5, y + 10, x + w - 6, y + h - 18);
    d.setColor(NX_GLASS);
    d.canvasRoundRect(x, y, w, h - 6, 6, false);
    // honeycomb mesh, brighter in the middle where the digit lights it
    const uint8_t* mesh = meshFor(w, h);
    bool lit = level > 0 && ch >= '0' && ch <= '9';
    for (int pass = 0; pass < 2; pass++) {
      d.setColor(pass ? NX_MESH_LIT : NX_MESH);
      for (int my = 0; my < h; my++)
        for (int mx = 0; mx < w; mx++) {
          uint8_t v = mesh ? mesh[my * w + mx] : 0;
          if (v && ((v == 2 && lit) ? 1 : 0) == pass) d.canvasFill(x + mx, y + my, 1, 1);
        }
    }
    int fh = pgm_read_byte(font + 1);
    int ty = y + (h - 6 - fh) / 2, cx = x + w / 2;
    d.setColor(NX_GHOST);                                         // the other cathodes, unlit
    d.canvasGlyphFx(cx + 1, ty, ch == '8' ? "0" : "8", font, 1, 3, 2);
    if (lit) {
      char s2[2] = { ch, 0 };
      static const uint8_t FX_LIT[4] = { 1, 1, 0, 2 }, R_LIT[4] = { 3, 1, 0, 2 };
      static const uint8_t FX_DIM[2] = { 1, 0 }, R_DIM[2] = { 1, 0 };
      static const ColorVal C_LIT[4] = { NX_GLOW1, NX_GLOW2, NX_STROKE, NX_CORE };
      static const ColorVal C_DIM[2] = { NX_GLOW1, NX_GLOW2 };
      if (level == 2) d.canvasGlyphLayers(cx, ty, s2, font, 1, 4, FX_LIT, R_LIT, C_LIT);
      else d.canvasGlyphLayers(cx, ty, s2, font, 1, 2, FX_DIM, R_DIM, C_DIM);
    }
    d.setColor(NX_SOCKET);
    d.canvasFill(x - 1, y + h - 6, w + 2, 6);
    d.setColor(NX_GLASS);
    d.canvasFill(x + 3, y + h - 1, w - 6, 1);
  }
  void drawNeonDot(ST7789Display& d, int cx, int cy) {
    d.setColor(NX_GLOW1); d.canvasFillEllipse(cx - 4, cy - 4, cx + 4, cy + 4);
    d.setColor(NX_GLOW2); d.canvasFillEllipse(cx - 2, cy - 2, cx + 2, cy + 2);
    d.setColor(NX_CORE);  d.canvasFill(cx - 1, cy - 1, 3, 3);
  }
  // tube brightness during a switch-over: old fades out, new strikes with a flicker
  // honeycomb for a w x h tube, computed once per tube size: 0 none, 1 mesh, 2 mesh in the lit oval
  // (one cache: only one tube size is on screen at a time)
  const uint8_t* meshFor(int w, int h) {
    static uint8_t cache[48 * 90];
    static int cw = 0, ch_ = 0;
    if (w > 48 || h > 90) return NULL;
    if (cw == w && ch_ == h) return cache;
    uint8_t* m = cache;
    memset(m, 0, sizeof(cache));
    const float s = 6.0f, rh = s * 0.866f;
    float ecx = w / 2.0f, ecy = 10 + (h - 28) / 2.0f, erx = (w - 11) / 2.0f, ery = (h - 28) / 2.0f;
    int row = 0;
    for (float yy = 3; yy < h - 9; yy += rh, row++) {
      for (float xx = 3 - s * 3 + ((row & 1) ? s * 1.5f : 0); xx < w - 3; xx += s * 3) {
        for (int k = 0; k < 6; k++) {
          float a1 = k * 1.0472f, a2 = (k + 1) * 1.0472f;
          float x1 = xx + s * 0.95f * cosf(a1), y1 = yy + s * 0.95f * sinf(a1);
          float x2 = xx + s * 0.95f * cosf(a2), y2 = yy + s * 0.95f * sinf(a2);
          for (int t = 0; t < 8; t++) {
            int px = (int)lroundf(x1 + (x2 - x1) * t / 7.0f), py = (int)lroundf(y1 + (y2 - y1) * t / 7.0f);
            if (px < 2 || px >= w - 2 || py < 3 || py >= h - 9) continue;
            float ex = (px - ecx) / erx, ey = (py - ecy) / ery;
            m[py * w + px] = (ex * ex + ey * ey <= 1.0f) ? 2 : 1;
          }
        }
      }
    }
    cw = w; ch_ = h;
    return m;
  }
  int nixieLevel(float p, bool old) {
    static const uint8_t seq_new[] = { 0, 0, 0, 1, 2, 1, 2, 2 };
    static const uint8_t seq_old[] = { 2, 1, 0, 0, 0, 0, 0, 0 };
    int f = (int)(p * 8); if (f > 7) f = 7;
    return old ? seq_old[f] : seq_new[f];
  }

public:
  ChargeClockScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { }

  // forget the last digits shown, so coming back to the clock doesn't animate from an old time
  void reset() { _have_shown = false; _animating = false; }

  bool isNight() {
    uint32_t now = _rtc->getCurrentTime();
    if (now < CC_MIN_VALID_EPOCH) return false;
    DateTime dt(toLocalTime(now, _task->getPrefs()));
    return dt.hour() >= 22 || dt.hour() < 7;
  }

  int render(DisplayDriver& display) override {
    ST7789Display& d = (ST7789Display&) display;
    NodePrefs* prefs = _task->getPrefs();
    uint8_t style = prefs->ui_charge_clock < CC_STYLE_COUNT ? prefs->ui_charge_clock : CC_WIDE;
    bool tall = style == CC_TALL || style == CC_FLIP_TALL || style == CC_NIXIE_TALL;
    bool flip = style == CC_FLIP || style == CC_FLIP_TALL;
    bool nixie = style == CC_NIXIE || style == CC_NIXIE_TALL;
    d.canvasSetTall(tall);
    const int W = d.canvasWidth(), H = d.canvasHeight();

    uint32_t now = _rtc->getCurrentTime();
    bool valid = now >= CC_MIN_VALID_EPOCH;
    DateTime dt(valid ? toLocalTime(now, prefs) : 0);
    char hhmm[8] = "--:--", date[20] = "Waiting for time", line[48];
    const char* ampm = "";
    char digits[5] = "----";
    if (valid) {
      static const char* days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
      static const char* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
      formatClock(dt, prefs->ui_clock24, hhmm, sizeof(hhmm), &ampm);
      snprintf(date, sizeof(date), "%s, %s %d", days[dt.dayOfTheWeek()], months[dt.month() - 1], dt.day());
      int h = prefs->ui_clock24 ? dt.hour() : (dt.hour() % 12 == 0 ? 12 : dt.hour() % 12);
      snprintf(digits, sizeof(digits), "%02d%02d", h, dt.minute());
      if (!prefs->ui_clock24 && digits[0] == '0') digits[0] = ' ';   // 12-hour: blank leading card/tube
    }
    // start a flip / tube animation when the digits change
    if ((flip || nixie) && strcmp(digits, _shown) != 0) {
      if (_have_shown && valid) {
        memcpy(_from, _shown, 5);
        _anim_start = millis();
        _animating = true;
      }
      memcpy(_shown, digits, 5);
      _have_shown = valid;
    }
    float p = 1.0f;
    if (_animating) {
      uint32_t dur = flip ? CC_FLIP_ANIM_MS : CC_NIXIE_ANIM_MS;
      uint32_t el = millis() - _anim_start;
      if (el >= dur) _animating = false; else p = (float)el / dur;
    }

    int pct = battPercent();
    bool full = pct >= 95;
    int msgs = _task->getMsgCount();
    if (_task->unseenOnClock() > msgs) msgs = _task->unseenOnClock();
    int heard = _task->heardLastHour();
    const char* last = _task->lastHeardName();
    char rssi[8];
    snprintf(rssi, sizeof(rssi), " %d", _task->lastHeardRssi());

    if (nixie) {
      d.setColor(NX_BG);
      d.canvasFill(0, 0, W, H);
      drawStatus(d, W, tall, pct, full, msgs, NX_AMBER, NX_AMBER, NX_DIM, NX_STROKE, NX_AMBER);
      const uint8_t* font = tall ? NixieDigits_Small : NixieDigits;
      int tw = tall ? 42 : 44, th = tall ? 70 : 86, g = tall ? 6 : 4;
      int xs[4], ys[4];
      if (!tall) {
        int col = 16, x = (W - (4 * tw + 2 * g + col)) / 2, y = 21;
        xs[0] = x; xs[1] = x + tw + g; xs[2] = x + 2 * tw + g + col; xs[3] = xs[2] + tw + g;
        for (int i = 0; i < 4; i++) ys[i] = y;
        drawNeonDot(d, x + 2 * tw + g + col / 2, y + 30);
        drawNeonDot(d, x + 2 * tw + g + col / 2, y + 54);
      } else {
        int x = (W - (2 * tw + g)) / 2;
        xs[0] = xs[2] = x; xs[1] = xs[3] = x + tw + g;
        ys[0] = ys[1] = 26; ys[2] = ys[3] = 26 + th + 8;
      }
      for (int i = 0; i < 4; i++) {
        bool changing = _animating && _from[i] != _shown[i];
        char ch = valid ? _shown[i] : ' ';
        if (!changing) {
          drawTube(d, xs[i], ys[i], tw, th, ch, valid ? 2 : 0, font);
        } else {
          int lo = nixieLevel(p, true), ln = nixieLevel(p, false);
          if (lo > 0) drawTube(d, xs[i], ys[i], tw, th, _from[i], lo, font);
          else drawTube(d, xs[i], ys[i], tw, th, ch, ln, font);
        }
      }
      d.setColor(NX_DIM);
      if (!tall) {
        snprintf(line, sizeof(line), *ampm ? "%s   %s" : "%s%s", ampm, valid ? date : "Waiting for time");
        d.canvasText(W / 2, 110, line, ArialMT_Plain_16, 1);
      } else {
        if (*ampm) d.canvasText(W / 2, 26 + 2 * th + 14, ampm, ArialMT_Plain_16, 1);
        d.canvasText(W / 2, 26 + 2 * th + 34, date, ArialMT_Plain_16, 1);
      }
      d.setColor(NX_GLOW2);
      d.canvasFill(0, H - 3, (W * (full ? 100 : pct)) / 100, 3);
    } else {
      drawStatus(d, W, tall, pct, full, msgs, UIColor::warning_txt, UIColor::primary_txt,
                 UIColor::secondary_txt, UIColor::warning_txt, UIColor::corp_blue);
      if (flip) {
        // cards: the header colour with the main text colour, or the pop-up colours on themes
        // whose header matches the background
        bool hdr = UIColor::title_bkg != UIColor::window_bkg;
        ColorVal card = hdr ? UIColor::title_bkg : UIColor::popup_bkg;
        ColorVal dig = hdr ? UIColor::primary_txt : UIColor::popup_txt;
        const uint8_t* font = ClockDigits_Large;
        if (!tall) {
          int tw = 42, th = 62, g = 4, col = 12, x = (W - (4 * tw + 2 * g + col)) / 2, y = 24;
          int xs[4] = { x, x + tw + g, x + 2 * tw + g + col, x + 3 * tw + 2 * g + col };
          for (int i = 0; i < 4; i++)
            drawCard(d, xs[i], y, tw, th, _animating ? _from[i] : _shown[i], valid ? _shown[i] : '-', p, font, card, dig);
          d.setColor(dig == UIColor::popup_txt ? UIColor::primary_txt : dig);
          int cx = x + 2 * tw + g + col / 2 - 2;
          d.canvasFill(cx, y + 18, 4, 4);
          d.canvasFill(cx, y + 40, 4, 4);
          d.setColor(UIColor::secondary_txt);
          snprintf(line, sizeof(line), *ampm ? "%s   %s" : "%s%s", ampm, date);
          d.canvasText(W / 2, 92, line, ArialMT_Plain_16, 1);
        } else {
          int tw = 40, th = 56, g = 4, x = (W - (2 * tw + g)) / 2;
          int xs[4] = { x, x + tw + g, x, x + tw + g }, ys[4] = { 28, 28, 28 + th + 6, 28 + th + 6 };
          for (int i = 0; i < 4; i++)
            drawCard(d, xs[i], ys[i], tw, th, _animating ? _from[i] : _shown[i], valid ? _shown[i] : '-', p, font, card, dig);
          d.setColor(UIColor::corp_blue);
          if (*ampm) d.canvasText(W / 2, 28 + 2 * th + 12, ampm, ArialMT_Plain_16, 1);
          d.setColor(UIColor::secondary_txt);
          d.canvasText(W / 2, 28 + 2 * th + 32, date, ArialMT_Plain_16, 1);
        }
      } else if (!tall) {
        // big clock, with AM/PM to its right
        int tw = d.canvasTextWidth(hhmm, ClockDigits_Large);
        int aw = *ampm ? d.canvasTextWidth(ampm, ArialMT_Plain_16) + 4 : 0;
        int x0 = (W - tw - aw) / 2;
        d.setColor(UIColor::primary_txt);
        d.canvasText(x0, 24, hhmm, ClockDigits_Large);
        if (*ampm) {
          d.setColor(UIColor::corp_blue);
          d.canvasText(x0 + tw + 4, 24 + 44 - 18, ampm, ArialMT_Plain_16);
        }
        d.setColor(UIColor::secondary_txt);
        d.canvasText(W / 2, 74, date, ArialMT_Plain_16, 1);
      } else {
        d.setColor(UIColor::primary_txt);
        d.canvasText(W / 2, 38, hhmm, ClockDigits_Small, 1);
        if (*ampm) {
          d.setColor(UIColor::corp_blue);
          d.canvasText(W / 2, 78, ampm, ArialMT_Plain_16, 1);
        }
        d.setColor(UIColor::secondary_txt);
        d.canvasText(W / 2, 104, date, ArialMT_Plain_16, 1);
      }
      // nodes heard (not on the flip layouts, which use that space for the cards)
      if (heard > 0 && !flip) {
        char pre[20];
        d.setColor(UIColor::corp_blue);
        if (!tall) {
          snprintf(pre, sizeof(pre), last[0] ? "Heard %d | " : "Heard %d", heard);
          fitName(d, line, sizeof(line), pre, last, last[0] ? rssi : "", ArialMT_Plain_16, W - 8);
          d.canvasText(W / 2, 98, line, ArialMT_Plain_16, 1);
        } else {
          d.canvasFill(20, 132, W - 40, 1);
          snprintf(line, sizeof(line), "Heard %d node%s", heard, heard == 1 ? "" : "s");
          d.canvasText(W / 2, 150, line, ArialMT_Plain_16, 1);
          if (last[0]) {
            fitName(d, line, sizeof(line), "", last, rssi, ArialMT_Plain_16, W - 6);
            d.canvasText(W / 2, 170, line, ArialMT_Plain_16, 1);
          }
        }
      }
      d.setColor(UIColor::corp_blue);
      d.canvasFill(0, H - 4, (W * (full ? 100 : pct)) / 100, 4);
    }
    d.canvasSetTall(false);

    if (_animating) return CC_ANIM_FRAME_MS;
    // redraw just after the next minute ticks over
    int secs = valid ? 60 - (int)(now % 60) : 30;
    return secs * 1000 + 200;
  }

  bool handleInput(char c) override {
    _task->exitChargeClock();   // any button wakes to the normal screens
    return true;
  }
};
#elif UI_MONO
// ---------------------------------------------------------------------------
// Standby clock for 128x64 mono OLEDs: classic or flip cards, the whole block drifting a
// couple of pixels each minute (screensaver and burn-in protection), shown dim.
// ---------------------------------------------------------------------------
enum ChargeClockStyle : uint8_t { CC_OFF = 0, CC_CLASSIC, CC_FLIP, CC_STYLE_COUNT };
#define CC_FLIP_ANIM_MS   300
#define CC_ANIM_FRAME_MS  50
// drift speed setting 1-5: seconds between 1 px steps (speed 3 crosses the screen in a few minutes)
static uint8_t driftStepSecs(uint8_t speed) {
  static const uint8_t STEP[5] = { 30, 15, 5, 2, 1 };
  return STEP[(speed >= 1 && speed <= 5 ? speed : 3) - 1];
}

class ChargeClockScreen : public UIScreen {
  UITask* _task;
  mesh::RTCClock* _rtc;
  char _shown[5] = "    ";
  char _from[5] = "    ";
  bool _have_shown = false;
  bool _animating = false;
  unsigned long _anim_start = 0;
  int16_t _x = 6, _y = 4;          // block position
  int8_t _vx = 1, _vy = 1;
  uint32_t _moved_step = 0;         // drift step (uptime / CC_DRIFT_STEP_S) last taken

  int battPercent() {
    int mv = _task->getBattMilliVolts();
    int pct = ((mv - BATT_MIN_MILLIVOLTS) * 100) / (BATT_MAX_MILLIVOLTS - BATT_MIN_MILLIVOLTS);
    return pct < 0 ? 0 : pct > 100 ? 100 : pct;
  }
  // glide one pixel every few seconds (diagonally, slower vertically), bouncing off the edges
  void drift(int bw, int bh) {
    int maxx = 128 - bw, maxy = 64 - bh;
    if (maxx < 0) maxx = 0;
    if (maxy < 0) maxy = 0;
    uint32_t st = uptimeSecs() / driftStepSecs(_task->getPrefs()->ui_drift_speed);
    if (st != _moved_step) {
      _moved_step = st;
      _x += _vx;
      if (st & 1) _y += _vy;
    }
    if (_x <= 0) { _x = 0; _vx = 1; }
    if (_x >= maxx) { _x = maxx; _vx = -1; }
    if (_y <= 0) { _y = 0; _vy = 1; }
    if (_y >= maxy) { _y = maxy; _vy = -1; }
  }
  // status row: power or battery, percent, and the envelope with the unread count
  void drawStatus(SH1106Display& d, int x, int y, int w, bool powered, int pct, int msgs) {
    Adafruit_SH1106G& g = d.gfx();
    char t[8];
    if (powered) {                                        // lightning bolt
      g.fillTriangle(x + 3, y, x, y + 4, x + 3, y + 4, SH110X_WHITE);
      g.fillTriangle(x + 2, y + 3, x + 5, y + 3, x + 2, y + 7, SH110X_WHITE);
    } else {                                              // small battery
      g.drawRect(x, y + 1, 9, 6, SH110X_WHITE);
      g.fillRect(x + 9, y + 3, 1, 2, SH110X_WHITE);
      g.fillRect(x + 1, y + 2, (7 * pct) / 100, 4, SH110X_WHITE);
    }
    snprintf(t, sizeof(t), pct >= 95 && powered ? "Full" : "%d%%", pct);
    d.setTextSize(1);
    d.setColor(SH110X_WHITE);
    d.setCursor(x + 12, y);
    d.print(t);
    snprintf(t, sizeof(t), "%d", msgs > 99 ? 99 : msgs);
    int tw = d.getTextWidth(t);
    int ex = x + w - tw - 12;
    if (msgs > 0) {                                       // filled envelope = mail waiting
      g.fillRect(ex, y + 1, 9, 6, SH110X_WHITE);
      g.drawLine(ex, y + 1, ex + 4, y + 4, SH110X_BLACK);
      g.drawLine(ex + 8, y + 1, ex + 4, y + 4, SH110X_BLACK);
    } else {
      g.drawRect(ex, y + 1, 9, 6, SH110X_WHITE);
      g.drawLine(ex, y + 1, ex + 4, y + 4, SH110X_WHITE);
      g.drawLine(ex + 8, y + 1, ex + 4, y + 4, SH110X_WHITE);
    }
    d.setCursor(x + w - tw, y);
    d.print(t);
  }
  // one flip card (white card, black digit); p 0..1 runs the flap over the hinge
  void drawCard(SH1106Display& d, int x, int y, int w, int h, char from, char to, float p) {
    Adafruit_SH1106G& g = d.gfx();
    static GFXcanvas1 cf(22, 28), ct(22, 28);          // glyph scratch, 84 bytes each
    if (w > 22) w = 22;
    if (h > 28) h = 28;
    auto glyph = [&](GFXcanvas1& c, char ch) {
      c.fillScreen(0);
      if (ch < '0' || ch > '9') return;
      char s2[2] = { ch, 0 };
      c.setFont(&EmberDigitsS);
      c.setTextColor(1);
      int16_t bx, by; uint16_t bw, bh;
      c.getTextBounds(s2, 0, 0, &bx, &by, &bw, &bh);
      c.setCursor((w - (int)bw) / 2 - bx, (h - (int)bh) / 2 - by);
      c.print(s2);
    };
    glyph(cf, from);
    glyph(ct, to);
    int hy = h / 2;
    // outlined card with white digits: solid white cards would wear the OLED unevenly
    g.drawRoundRect(x, y, w, h, 3, SH110X_WHITE);
    // for each card row: which glyph and which of its rows shows there
    for (int r = 0; r < h; r++) {
      GFXcanvas1* src = &ct;
      int sr = r;
      if (p < 1.0f && from != to) {
        if (r < hy) {
          float k = 1.0f - p * 2.0f;                     // old top flap folding down
          int ftop = hy - (int)(hy * k);
          if (p < 0.5f && r >= ftop) { src = &cf; sr = (r - ftop) * hy / (hy - ftop > 0 ? hy - ftop : 1); }
        } else {
          float k = (p - 0.5f) * 2.0f;                   // new bottom flap unfolding
          int fbot = hy + (int)((h - hy) * (k < 0 ? 0 : k));
          if (p < 0.5f || r >= fbot) src = &cf;
          else sr = hy + (r - hy) * (h - hy) / (fbot - hy > 0 ? fbot - hy : 1);
        }
      }
      if (sr < 0) sr = 0;
      if (sr >= h) sr = h - 1;
      for (int c = 0; c < w; c++)
        if (src->getPixel(c, sr)) g.drawPixel(x + c, y + r, SH110X_WHITE);
    }
    g.drawFastHLine(x + 1, y + hy, w - 2, SH110X_BLACK); // the split through the digits
    g.drawPixel(x, y + hy, SH110X_BLACK);                // notches in the card edges
    g.drawPixel(x + w - 1, y + hy, SH110X_BLACK);
  }

public:
  ChargeClockScreen(UITask* task, mesh::RTCClock* rtc) : _task(task), _rtc(rtc) { }

  void reset() { _have_shown = false; _animating = false; memcpy(_shown, "    ", 5); }

  bool isNight() {
    uint32_t now = _rtc->getCurrentTime();
    if (now < CC_MIN_VALID_EPOCH) return false;
    DateTime dt(toLocalTime(now, _task->getPrefs()));
    return dt.hour() >= 22 || dt.hour() < 7;
  }

  int render(DisplayDriver& display) override {
    SH1106Display& d = (SH1106Display&) display;
    Adafruit_SH1106G& g = d.gfx();
    NodePrefs* prefs = _task->getPrefs();
    bool flip = prefs->ui_charge_clock == CC_FLIP;

    uint32_t now = _rtc->getCurrentTime();
    bool valid = now >= CC_MIN_VALID_EPOCH;
    DateTime dt(valid ? toLocalTime(now, prefs) : 0);
    char hhmm[8] = "--:--", date[20] = "Waiting for time";
    const char* ampm = "";
    char digits[5] = "----";
    if (valid) {
      static const char* days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
      static const char* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
      formatClock(dt, prefs->ui_clock24, hhmm, sizeof(hhmm), &ampm);
      snprintf(date, sizeof(date), "%s %s %d", days[dt.dayOfTheWeek()], months[dt.month() - 1], dt.day());
      int h = prefs->ui_clock24 ? dt.hour() : (dt.hour() % 12 == 0 ? 12 : dt.hour() % 12);
      snprintf(digits, sizeof(digits), "%02d%02d", h, dt.minute());
      if (!prefs->ui_clock24 && digits[0] == '0') digits[0] = ' ';
    }
    if (flip && strcmp(digits, _shown) != 0) {
      if (_have_shown && valid) {
        memcpy(_from, _shown, 5);
        _anim_start = millis();
        _animating = true;
      }
      memcpy(_shown, digits, 5);
      _have_shown = valid;
    }
    float p = 1.0f;
    if (_animating) {
      uint32_t el = millis() - _anim_start;
      if (el >= CC_FLIP_ANIM_MS) _animating = false; else p = (float)el / CC_FLIP_ANIM_MS;
    }

    bool powered = board.isExternalPowered();
    int pct = battPercent();
    int msgs = _task->getMsgCount();
    if (_task->unseenOnClock() > msgs) msgs = _task->unseenOnClock();

    if (flip) {
      const int cw = 22, ch = 28, gap = 2, col = 6;
      const int bw = 4 * cw + 2 * gap + col, bh = 9 + ch + 11;
      drift(bw, bh);
      drawStatus(d, _x, _y, bw, powered, pct, msgs);
      int cy = _y + 10;
      int xs[4] = { _x, _x + cw + gap, _x + 2 * cw + gap + col, _x + 3 * cw + 2 * gap + col };
      for (int i = 0; i < 4; i++) {
        char to = valid ? _shown[i] : '-';
        char from = _animating ? _from[i] : to;
        if (to == ' ' && from == ' ') continue;            // 12-hour: no card before 10:00
        drawCard(d, xs[i], cy, cw, ch, from, to, p);
      }
      int cx = _x + 2 * cw + gap + col / 2 - 1;
      g.fillRect(cx, cy + 8, 2, 2, SH110X_WHITE);
      g.fillRect(cx, cy + 18, 2, 2, SH110X_WHITE);
      char line[32];
      snprintf(line, sizeof(line), *ampm ? "%s  %s" : "%s%s", ampm, date);
      d.setTextSize(1);
      int lw = d.getTextWidth(line);
      d.setCursor(_x + (bw - lw) / 2, cy + ch + 3);
      d.print(line);
    } else {
      // classic: big digits, AM/PM beside them, date below
      int16_t bx, by; uint16_t tw, th;
      g.setFont(&EmberDigitsL);
      g.getTextBounds(hhmm, 0, 0, &bx, &by, &tw, &th);
      g.setFont(NULL);                                       // status row uses the built-in font
      d.setTextSize(1);
      int aw = *ampm ? d.getTextWidth(ampm) + 2 : 0;
      int bw = tw + aw;
      if (bw < 76) bw = 76;                                  // room for the status row
      int bh = 9 + 2 + 23 + 2 + 8;
      drift(bw, bh);
      drawStatus(d, _x, _y, bw, powered, pct, msgs);
      int base = _y + 11 + 23;
      g.setFont(&EmberDigitsL);
      g.setTextColor(SH110X_WHITE);
      g.setCursor(_x - bx, base);
      g.print(hhmm);
      g.setFont(NULL);                                       // back to the built-in font
      if (*ampm) {
        d.setCursor(_x + tw + 2, base - 7);
        d.print(ampm);
      }
      d.setTextSize(1);
      d.setCursor(_x, base + 3);
      d.print(date);
    }
    g.setFont(NULL);

    if (_animating) return CC_ANIM_FRAME_MS;
    int secs = valid ? 60 - (int)(now % 60) : 30;
    int step = driftStepSecs(prefs->ui_drift_speed);
    if (secs > step) secs = step;                         // redraw for the next drift step
    return secs * 1000 + 50;
  }

  bool handleInput(char c) override {
    _task->exitChargeClock();   // any button wakes to the normal screens
    return true;
  }
};
#endif
#endif

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
                   BaseChatMesh* mesh, uint32_t ble_pin, const char* ver, const char* build_date)
{
  _display = display;
  _sensors = sensors;
  _interfaceManager = serial;
  the_mesh = mesh;
  _ble_pin = ble_pin;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#if defined(PIN_USER_BTN_ANA)
  analog_btn.begin();
#endif
#if defined(BACKLIGHT_BTN)
  backlight_btn.begin();
#endif

  _node_prefs = node_prefs;
#if UI_THEMES
  _node_prefs->ui_theme = applyUITheme(_node_prefs->ui_theme);
#endif
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;

  if (_display != NULL) {
    _display->turnOn(_node_prefs->ui_max_partial);
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif

#ifdef PIN_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  _alert_expiry = 0;

  splash = new SplashScreen(this, ver, build_date);
  home = new HomeScreen(this, &rtc_clock, sensors, node_prefs);
  msg_preview = new MsgPreviewScreen(this, &rtc_clock);
#ifdef UI_CHARGE_CLOCK
  charge_clock = new ChargeClockScreen(this, &rtc_clock);
#endif
  setCurrScreen(splash);
#ifdef UI_CHARGE_CLOCK
  _prev_screen = splash;
  fadeInFromDark();
#endif
}

void UITask::showAlert(const char* text, int duration_millis) {
  strcpy(_alert, text);
  _alert_expiry = millis() + duration_millis;
}

void UITask::notify(UIEventType t) {
#if defined(PIN_BUZZER)
switch(t){
  case UIEventType::contactMessage:
    // gemini's pick
    buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7");
    break;
  case UIEventType::channelMessage:
    buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#");
    break;
  case UIEventType::ack:
    buzzer.play("ack:d=32,o=8,b=120:c");
    break;
  case UIEventType::roomMessage:
  case UIEventType::newContactMessage:
  case UIEventType::none:
  default:
    break;
}
#endif

#ifdef PIN_VIBRATION
  // Trigger vibration for all UI events except none
  if (t != UIEventType::none) {
    vibration.trigger();
  }
#endif
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  // we only want to show text messages on display, not cli data
  if (!(txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN)) return;

  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, from.name, text);
#ifdef UI_CHARGE_CLOCK
  if (onMessageWhileCharging()) return;   // stayed on the charging clock (phone has it)
#endif
  setCurrScreen(msg_preview);

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
#ifdef UI_CHARGE_CLOCK
      fadeInFromDark();
#endif
    }
#ifdef UI_CHARGE_CLOCK
    if (_display->isOn()) cancelFadeOut();   // a message mid fade-out: bring it back up
#endif
    if (_display->isOn()) {
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
      _next_refresh = 100;  // trigger refresh
      if (_node_prefs->ui_backlight_on_msgs) {
        _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
      }
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::contactMessage);
  }
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  uint8_t path_count = pkt->isRouteFlood() ? pkt->getPathHashCount() : 0xFF;
  ((MsgPreviewScreen *) msg_preview)->addPreview(path_count, channel_details.name, text);
#ifdef UI_CHARGE_CLOCK
  if (onMessageWhileCharging()) return;   // stayed on the charging clock (phone has it)
#endif
  setCurrScreen(msg_preview);

  if (_display != NULL) {
    if (!_display->isOn() && !hasConnection()) {
      _display->turnOn(_node_prefs->ui_max_partial);
#ifdef UI_CHARGE_CLOCK
      fadeInFromDark();
#endif
    }
#ifdef UI_CHARGE_CLOCK
    if (_display->isOn()) cancelFadeOut();   // a message mid fade-out: bring it back up
#endif
    if (_display->isOn()) {
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;  // extend the auto-off timer
    _next_refresh = 100;  // trigger refresh
    }
  }

  if (!hasConnection()) {
    notify(UIEventType::channelMessage);
  }
}

void UITask::onQueueSizeChanged(int msgcount) {
  _msgcount = msgcount;
#if EMBER_UI
  if (curr != NULL && curr == charge_clock) {   // stay on the charging clock, just redraw
    _next_refresh = 0;
    return;
  }
#endif
  if (msgcount == 0) {
    gotoHomeScreen();
  }
}

#if EMBER_UI
// a fade toward the clock or toward off is interrupted: ease back up from where it is
void UITask::cancelFadeOut() {
  if (_display == NULL || (_fade_phase != 1 && _fade_phase != 4)) return;
  _fade_phase = 3;
  _fade_from = ((PanelT*)_display)->getBacklight();
  _fade_start = millis();
}

void UITask::fadeInFromDark() {
  if (_display == NULL) return;
  ((PanelT*)_display)->setBacklight(0);
  _fade_phase = 3;
  _fade_from = 0;
  _fade_start = millis();
}

void UITask::enterChargeClock() {
  if (charge_clock == NULL) return;
  ((ChargeClockScreen*)charge_clock)->reset();
  setCurrScreen(charge_clock);
  _next_refresh = 0;
}

void UITask::exitChargeClock() {
  _clock_unseen = 0;
  _breathe_on = false;
  if (curr == charge_clock) gotoHomeScreen();
#ifdef UI_CHARGE_CLOCK
  if (_display) {
    _fade_phase = 3;                     // quick fade back up to full brightness
    _fade_from = ((PanelT*)_display)->getBacklight();
    _fade_start = millis();
  }
#endif
  _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
  _next_refresh = 0;
}

// returns true if the message was handled by staying on the charging clock
bool UITask::onMessageWhileCharging() {
  if (_fade_phase == 1) _fade_phase = 0;   // was fading to the clock: stop, show the message
  if (curr == NULL || curr != charge_clock) return false;
  bool waiting_indefinitely = _breathe_on && _breathe_until == 0;
  _clock_unseen++;
  _breathe_on = true;
#ifndef ENABLE_USB_INTERFACE   // over USB serial we can't tell whether an app is really there
  if (hasConnection()) {
    // the phone gets it: stay on the clock and breathe for a minute (unless an earlier
    // message the phone didn't get is still waiting, which keeps breathing until a press)
    if (!waiting_indefinitely) {
      _breathe_until = millis() + 60000;
      if (_breathe_until == 0) _breathe_until = 1;
    }
    _next_refresh = 0;
    return true;
  }
#endif
  // no phone: show the message as usual, keep breathing on the clock until a button press
  _breathe_until = 0;
  return false;
}

int UITask::heardLastHour() const {
  uint32_t now = uptimeSecs();
  int n = 0;
  for (auto& h : _heard) if (h.key != 0 && now - h.at <= 3600) n++;
  return n;
}

// Called for every advert we process: keeps "heard" stats, and sets the clock from
// repeaters when the phone isn't connected (needs two repeaters that agree).
void UITask::trackHeard(const ContactInfo& contact) {
  uint32_t key;
  memcpy(&key, contact.id.pub_key, 4);
  if (key == 0) key = 1;
  uint32_t now_s = uptimeSecs();

  int slot = 0;
  for (int i = 0; i < (int)(sizeof(_heard) / sizeof(_heard[0])); i++) {
    if (_heard[i].key == key) { slot = i; break; }
    if (_heard[i].at < _heard[slot].at || _heard[i].key == 0) slot = i;   // oldest/empty
  }
  _heard[slot].key = key;
  _heard[slot].at = now_s;
  StrHelper::strncpy(_last_heard_name, contact.name, sizeof(_last_heard_name));
  _last_heard_rssi = (int16_t) radio_driver.getLastRSSI();

  // --- time from repeaters (opt-in) ---
  // Safety rules: at most once per boot, never once the phone app has connected (it sets
  // the time itself, and can't move the clock back if we got it wrong), only forward, two
  // different repeaters must agree within 2 minutes, and nothing past 2035.
  static constexpr uint32_t MIN_VALID_EPOCH = 1735689600UL;   // 2025-01-01
  static constexpr int64_t  MAX_SANE_EPOCH  = 2051222400LL;   // 2035-01-01
  if (hasConnection()) _app_seen = true;
  if (!_node_prefs->ui_rpt_time || _rpt_synced || _app_seen) return;
  if (contact.type != ADV_TYPE_REPEATER) return;
  if (contact.last_advert_timestamp < MIN_VALID_EPOCH || contact.last_advert_timestamp > MAX_SANE_EPOCH) return;
  int64_t base = (int64_t)contact.last_advert_timestamp - (int64_t)now_s;   // their clock, minus our uptime

  const int N = sizeof(_rpt_clock) / sizeof(_rpt_clock[0]);
  int idx = -1;
  for (int i = 0; i < N; i++) if (_rpt_clock[i].key == key) { idx = i; break; }
  if (idx < 0) { idx = _rpt_next; _rpt_next = (_rpt_next + 1) % N; }
  _rpt_clock[idx].key = key;
  _rpt_clock[idx].base = base;

  for (int i = 0; i < N; i++) {
    if (i == idx || _rpt_clock[i].key == 0) continue;
    int64_t diff = _rpt_clock[i].base - base;
    if (diff < 0) diff = -diff;
    if (diff <= 120) {   // two different repeaters agree within 2 minutes
      int64_t agreed = (_rpt_clock[i].base < base ? _rpt_clock[i].base : base) + now_s;
      uint32_t ours = rtc_clock.getCurrentTime();
      if (agreed > (int64_t)ours + 60 && agreed <= MAX_SANE_EPOCH) {   // only ever forward
        rtc_clock.setCurrentTime((uint32_t)agreed);
        _rpt_synced = true;
        MESH_DEBUG_PRINTLN("UITask: clock set from repeaters");
      }
      break;
    }
  }
}
#endif

void UITask::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  if (!hasConnection()) {
    notify(UIEventType::newContactMessage);
  }

#if EMBER_UI
  ((HomeScreen *) home)->addToRecents(contact, path_len & 63, (int16_t) radio_driver.getLastRSSI());
#else
  ((HomeScreen *) home)->addToRecents(contact);
#endif
#if EMBER_UI
  trackHeard(contact);
  if (curr == charge_clock) _next_refresh = 0;
#endif
}

void UITask::onControlDataRecv(const mesh::Packet* packet) {
#if UI_DISCOVER_SCREEN
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP) {
    ((HomeScreen *) home)->handleDiscoverResponse(packet);
  }
#endif
}

void UITask::userLedHandler() {
#ifdef PIN_STATUS_LED
  int cur_time = millis();
  if (cur_time > next_led_change) {
    if (led_state == 0) {
      led_state = 1;
      if (_msgcount > 0) {
        last_led_increment = LED_ON_MSG_MILLIS;
      } else {
        last_led_increment = LED_ON_MILLIS;
      }
      next_led_change = cur_time + last_led_increment;
    } else {
      led_state = 0;
      next_led_change = cur_time + LED_CYCLE_MILLIS - last_led_increment;
    }
    digitalWrite(PIN_STATUS_LED, led_state == LED_STATE_ON);
  }
#endif
}

void UITask::setCurrScreen(UIScreen* c) {
  curr = c;
  _next_refresh = 100;
}

/*
  hardware-agnostic pre-shutdown activity should be done here
*/
void UITask::shutdown(bool restart){

  #ifdef PIN_BUZZER
  /* note: we have a choice here -
     we can do a blocking buzzer.loop() with non-deterministic consequences
     or we can set a flag and delay the shutdown for a couple of seconds
     while a non-blocking buzzer.loop() plays out in UITask::loop()
  */
  buzzer.shutdown();
  uint32_t buzzer_timer = millis(); // fail-safe shutdown
  while (buzzer.isPlaying() && (millis() - 2500) < buzzer_timer)
    buzzer.loop();

  #endif // PIN_BUZZER

  if (restart) {
    _board->reboot();
  } else {
    if (_display->isEink()) {
      _display->turnOff(true);
    }
    // Power off board including radio, display, GPS and components
    _board->powerOff();
  }
}

bool UITask::isButtonPressed() const {
#ifdef PIN_USER_BTN
  return user_btn.isPressed();
#else
  return false;
#endif
}

void UITask::loop() {
  char c = 0;
#if EMBER_UI
  if ((long)(millis() - _nf_next_at) >= 0) {           // noise floor history for the Radio page
    _nf_next_at = millis() + 10000;
#if defined(EMBER_MEM_READOUT) && defined(NRF52_PLATFORM)
    int hf = dbgHeapFree();
    if (hf < _heap_min) _heap_min = hf;
#endif
    int nf = radio_driver.getNoiseFloor();
    // start the history over when the radio settings change (old readings no longer compare)
    uint32_t sig = (uint32_t)(_node_prefs->freq * 1000) ^ ((uint32_t)(_node_prefs->bw * 100) << 8) ^ ((uint32_t)_node_prefs->sf << 24);
    if (sig != _nf_sig) { _nf_sig = sig; _nf_n = 0; }
    if (nf < 0 && nf >= -128) {                         // 0 = not measured yet; fits int8
      _nf_hist[_nf_head] = (int8_t)nf;
      _nf_head = (_nf_head + 1) % NF_HIST;
      if (_nf_n < NF_HIST) _nf_n++;
    }
  }
#endif
#if UI_HAS_JOYSTICK
  int ev = user_btn.check();
  if (_locked) ev = handleLocked(ev, KEY_ENTER);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);  // REVISIT: could be mapped to different key code
  }
  ev = joystick_left.check();
  if (_locked) ev = handleLocked(ev, KEY_LEFT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_LEFT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_LEFT);
  }
  ev = joystick_right.check();
  if (_locked) ev = handleLocked(ev, KEY_RIGHT);
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_RIGHT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_RIGHT);
  }
  ev = back_btn.check();
  if (_locked && ev != BUTTON_EVENT_NONE
      && ev != BUTTON_EVENT_TRIPLE_CLICK) {   // buzzer toggle still works while locked
    checkDisplayOn(0);
    if (ev == BUTTON_EVENT_DOUBLE_CLICK) {   // unlock needs a joystick press within 3 sec
      _unlock_until = millis() + 3000;
      showAlert("Now press joystick", 3000);
    } else {
      showAlert("Locked: Menu x2", 1200);
    }
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    lockButtons(true);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
#elif defined(PIN_USER_BTN)
  int ev = user_btn.check();
  #ifdef UI_HAS_NAV_INPUT
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    display.turnOff(true);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_SELECT);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #else
  if (ev == BUTTON_EVENT_CLICK) {
    c = checkDisplayOn(KEY_NEXT);
  } else if (ev == BUTTON_EVENT_LONG_PRESS) {
    c = handleLongPress(KEY_ENTER);
  } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
    c = handleDoubleClick(KEY_PREV);
  } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
    c = handleTripleClick(KEY_SELECT);
  }
  #endif  
#endif
#if defined(UI_HAS_ROTARY_INPUT)
  RotaryInputEvent rotaryEv = rotary_input.poll();
  if (c == 0 && _display != NULL) {
    if (rotaryEv == RotaryInputEvent::Next) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (rotaryEv == RotaryInputEvent::Prev) {
      c = checkDisplayOn(KEY_PREV);
    }
  }
#endif
#if defined(PIN_USER_BTN_ANA)
  if (abs(millis() - _analogue_pin_read_millis) > 10) {
    int ev = analog_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_NEXT);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      c = handleLongPress(KEY_ENTER);
    } else if (ev == BUTTON_EVENT_DOUBLE_CLICK) {
      c = handleDoubleClick(KEY_PREV);
    } else if (ev == BUTTON_EVENT_TRIPLE_CLICK) {
      c = handleTripleClick(KEY_SELECT);
    }
    _analogue_pin_read_millis = millis();
  }
#endif
#if defined(DISP_BACKLIGHT) || defined(EXP_PIN_BACKLIGHT)
#if defined(BACKLIGHT_BTN)
  if (millis() > next_backlight_btn_check) {
    if (backlight_btn.isPressed()) {
      if (!_display->isOn()) {
        _display->turnOn(_node_prefs->ui_max_partial);
        _next_refresh = 0;
      }
      _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000; // extend auto_off for backlight
    }
    next_backlight_btn_check = millis() + 100;
  }
  int bev = backlight_btn.check();
  if (bev == BUTTON_EVENT_DOUBLE_CLICK) {
    _display->forceFullRefresh();
  } else if (bev == BUTTON_EVENT_TRIPLE_CLICK) {
    _display->turnOff(true);
    _backlight_off = 0;
  }
#endif

  bool backlight_state;
  if (_node_prefs->ui_backlight_delay == -1) {
    backlight_state = true;
  } else if (_node_prefs->ui_backlight_delay < -1) {
    backlight_state = false;
  } else if (_node_prefs->ui_backlight_delay == 0) {
    backlight_state = false;
    #ifdef BACKLIGHT_BTN
      backlight_state = backlight_btn.isPressed();
    #endif
  } else {
    backlight_state = (millis() < _backlight_off);
  }

#if defined(DISP_BACKLIGHT)
  digitalWrite(DISP_BACKLIGHT, backlight_state);
#elif defined(EXP_PIN_BACKLIGHT)
  expander.digitalWrite(EXP_PIN_BACKLIGHT, backlight_state);
#endif
#endif

  if (c != 0 && curr) {
#ifdef UI_CHARGE_CLOCK
    _clock_unseen = 0;          // you've seen it: stop breathing
    _breathe_on = false;
    cancelFadeOut();                         // stop fading to the clock / to off
#endif
    curr->handleInput(c);
#ifdef UI_CHARGE_CLOCK
    if (_fade_phase == 0 && curr != charge_clock && curr != splash && _display != NULL && _display->isOn()) {
      _fade_phase = 3;                         // new page appears, then eases up to full
      _fade_from = 140;
      _fade_start = millis();
    }
#endif
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    _next_refresh = 100;  // trigger refresh
  }

  userLedHandler();

#ifdef PIN_BUZZER
  if (buzzer.isQuiet() != (bool)_node_prefs->buzzer_quiet) buzzer.quiet(_node_prefs->buzzer_quiet);
  if (buzzer.isPlaying())  buzzer.loop();
#endif

  if (curr) curr->poll();

#if EMBER_UI
  if (_prefs_save_at && (int32_t)(millis() - _prefs_save_at) >= 0) {   // batched settings save
    _prefs_save_at = 0;
    the_mesh->savePrefs();
  }
  if (hasConnection()) _app_seen = true;
#endif
#if UI_THEMES
  if (_node_prefs->ui_theme != _applied_theme) {   // theme changed (page or CLI)
    _node_prefs->ui_theme = _applied_theme = applyUITheme(_node_prefs->ui_theme);
    _next_refresh = 0;
  }
#endif
#ifdef UI_CHARGE_CLOCK
  if (_display != NULL) {
    PanelT* tft = (PanelT*) _display;
    if (tft->isFlipped() != (bool)_node_prefs->ui_flip) {
      tft->setFlip(_node_prefs->ui_flip);
      _next_refresh = 0;
    }
    bool powered = board.isExternalPowered();
  #if UI_MONO
    bool clock_ok = _node_prefs->ui_charge_clock && (powered || _node_prefs->ui_clock_batt);
  #else
    bool clock_ok = _node_prefs->ui_charge_clock && powered;
  #endif
    if (curr == charge_clock) {
      if (!clock_ok) {                                    // unplugged (or feature turned off):
        exitChargeClock();                                // back to normal, screen times out as usual
      } else {
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // never time out
      }
    } else if (powered && !_was_powered && _node_prefs->ui_charge_clock && !_display->isOn()
               && millis() - ui_started_at > BOOT_SCREEN_MILLIS) {
      _display->turnOn();      // plugged in while the screen was off
      tft->setBacklight(0);    // start dark, then fade the clock in
      enterChargeClock();
      _fade_phase = 2;
      _fade_start = millis();
    }
    if (!powered && _was_powered) {      // unplugged: drop any "new message" glow state
      _clock_unseen = 0;
      _breathe_on = false;
    }
    _was_powered = powered;
  #if UI_MONO
    if (_breathe_on && _breathe_until == 0 && !powered) {   // on battery: breathe 2 minutes, then
      _breathe_until = millis() + 120000;                     // just show the filled envelope
      if (_breathe_until == 0) _breathe_until = 1;
    }
  #endif
    if (_breathe_on && _breathe_until && (int32_t)(millis() - _breathe_until) >= 0) {
      _breathe_on = false;               // the phone has these; stop showing them as new
      _clock_unseen = 0;
      _next_refresh = 0;
    }
    // only work out day/night when it matters (keeps battery use identical to stock)
    bool night = (powered || curr == charge_clock) && ((ChargeClockScreen*)charge_clock)->isNight();
    (void)clock_ok;
    uint8_t level = 255;
    // boot screen -> home: fade in, but only if the splash actually faded out (not when it was
    // replaced by the charging clock, which runs its own fade, or by a message at full brightness)
    if (_prev_screen == splash && curr != splash && curr != charge_clock && _fade_phase == 0
        && tft->getBacklight() < 128) fadeInFromDark();
    _prev_screen = curr;
    if (_fade_phase == 2 && curr != charge_clock) _fade_phase = 0;   // left the clock mid fade-in
    uint32_t ft = millis() - _fade_start;
    if (_fade_phase == 1) {
      // fading the current screen out before switching to the clock
      if (!clock_ok) {
        if (millis() > _auto_off) {      // came from a battery fade-out: keep going to off
          _fade_phase = 4;
          level = fadeLevel(_fade_from, 0, ft, CC_FADE_OUT_MS);
        } else {
          _fade_phase = 0;               // unplugged mid-fade: back to normal
        }
      } else if (ft >= CC_FADE_OUT_MS) {
        enterChargeClock();
        _fade_phase = 2;
        _fade_start = millis();
        level = 0;
      } else {
        level = fadeLevel(_fade_from, 0, ft, CC_FADE_OUT_MS);
      }
    }
    if (_fade_phase == 4) {
      // fading out before the screen switches off (battery)
      if (clock_ok) {
        _fade_phase = 1;                 // plugged in meanwhile: fade to the clock instead
        level = fadeLevel(_fade_from, 0, ft, CC_FADE_OUT_MS);
      } else if (ft >= CC_FADE_OUT_MS) {
        _fade_phase = 0;
        if (_node_prefs->ui_auto_off_blank && !(_node_prefs->ui_auto_off_keep_msgs && curr == msg_preview)) {
          _display->turnOff(true);
        } else {
          _display->turnOff();
        }
        level = 255;
      } else {
        level = fadeLevel(_fade_from, 0, ft, CC_FADE_OUT_MS);
      }
    }
    if (_fade_phase != 1 && _fade_phase != 4 && curr == charge_clock) {
      uint8_t lo = night ? CHARGE_CLOCK_DIM_NIGHT : CHARGE_CLOCK_DIM_DAY;
      // new message: breathe between the dim level and a peak (gentler at night; 254 keeps
      // the backlight on PWM instead of detaching at the top of every breath)
      level = _breathe_on ? breatheLevel(lo, night ? CHARGE_CLOCK_PULSE_NIGHT : 254, 3000) : lo;
      if (_fade_phase == 2) {            // clock fading in from dark
        ft = millis() - _fade_start;
        if (ft >= CC_FADE_IN_MS) _fade_phase = 0;
        else level = fadeLevel(0, level, ft, CC_FADE_IN_MS);
      }
    } else if (_fade_phase == 3) {       // leaving the clock: quick fade up
      if (ft >= CC_FADE_UP_MS) _fade_phase = 0;
      else level = fadeLevel(_fade_from, 255, ft, CC_FADE_UP_MS);
    }
    if (curr == splash && _fade_phase == 0) {          // boot screen fades out at the end
      long left = ((SplashScreen*)splash)->msLeft();
      if (left < 350) level = fadeLevel(255, 0, (uint32_t)(350 - (left < 0 ? 0 : left)), 350);
    }
    if (_display->isOn()) tft->setBacklight(level);

    // red (transmit) LED: breathe while on USB, faster when there are unread messages.
    // On battery it goes back to stock (flashes when transmitting).
  #ifdef P_LORA_TX_LED
    if (powered && _node_prefs->ui_led_breathe) {
      bool unread = _msgcount > 0 || _clock_unseen > 0;
      uint8_t led = 0;
      if (unread) led = breatheLevel(0, night ? 40 : 255, 1500);
      else if (!night) led = breatheLevel(0, 90, 4000);        // dark at night unless unread
      if (!_led_pwm || led != _led_level) {
      #if defined(LED_STATE_ON) && LED_STATE_ON == 1
        analogWrite(P_LORA_TX_LED, led);                      // LED is active-high
      #else
        analogWrite(P_LORA_TX_LED, 255 - led);                // LED is active-low
      #endif
        _led_pwm = true;
        _led_level = led;
      }
    } else if (_led_pwm) {
    #if defined(LED_STATE_ON) && LED_STATE_ON == 1
      const uint8_t LED_OFF_LEVEL = LOW;
    #else
      const uint8_t LED_OFF_LEVEL = HIGH;
    #endif
      digitalWrite(P_LORA_TX_LED, LED_OFF_LEVEL);             // latch "off" before handing back
      releasePwmPin(P_LORA_TX_LED);
      pinMode(P_LORA_TX_LED, OUTPUT);
      digitalWrite(P_LORA_TX_LED, LED_OFF_LEVEL);             // off; TX code drives it again
      _led_pwm = false;
    }
  #endif
  }
#endif

  if (_display != NULL && _display->isOn()) {
    if (millis() >= _next_refresh && curr) {
      _display->startFrame();
      int delay_millis = curr->render(*_display);
      if (millis() < _alert_expiry) {  // render alert popup
        _display->setTextSize(1);
        int y = _display->height() / 3;
        int p = _display->height() / 32;
        _display->setColor(UIColor::popup_bkg);
        _display->fillRect(p, y, _display->width() - p*2, y);
        _display->setColor(UIColor::popup_txt);  // draw box border
        _display->drawRect(p, y, _display->width() - p*2, y);
        _display->drawTextCentered(_display->width() / 2, y + p*3, _alert);
        _next_refresh = _alert_expiry;   // will need refresh when alert is dismissed
      } else {
        _next_refresh = millis() + delay_millis;
      }
      _display->endFrame();
    }
    if (_node_prefs->ui_auto_off_delay > 0) {
#ifdef KEEP_DISPLAY_ON_USB
      // Opt-in: refresh the auto-off deadline while externally powered, so the
      // timer counts from the moment external power is removed. Off by default
      // because OLED panels burn in quickly; only enable for LCD targets or
      // where the display is replaceable.
      if (board.isExternalPowered()) {
        _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
      }
#endif
      if (millis() > _auto_off) {
#ifdef UI_CHARGE_CLOCK
      #if UI_MONO
        bool to_clock = _node_prefs->ui_charge_clock && (board.isExternalPowered() || _node_prefs->ui_clock_batt);
      #else
        bool to_clock = _node_prefs->ui_charge_clock && board.isExternalPowered();
      #endif
        if (to_clock) {
          if (curr != charge_clock && _fade_phase != 1) {   // fade to the dim clock
            _fade_phase = 1;
            _fade_from = ((PanelT*)_display)->getBacklight();
            _fade_start = millis();
          }
          _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;
        } else if (_fade_phase != 4) {        // on battery: fade out, then switch off
          _fade_phase = 4;
          _fade_from = ((PanelT*)_display)->getBacklight();
          _fade_start = millis();
        }
#else
        if (_node_prefs->ui_auto_off_blank &&
              !(_node_prefs->ui_auto_off_keep_msgs 
                          && curr == msg_preview)) { 
            // don't blank if messages are waiting
            _display->turnOff(true);
        } else {
          _display->turnOff();
        }
#endif
      }
    }
  }

#ifdef PIN_VIBRATION
  vibration.loop();
#endif

#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  if (millis() > next_batt_chck) {
    uint16_t milliVolts = getBattMilliVolts();
    if (milliVolts > 0 && milliVolts < AUTO_SHUTDOWN_MILLIVOLTS) {
      if(!board.isExternalPowered()) {
        if (_display != NULL) {
          _display->startFrame();
          _display->setTextSize(2);
          _display->setColor(UIColor::warning_txt);
          _display->drawTextCentered(_display->width() / 2, 20, "Low Battery.");
          _display->drawTextCentered(_display->width() / 2, 40, "Shutting Down!");
          _display->endFrame();
          if (_display->isEink() == false) { delay(3000); }
        }
        shutdown();
      }
    }
    next_batt_chck = millis() + 8000;
  }
#endif
}

char UITask::checkDisplayOn(char c) {
  if (_display != NULL) {
    if (!_display->isOn()) {
      _display->turnOn(_node_prefs->ui_max_partial);   // turn display on and consume event
#ifdef UI_CHARGE_CLOCK
      fadeInFromDark();
#endif
      c = 0;
    }
#ifdef UI_CHARGE_CLOCK
    else cancelFadeOut();   // any button activity (even a triple-click) stops a fade-out
#endif
    _auto_off = millis() + _node_prefs->ui_auto_off_delay * 1000;   // extend auto-off timer
    if (_node_prefs->ui_backlight_on_keys) {
      _backlight_off = millis() + _node_prefs->ui_backlight_delay * 1000;
    }
    _next_refresh = 0;  // trigger refresh
  }
  return c;
}

char UITask::handleLongPress(char c) {
  if (millis() - ui_started_at < 8000) {   // long press in first 8 seconds since startup -> CLI/rescue
    the_mesh->enterCLIRescue();
    c = 0;   // consume event
  }
  return c;
}

char UITask::handleDoubleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: double-click triggered");
  checkDisplayOn(c);
  return c;
}

char UITask::handleTripleClick(char c) {
  MESH_DEBUG_PRINTLN("UITask: triple click triggered");
  checkDisplayOn(c);
  toggleBuzzer();
  c = 0;
  return c;
}

#if UI_HAS_JOYSTICK
// buttons locked: ignore the joystick, except a press just after Menu double-click (unlock)
int UITask::handleLocked(int ev, char key) {
  if (ev == BUTTON_EVENT_NONE) return ev;
  if (ev == BUTTON_EVENT_LONG_PRESS && millis() - ui_started_at < 8000) return ev;  // keep CLI/rescue

  if (_display != NULL && _display->isOn()) {   // if screen is off, leave it off
    if (key == KEY_ENTER && ev == BUTTON_EVENT_CLICK && millis() < _unlock_until) {
      lockButtons(false);
    } else {
      checkDisplayOn(0);
      showAlert("Locked: Menu x2", 1200);
    }
  }
  return BUTTON_EVENT_NONE;
}

void UITask::lockButtons(bool lock) {
  _locked = lock;
  _unlock_until = 0;
  checkDisplayOn(0);
  showAlert(lock ? "Keys locked" : "Unlocked", 800);
}
#endif

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        return !strcmp(_sensors->getSettingValue(i), "1");
      }
    }
  }
  return false;
}

void UITask::toggleGPS() {
    if (_sensors != NULL) {
    // toggle GPS on/off
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
        if (strcmp(_sensors->getSettingValue(i), "1") == 0) {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, false);
          notify(UIEventType::ack);
        } else {
          _node_prefs->getGpsPrefs()->setGpsEnabled(*_sensors, true);
          notify(UIEventType::ack);
        }
        the_mesh->savePrefs();
        showAlert(_node_prefs->getGpsPrefs()->isGpsEnabled() ? "GPS: Enabled" : "GPS: Disabled", 800);
        _next_refresh = 0;
        break;
      }
    }
  }
}

void UITask::triggerGPS() {
  LocationProvider* location = _sensors != NULL ? _sensors->getLocationProvider() : NULL;
  if (location != NULL && !(location->hasHardwareEnableState() && !location->isHardwareEnabled())
      && location->startOnce()) {
    notify(UIEventType::ack);
  }
  _next_refresh = 0;
}

void UITask::toggleBuzzer() {
    // Toggle buzzer quiet mode
  #ifdef PIN_BUZZER
    if (buzzer.isQuiet()) {
      buzzer.quiet(false);
      notify(UIEventType::ack);
    } else {
      buzzer.quiet(true);
    }
    _node_prefs->buzzer_quiet = buzzer.isQuiet();
    the_mesh->savePrefs();
    showAlert(buzzer.isQuiet() ? "Buzzer: OFF" : "Buzzer: ON", 800);
    _next_refresh = 0;  // trigger refresh
  #endif
}
