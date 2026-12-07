#ifdef ST7789

#include "ST7789Display.h"
#include <math.h>
#if defined(ST7789_COLOR_FB) && defined(NRF52_PLATFORM)
  #include <HardwarePWM.h>
#endif

#ifndef X_OFFSET
#define X_OFFSET 0  // No offset needed for landscape
#endif

#ifndef Y_OFFSET
#define Y_OFFSET 1  // Vertical offset to prevent top row cutoff
#endif

#ifdef HELTEC_VISION_MASTER_T190
  #define SCALE_X  2.5f        // 320 / 128
  #define SCALE_Y  2.65625f    // 170 / 64
#else
  #define SCALE_X  1.875f      // 240 / 128
  #define SCALE_Y  2.109375f   // 135 / 64
#endif

#ifdef DISPLAY_SCALE_X
  #define SCALE_X DISPLAY_SCALE_X
#endif

#ifdef DISPLAY_SCALE_Y
  #define SCALE_Y DISPLAY_SCALE_Y
#endif

// Color scheme
#ifdef ST7789_COLOR_FB
// RGB565 defaults (plain white on black); companion UI themes overwrite these at runtime
ColorVal UIColor::window_bkg = 0x0000;
ColorVal UIColor::title_bkg = 0x0000;
ColorVal UIColor::title_txt = 0xFFFF;
ColorVal UIColor::primary_txt = 0xFFFF;
ColorVal UIColor::secondary_txt = 0xFFFF;
ColorVal UIColor::warning_txt = 0xFFFF;
ColorVal UIColor::popup_bkg = 0x0000;
ColorVal UIColor::popup_txt = 0xFFFF;
ColorVal UIColor::corp_blue = 0xFFFF;
#else
ColorVal UIColor::window_bkg = OLEDDISPLAY_COLOR::BLACK;
ColorVal UIColor::title_bkg = OLEDDISPLAY_COLOR::BLACK;
ColorVal UIColor::title_txt = OLEDDISPLAY_COLOR::WHITE;
ColorVal UIColor::primary_txt = OLEDDISPLAY_COLOR::WHITE;
ColorVal UIColor::secondary_txt = OLEDDISPLAY_COLOR::WHITE;
ColorVal UIColor::warning_txt = OLEDDISPLAY_COLOR::WHITE;
ColorVal UIColor::popup_bkg = OLEDDISPLAY_COLOR::BLACK;
ColorVal UIColor::popup_txt = OLEDDISPLAY_COLOR::WHITE;
ColorVal UIColor::corp_blue = OLEDDISPLAY_COLOR::WHITE;
#endif

bool ST7789Display::begin() {
  if(!_isOn) {
    pinMode(PIN_TFT_VDD_CTL, OUTPUT);
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    digitalWrite(PIN_TFT_VDD_CTL, LOW);
  #ifdef PIN_TFT_LEDA_CTL_ACTIVE
    digitalWrite(PIN_TFT_LEDA_CTL, PIN_TFT_LEDA_CTL_ACTIVE);
  #else
    digitalWrite(PIN_TFT_LEDA_CTL, LOW);
  #endif
    digitalWrite(PIN_TFT_RST, HIGH);

  #ifdef ST7789_COLOR_FB
    display.buffer = _textbuf;   // full-height text buffer; OLEDDisplay won't malloc its own
  #endif
    display.init();
    display.landscapeScreen();
    #ifdef DISPLAY_FLIP_VERTICALLY
    display.flipScreenVertically();
    #endif
    display.displayOn();
    setCursor(0,0);
  #ifdef ST7789_COLOR_FB
    _force_full = true;
    endFrame();   // paint the panel from our framebuffer
  #endif

    _isOn = true;
  }
  return true;
}

