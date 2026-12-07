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
  const uint8_t* _font = nullptr;

  uint8_t palIndex(ColorVal c);
  inline void plot(int x, int y, uint8_t idx) {
    if ((unsigned)x >= COLOR_FB_W || (unsigned)y >= COLOR_FB_H) return;
    uint8_t* p = &_fb[y * FB_BPR + (x >> 1)];
    *p = (x & 1) ? ((*p & 0xF0) | idx) : ((*p & 0x0F) | (idx << 4));
  }
  void fillPx(int x, int y, int w, int h, uint8_t idx);
  void copyTextBits(int y0, int y1);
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
};
