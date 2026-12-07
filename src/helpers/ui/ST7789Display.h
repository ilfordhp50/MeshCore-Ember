#pragma once

#include "DisplayDriver.h"
#include <Wire.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include "ST7789Spi.h"

class ST7789Display : public DisplayDriver {
  ST7789Spi display;
  bool _isOn;
  uint16_t _color;
  int _x=0, _y=0;

  bool i2c_probe(TwoWire& wire, uint8_t addr);

#ifdef ST7789_COLOR_FB
  #if defined(HELTEC_VISION_MASTER_T190) || defined(THINKNODE_M9)
    #error "ST7789_COLOR_FB currently supports the 240x135 panel (Heltec T114) only"
  #endif
  // 4-bit indexed colour framebuffer. Text is still rasterised by OLEDDisplay
  // into its 1-bit buffer, then copied here in the current colour.
  #ifndef COLOR_FB_W
    #define COLOR_FB_W 240
  #endif
  #ifndef COLOR_FB_H
    #define COLOR_FB_H 135
  #endif
  static constexpr int FB_BPR = (COLOR_FB_W + 1) / 2;
  uint8_t  _fb[FB_BPR * COLOR_FB_H];
  uint8_t  _textbuf[COLOR_FB_W * ((COLOR_FB_H + 7) / 8)];  // full-height 1-bit buffer for OLEDDisplay text rendering
  uint32_t _row_hash[COLOR_FB_H];
  uint16_t _pal[16];      // byte-swapped RGB565
  uint16_t _pal_raw[16];  // as given
  uint8_t  _npal = 0;
  uint8_t  _cur = 1;
  bool     _force_full = true;
  bool     _flip = false;           // rotate whole UI 180 degrees (software)
  uint8_t  _backlight = 255;        // 255 = full, lower = PWM dimmed
  bool     _canvas_tall = false;    // canvas drawing rotated 90 degrees (portrait)
  uint32_t _last_pal_hash = 0;
  const uint8_t* _font = nullptr;

  uint8_t palIndex(ColorVal c);
  inline void plot(int x, int y, uint8_t idx) {
    if ((unsigned)x >= COLOR_FB_W || (unsigned)y >= COLOR_FB_H) return;
    uint8_t* p = &_fb[y * FB_BPR + (x >> 1)];
    *p = (x & 1) ? ((*p & 0xF0) | idx) : ((*p & 0x0F) | (idx << 4));
  }
  void fillPx(int x, int y, int w, int h, uint8_t idx);
  void copyTextBits(int y0, int y1);
  inline void canvasPlot(int cx, int cy, uint8_t idx) {
    if (_canvas_tall) plot(COLOR_FB_W - 1 - cy, cx, idx);   // portrait: rotate 90 degrees
    else plot(cx, cy, idx);
  }
  void applyBacklight();
  int  renderToTextBuf(const char* str, const uint8_t* font);   // returns width; glyph rows from 0
  inline bool textBit(int tx, int ty) const {
    if (tx < 0 || ty < 0 || tx >= COLOR_FB_W || ty >= COLOR_FB_H) return false;
    return _textbuf[(ty >> 3) * COLOR_FB_W + tx] & (1 << (ty & 7));
  }
#endif
public:
#if defined(HELTEC_VISION_MASTER_T190)
  ST7789Display() : DisplayDriver(128, 64), display(&SPI, PIN_TFT_RST, PIN_TFT_DC, PIN_TFT_CS, GEOMETRY_RAWMODE, 320, 170,PIN_TFT_SDA,-1,PIN_TFT_SCL) {_isOn = false;}
#elif defined(THINKNODE_M9)
  ST7789Display() : DisplayDriver(128, 64), display(&SPI, ST7789_RESET, ST7789_RS, ST7789_CS, GEOMETRY_RAWMODE, 320, 240, ST7789_SDA, ST7789_MISO, ST7789_SCK) {_isOn = false;}
#else
  ST7789Display() : DisplayDriver(128, 64), display(&SPI1, PIN_TFT_RST, PIN_TFT_DC, PIN_TFT_CS, GEOMETRY_RAWMODE, 240, 135) {_isOn = false;}
#endif
  bool begin();

  bool isOn() override { return _isOn; }
  void turnOn() override;
  void turnOff() override;
  void clear() override;
  void startFrame(ColorVal bkg = UIColor::window_bkg) override;
  void setTextSize(int sz) override;
  void setColor(ColorVal c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void printWordWrap(const char* str, int max_width) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  uint16_t getTextWidth(const char* str) override;
  void endFrame() override;

#ifdef ST7789_COLOR_FB
  // --- extras for colour builds ---
  void setFlip(bool flip) { if (flip != _flip) { _flip = flip; _force_full = true; } }
  bool isFlipped() const { return _flip; }
  void setBacklight(uint8_t level);          // 255 = full brightness
  uint8_t getBacklight() const { return _backlight; }

  // Pixel-level "canvas" drawing (used by the charging clock). Coordinates are real panel
  // pixels; in tall mode the canvas is 135 wide x 240 high and rotated onto the panel.
  void canvasSetTall(bool tall) { _canvas_tall = tall; }
  int  canvasWidth() const  { return _canvas_tall ? COLOR_FB_H : COLOR_FB_W; }
  int  canvasHeight() const { return _canvas_tall ? COLOR_FB_W : COLOR_FB_H; }
  void canvasFill(int x, int y, int w, int h);
  void canvasRect(int x, int y, int w, int h);
  // draws text with the given OLEDDisplay font; align: 0 = left, 1 = centre, 2 = right (x is the anchor)
  int  canvasText(int x, int y, const char* str, const uint8_t* font, uint8_t align = 0);
  int  canvasTextWidth(const char* str, const uint8_t* font);
  void canvasXbm(int x, int y, const uint8_t* bits, int w, int h, int scale = 1);
  // text drawn through a row mapping: glyph rows [src_y0, src_y1) are stretched or squashed
  // onto canvas rows [dst_y0, dst_y1) (used for the flip-clock animation)
  void canvasTextRows(int x, const char* str, const uint8_t* font, uint8_t align,
                      int src_y0, int src_y1, int dst_y0, int dst_y1);
  // glyph effects for glowing text: 0 = plain, 1 = grown by r px, 2 = shrunk by r px,
  // 3 = outline (the glyph minus its r px shrink)
  void canvasGlyphFx(int x, int y, const char* str, const uint8_t* font, uint8_t align, uint8_t fx, int r);
  // Several effect layers of one string, rendered once (fast path for the nixie digits):
  // layer i is drawn in cols[i] with effect fx[i] (as canvasGlyphFx) and radius r[i].
  void canvasGlyphLayers(int x, int y, const char* str, const uint8_t* font, uint8_t align,
                         int n, const uint8_t* fx, const uint8_t* r, const ColorVal* cols);
  void canvasFillEllipse(int x0, int y0, int x1, int y1);
  void canvasLine(int x0, int y0, int x1, int y1);   // 1 px line in the current colour
  void canvasFillPolygon(const float* xs, const float* ys, int n);
  void canvasRoundRect(int x, int y, int w, int h, int r, bool fill);
#endif
};