void ST7789Display::turnOn() {
  if (!_isOn) {
  #ifdef ST7789_COLOR_FB
    _backlight = 255;   // turnOn below always drives the backlight to full
  #endif
    // Restore power to the display but keep backlight off
    digitalWrite(PIN_TFT_VDD_CTL, LOW);
    digitalWrite(PIN_TFT_RST, HIGH);
    
    // Re-initialize the display
    display.init();
    display.displayOn();
    #ifdef DISPLAY_FLIP_VERTICALLY
    display.flipScreenVertically();
    #endif
    delay(20);

  #ifdef ST7789_COLOR_FB
    _force_full = true;
    endFrame();   // repaint last frame before the backlight comes on
  #endif
    // Now turn on the backlight
  #ifdef PIN_TFT_LEDA_CTL_ACTIVE
    digitalWrite(PIN_TFT_LEDA_CTL, PIN_TFT_LEDA_CTL_ACTIVE);
  #else
    digitalWrite(PIN_TFT_LEDA_CTL, LOW);
  #endif    
    _isOn = true;
  }
}

void ST7789Display::turnOff() {
#ifdef ST7789_COLOR_FB
  setBacklight(255);   // release PWM so the pin can be driven off below
#endif
  digitalWrite(PIN_TFT_VDD_CTL, HIGH);
#ifdef PIN_TFT_LEDA_CTL_ACTIVE
  digitalWrite(PIN_TFT_LEDA_CTL, !PIN_TFT_LEDA_CTL_ACTIVE);
#else
  digitalWrite(PIN_TFT_LEDA_CTL, HIGH);
#endif
  digitalWrite(PIN_TFT_RST, LOW);
  _isOn = false;
}

#ifdef ST7789_COLOR_FB

uint8_t ST7789Display::palIndex(ColorVal c) {
  for (uint8_t i = 0; i < _npal; i++) {
    if (_pal_raw[i] == c) return i;
  }
  if (_npal < 16) {
    _pal_raw[_npal] = c;
    _pal[_npal] = (uint16_t)((c >> 8) | (c << 8));
    return _npal++;
  }
  return _npal - 1;   // palette full (shouldn't happen with themes), reuse last
}

void ST7789Display::fillPx(int x, int y, int w, int h, uint8_t idx) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > COLOR_FB_W) w = COLOR_FB_W - x;
  if (y + h > COLOR_FB_H) h = COLOR_FB_H - y;
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      plot(xx, yy, idx);
}

// copy set pixels of OLEDDisplay's 1-bit page buffer (rows y0..y1) into the colour buffer
void ST7789Display::copyTextBits(int y0, int y1) {
  const uint8_t* buf = display.buffer;
  if (y0 < 0) y0 = 0;
  if (y1 > COLOR_FB_H) y1 = COLOR_FB_H;
  for (int y = y0; y < y1; y++) {
    const uint8_t* page = buf + (y >> 3) * COLOR_FB_W;
    uint8_t mask = 1 << (y & 7);
    for (int x = 0; x < COLOR_FB_W; x++) {
      if (page[x] & mask) plot(x, y, _cur);
    }
  }
}

void ST7789Display::clear() {
  _npal = 0;
  uint8_t bg = palIndex(UIColor::window_bkg);
  memset(_fb, (bg << 4) | bg, sizeof(_fb));
  _force_full = true;
}

void ST7789Display::startFrame(ColorVal bkg) {
  _npal = 0;
  uint8_t bg = palIndex(bkg);
  memset(_fb, (bg << 4) | bg, sizeof(_fb));
  setColor(UIColor::primary_txt);
  setTextSize(1);
}

void ST7789Display::setTextSize(int sz) {
  _font = (sz == 2) ? ArialMT_Plain_24 : ArialMT_Plain_16;
  display.setFont(_font);
}

void ST7789Display::setColor(ColorVal c) {
  _color = c;
  _cur = palIndex(c);
}

void ST7789Display::setCursor(int x, int y) {
  _x = x*SCALE_X + X_OFFSET;
  _y = y*SCALE_Y + Y_OFFSET;
}

void ST7789Display::print(const char* str) {
  int fh = pgm_read_byte((_font ? _font : ArialMT_Plain_16) + 1);
  memset(_textbuf, 0, sizeof(_textbuf));
  display.setColor(OLEDDISPLAY_COLOR::WHITE);
  display.drawString(_x, _y, str);
  copyTextBits(_y, _y + fh + 2);
}

void ST7789Display::printWordWrap(const char* str, int max_width) {
  memset(_textbuf, 0, sizeof(_textbuf));
  display.setColor(OLEDDISPLAY_COLOR::WHITE);
  display.drawStringMaxWidth(_x, _y, max_width*SCALE_X, str);
  copyTextBits(_y, COLOR_FB_H);
}

void ST7789Display::fillRect(int x, int y, int w, int h) {
  fillPx(x*SCALE_X + X_OFFSET, y*SCALE_Y + Y_OFFSET, w*SCALE_X, h*SCALE_Y, _cur);
}

void ST7789Display::drawRect(int x, int y, int w, int h) {
  int px = x*SCALE_X + X_OFFSET, py = y*SCALE_Y + Y_OFFSET;
  int pw = w*SCALE_X, ph = h*SCALE_Y;
  fillPx(px, py, pw, 1, _cur);
  fillPx(px, py + ph - 1, pw, 1, _cur);
  fillPx(px, py, 1, ph, _cur);
  fillPx(px + pw - 1, py, 1, ph, _cur);
}

void ST7789Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  uint16_t startX = x * SCALE_X + X_OFFSET;
  uint16_t startY = y * SCALE_Y + Y_OFFSET;
  uint16_t widthInBytes = (w + 7) / 8;
  for (uint16_t by = 0; by < h; by++) {
    int y1 = startY + (int)(by * SCALE_Y);
    int y2 = startY + (int)((by + 1) * SCALE_Y);
    for (uint16_t bx = 0; bx < w; bx++) {
      int x1 = startX + (int)(bx * SCALE_X);
      int x2 = startX + (int)((bx + 1) * SCALE_X);
      uint8_t bitMask = 0x80 >> (bx & 7);
      if (pgm_read_byte(bits + (by * widthInBytes) + (bx / 8)) & bitMask) {
        fillPx(x1, y1, x2 - x1, y2 - y1, _cur);
      }
    }
  }
}

uint16_t ST7789Display::getTextWidth(const char* str) {
  return display.getStringWidth(str) / SCALE_X;
}

void ST7789Display::endFrame() {
  // only push rows whose content (or palette) changed since the last frame
  uint32_t pal_hash = 2166136261u;
  for (uint8_t i = 0; i < 16; i++) { pal_hash = (pal_hash ^ (i < _npal ? _pal[i] : 0)) * 16777619u; }
  if (_force_full || pal_hash != _last_pal_hash) {
    // the panel's extra physical row (outside the framebuffer) gets the background colour
    display.pushSolidRow(_flip ? 0 : COLOR_FB_H, _pal[0]);
    _last_pal_hash = pal_hash;
  }
  int run_start = -1;
  for (int y = 0; y <= COLOR_FB_H; y++) {
    bool dirty = false;
    if (y < COLOR_FB_H) {
      uint32_t h = pal_hash;
      const uint8_t* row = &_fb[y * FB_BPR];
      for (int i = 0; i < FB_BPR; i++) h = (h ^ row[i]) * 16777619u;
      dirty = _force_full || h != _row_hash[y];
      _row_hash[y] = h;
    }
    if (dirty && run_start < 0) run_start = y;
    if (!dirty && run_start >= 0) {
      display.pushIndexedRows(_fb, _pal, run_start, y, _flip);
      run_start = -1;
    }
  }
  _force_full = false;
}

void ST7789Display::applyBacklight() {
  if (!_isOn) return;
#ifdef PIN_TFT_LEDA_CTL_ACTIVE
  const bool active_high = PIN_TFT_LEDA_CTL_ACTIVE;
#else
  const bool active_high = false;   // T114: LOW = backlight on
#endif
  if (_backlight >= 255) {
  #ifdef NRF52_PLATFORM
    for (int i = 0; i < HWPWM_MODULE_NUM; i++) HwPWMx[i]->removePin(PIN_TFT_LEDA_CTL);
  #endif
    pinMode(PIN_TFT_LEDA_CTL, OUTPUT);
    digitalWrite(PIN_TFT_LEDA_CTL, active_high ? HIGH : LOW);
  } else {
    analogWrite(PIN_TFT_LEDA_CTL, active_high ? _backlight : (255 - _backlight));
  }
}

void ST7789Display::setBacklight(uint8_t level) {
  if (level == _backlight) return;
  _backlight = level;
  applyBacklight();
}

void ST7789Display::canvasFill(int x, int y, int w, int h) {
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      if (xx >= 0 && yy >= 0 && xx < canvasWidth() && yy < canvasHeight()) canvasPlot(xx, yy, _cur);
}

void ST7789Display::canvasRect(int x, int y, int w, int h) {
  canvasFill(x, y, w, 1);  canvasFill(x, y + h - 1, w, 1);
  canvasFill(x, y, 1, h);  canvasFill(x + w - 1, y, 1, h);
}

int ST7789Display::canvasTextWidth(const char* str, const uint8_t* font) {
  display.setFont(font);
  int w = display.getStringWidth(str);
  display.setFont(_font ? _font : ArialMT_Plain_16);
  return w;
}

// separable square dilation (grow=true) or erosion of a w x h byte mask by radius r
static void morph(const uint8_t* src, uint8_t* tmp, uint8_t* dst, int w, int h, int r, bool grow) {
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      uint8_t v = grow ? 0 : 1;
      for (int d = -r; d <= r; d++) {
        int xx = x + d;
        uint8_t b = (xx >= 0 && xx < w) ? src[y * w + xx] : 0;
        if (grow) { if (b) { v = 1; break; } } else if (!b) { v = 0; break; }
      }
      tmp[y * w + x] = v;
    }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      uint8_t v = grow ? 0 : 1;
      for (int d = -r; d <= r; d++) {
        int yy = y + d;
        uint8_t b = (yy >= 0 && yy < h) ? tmp[yy * w + x] : 0;
        if (grow) { if (b) { v = 1; break; } } else if (!b) { v = 0; break; }
      }
      dst[y * w + x] = v;
    }
}

void ST7789Display::canvasGlyphLayers(int x, int y, const char* str, const uint8_t* font, uint8_t align,
                                      int n, const uint8_t* fx, const uint8_t* r, const ColorVal* cols) {
  enum { GW = 56, GH = 72 };
  static uint8_t m[GW * GH], o[GW * GH];
  static_assert(GW * GH <= sizeof(_textbuf), "scratch must fit the text buffer");
  uint8_t* t = _textbuf;     // free once the glyph has been copied into m (saves 4 KB of RAM)
  int pad = 0;
  for (int i = 0; i < n; i++) if (fx[i] == 1 && r[i] > pad) pad = r[i];
  int w = renderToTextBuf(str, font);
  int fh = pgm_read_byte(font + 1);
  int mw = w + 2 * pad, mh = fh + 2 * pad;
  if (mw > GW || mh > GH) {                 // too big for the scratch masks: slow path
    for (int i = 0; i < n; i++) { setColor(cols[i]); canvasGlyphFx(x, y, str, font, align, fx[i], r[i]); }
    return;
  }
  for (int yy = 0; yy < mh; yy++)
    for (int xx = 0; xx < mw; xx++) m[yy * mw + xx] = textBit(xx - pad, yy - pad) ? 1 : 0;
  int x0 = ((align == 1) ? x - w / 2 : (align == 2) ? x - w : x) - pad, y0 = y - pad;
  for (int i = 0; i < n; i++) {
    const uint8_t* src = m;
    if (fx[i] == 1 || fx[i] == 2) { morph(m, t, o, mw, mh, r[i], fx[i] == 1); src = o; }
    else if (fx[i] == 3) {
      morph(m, t, o, mw, mh, r[i], false);
      for (int k = 0; k < mw * mh; k++) o[k] = m[k] && !o[k];
      src = o;
    }
    setColor(cols[i]);
    for (int yy = 0; yy < mh; yy++) {
      int cy = y0 + yy;
      if (cy < 0 || cy >= canvasHeight()) continue;
      for (int xx = 0; xx < mw; xx++) {
        int cx = x0 + xx;
        if (src[yy * mw + xx] && cx >= 0 && cx < canvasWidth()) canvasPlot(cx, cy, _cur);
      }
    }
  }
}

int ST7789Display::renderToTextBuf(const char* str, const uint8_t* font) {
  display.setFont(font);
  int w = display.getStringWidth(str);
  memset(_textbuf, 0, sizeof(_textbuf));
  display.setColor(OLEDDISPLAY_COLOR::WHITE);
  display.drawString(0, 0, str);
  display.setFont(_font ? _font : ArialMT_Plain_16);
  return w;
}

void ST7789Display::canvasTextRows(int x, const char* str, const uint8_t* font, uint8_t align,
                                   int src_y0, int src_y1, int dst_y0, int dst_y1) {
  int w = renderToTextBuf(str, font);
  int x0 = (align == 1) ? x - w / 2 : (align == 2) ? x - w : x;
  int sh = src_y1 - src_y0, dh = dst_y1 - dst_y0;
  if (sh <= 0 || dh <= 0) return;
  for (int dy = dst_y0; dy < dst_y1; dy++) {
    int ty = src_y0 + ((dy - dst_y0) * sh) / dh;   // nearest source row
    for (int tx = 0; tx < w && tx < COLOR_FB_W; tx++) {
      if (textBit(tx, ty)) {
        int cx = x0 + tx;
        if (cx >= 0 && dy >= 0 && cx < canvasWidth() && dy < canvasHeight()) canvasPlot(cx, dy, _cur);
      }
    }
  }
}

void ST7789Display::canvasGlyphFx(int x, int y, const char* str, const uint8_t* font, uint8_t align, uint8_t fx, int r) {
  int w = renderToTextBuf(str, font);
  int fh = pgm_read_byte(font + 1);
  int x0 = (align == 1) ? x - w / 2 : (align == 2) ? x - w : x;
  int pad = (fx == 1) ? r : 0;
  for (int ty = -pad; ty < fh + pad && ty < COLOR_FB_H; ty++) {
    for (int tx = -pad; tx < w + pad && tx < COLOR_FB_W; tx++) {
      bool on;
      if (fx == 1) {            // grown: any set pixel within r (square)
        on = false;
        for (int dy = -r; dy <= r && !on; dy++)
          for (int dx = -r; dx <= r && !on; dx++) on = textBit(tx + dx, ty + dy);
      } else if (fx == 2 || fx == 3) {   // shrunk: every pixel within r set
        bool all = textBit(tx, ty);
        for (int dy = -r; dy <= r && all; dy++)
          for (int dx = -r; dx <= r && all; dx++) all = textBit(tx + dx, ty + dy);
        on = (fx == 2) ? all : (textBit(tx, ty) && !all);
      } else {
        on = textBit(tx, ty);
      }
      if (on) {
        int cx = x0 + tx, cy = y + ty;
        if (cx >= 0 && cy >= 0 && cx < canvasWidth() && cy < canvasHeight()) canvasPlot(cx, cy, _cur);
      }
    }
  }
}

void ST7789Display::canvasLine(int x0, int y0, int x1, int y1) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (int n = 0; n < 1024; n++) {                 // bounded: canvas is at most 240 px across
    if (x0 >= 0 && y0 >= 0 && x0 < canvasWidth() && y0 < canvasHeight()) canvasPlot(x0, y0, _cur);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void ST7789Display::canvasFillEllipse(int x0, int y0, int x1, int y1) {
  float cx = (x0 + x1) / 2.0f, cy = (y0 + y1) / 2.0f;
  float rx = (x1 - x0) / 2.0f + 0.5f, ry = (y1 - y0) / 2.0f + 0.5f;
  if (rx <= 0 || ry <= 0) return;
  for (int y = y0; y <= y1; y++) {
    float dy = (y - cy) / ry;
    float t = 1.0f - dy * dy;
    if (t < 0) continue;
    float half = rx * sqrtf(t);
    int xa = (int)ceilf(cx - half), xb = (int)floorf(cx + half);
    canvasFill(xa, y, xb - xa + 1, 1);
  }
}

void ST7789Display::canvasFillPolygon(const float* xs, const float* ys, int n) {
  if (n < 3 || n > 16) return;   // crossing buffer holds 16
  if (n < 3) return;
  float ymin = ys[0], ymax = ys[0];
  for (int i = 1; i < n; i++) { if (ys[i] < ymin) ymin = ys[i]; if (ys[i] > ymax) ymax = ys[i]; }
  float xc[16];
  for (int y = (int)ceilf(ymin); y <= (int)floorf(ymax); y++) {
    float sy = y + 0.5f;
    int k = 0;
    for (int i = 0, j = n - 1; i < n && k < 16; j = i++) {
      if ((ys[i] <= sy && ys[j] > sy) || (ys[j] <= sy && ys[i] > sy)) {
        xc[k++] = xs[i] + (sy - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
      }
    }
    for (int a = 1; a < k; a++) { float v = xc[a]; int b = a - 1; while (b >= 0 && xc[b] > v) { xc[b+1] = xc[b]; b--; } xc[b+1] = v; }
    for (int a = 0; a + 1 < k; a += 2) {
      int xa = (int)ceilf(xc[a] - 0.5f), xb = (int)floorf(xc[a+1] - 0.5f);
      if (xb >= xa) canvasFill(xa, y, xb - xa + 1, 1);
    }
  }
}

void ST7789Display::canvasRoundRect(int x, int y, int w, int h, int r, bool fill) {
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;
  for (int i = 0; i < h; i++) {
    int inset = 0;
    int d = (i < r) ? (r - i) : (i >= h - r) ? (i - (h - 1 - r)) : 0;   // distance into a corner band
    if (d > 0) { float f = (float)d; inset = r - (int)sqrtf((float)(r * r) - (f - 0.5f) * (f - 0.5f)); if (inset < 0) inset = 0; }
    if (fill || i == 0 || i == h - 1) {
      canvasFill(x + inset, y + i, w - 2 * inset, 1);
    } else {
      canvasFill(x + inset, y + i, 1, 1);
      canvasFill(x + w - 1 - inset, y + i, 1, 1);
    }
  }
}

int ST7789Display::canvasText(int x, int y, const char* str, const uint8_t* font, uint8_t align) {
  // render into the (otherwise unused) 1-bit text buffer at row 0, then copy with rotation
  int w = renderToTextBuf(str, font);
  int fh = pgm_read_byte(font + 1);
  int x0 = (align == 1) ? x - w / 2 : (align == 2) ? x - w : x;
  for (int ty = 0; ty < fh && ty < COLOR_FB_H; ty++) {
    const uint8_t* page = _textbuf + (ty >> 3) * COLOR_FB_W;
    uint8_t mask = 1 << (ty & 7);
    for (int tx = 0; tx < w && tx < COLOR_FB_W; tx++) {
      if (page[tx] & mask) {
        int cx = x0 + tx, cy = y + ty;
        if (cx >= 0 && cy >= 0 && cx < canvasWidth() && cy < canvasHeight()) canvasPlot(cx, cy, _cur);
      }
    }
  }
  display.setFont(_font ? _font : ArialMT_Plain_16);
  return w;
}

void ST7789Display::canvasXbm(int x, int y, const uint8_t* bits, int w, int h, int scale) {
  int bpr = (w + 7) / 8;
  for (int by = 0; by < h; by++)
    for (int bx = 0; bx < w; bx++)
      if (pgm_read_byte(bits + by * bpr + bx / 8) & (0x80 >> (bx & 7)))
        canvasFill(x + bx * scale, y + by * scale, scale, scale);
}

#else  // mono path (original)

void ST7789Display::clear() {
  display.clear();
}

void ST7789Display::startFrame(ColorVal bkg) {
  display.clear();  // TODO: use bkg
  setColor(UIColor::primary_txt);
  display.setFont(ArialMT_Plain_16);
}

void ST7789Display::setTextSize(int sz) {
  switch(sz) {
    case 1 :
      display.setFont(ArialMT_Plain_16);
      break;
    case 2 :
      display.setFont(ArialMT_Plain_24);
      break;
    default:
      display.setFont(ArialMT_Plain_16);
  }
}

void ST7789Display::setColor(ColorVal c) {
  _color = c;
  display.setColor((OLEDDISPLAY_COLOR)_color);
  display.setRGB(_color == OLEDDISPLAY_COLOR::WHITE ? ST77XX_WHITE : ST77XX_BLACK);
}

void ST7789Display::setCursor(int x, int y) {
  _x = x*SCALE_X + X_OFFSET;
  _y = y*SCALE_Y + Y_OFFSET;
}

void ST7789Display::print(const char* str) {
  display.drawString(_x, _y, str);
}

void ST7789Display::printWordWrap(const char* str, int max_width) {
  display.drawStringMaxWidth(_x, _y, max_width*SCALE_X, str);
}

void ST7789Display::fillRect(int x, int y, int w, int h) {
  display.fillRect(x*SCALE_X + X_OFFSET, y*SCALE_Y + Y_OFFSET, w*SCALE_X, h*SCALE_Y);
}

void ST7789Display::drawRect(int x, int y, int w, int h) {
  display.drawRect(x*SCALE_X + X_OFFSET, y*SCALE_Y + Y_OFFSET, w*SCALE_X, h*SCALE_Y);
}

void ST7789Display::drawXbm(int x, int y, const uint8_t* bits, int w, int h) {
  // Calculate the base position in display coordinates
  uint16_t startX = x * SCALE_X + X_OFFSET;
  uint16_t startY = y * SCALE_Y + Y_OFFSET;
  
  // Width in bytes for bitmap processing
  uint16_t widthInBytes = (w + 7) / 8;
  
  // Process the bitmap row by row
  for (uint16_t by = 0; by < h; by++) {
    // Calculate the target y-coordinates for this logical row
    int y1 = startY + (int)(by * SCALE_Y);
    int y2 = startY + (int)((by + 1) * SCALE_Y);
    int block_h = y2 - y1;
    
    // Scan across the row bit by bit
    for (uint16_t bx = 0; bx < w; bx++) {
      // Calculate the target x-coordinates for this logical column
      int x1 = startX + (int)(bx * SCALE_X);
      int x2 = startX + (int)((bx + 1) * SCALE_X);
      int block_w = x2 - x1;
      
      // Get the current bit
      uint16_t byteOffset = (by * widthInBytes) + (bx / 8);
      uint8_t bitMask = 0x80 >> (bx & 7);
      bool bitSet = pgm_read_byte(bits + byteOffset) & bitMask;
      
      // If the bit is set, draw a block of pixels
      if (bitSet) {
        // Draw the block as a filled rectangle
        display.fillRect(x1, y1, block_w, block_h);
      }
    }
  }
}

uint16_t ST7789Display::getTextWidth(const char* str) {
  return display.getStringWidth(str) / SCALE_X;
}

void ST7789Display::endFrame() {
  display.display();
}

#endif  // ST7789_COLOR_FB
#endif  // ST7789
