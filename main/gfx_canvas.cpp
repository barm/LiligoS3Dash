// RGB565 framebuffer canvas implementation. See gfx_canvas.h.
//
// This file is intentionally free of ESP-IDF includes so it can be
// compiled and exercised on a host machine (tools/host_check.cpp).

#include "gfx_canvas.h"
#include "color.h"
#include "fonts_dejavu.h"
#include "lcd.h" // Display (firmware builds only; guarded out in host builds)

#include <cmath>
#include <cstring>

namespace fonts {
// Procedural 7-segment font. Base geometry at text size 1.0:
//   advance 32 px, digit body 26 px wide, cell height 48 px,
//   segment thickness 6 px. Matches the metrics of the LovyanGFX
//   Font7 it replaces closely enough for the existing layouts;
//   fractional sizes (0.5 / 0.55) scale the geometry linearly.
const gfx_font_t Font7 = { GfxFontKind::SEVEN_SEG, 48, 0, 0, nullptr, nullptr, nullptr, nullptr };
} // namespace fonts

void Sprite::setBuffer(uint16_t *buffer, int width, int height)
{
    _buffer = buffer;
    _width = width;
    _height = height;
}

void Sprite::fillScreen(uint16_t color)
{
    if (!_buffer)
        return;
    for (int i = 0; i < _width * _height; i++)
        _buffer[i] = color;
}

void Sprite::fillRect(int x, int y, int w, int h, uint16_t color)
{
    if (!_buffer || w <= 0 || h <= 0)
        return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > _width ? _width : x + w;
    int y1 = y + h > _height ? _height : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = _buffer + yy * _width;
        for (int xx = x0; xx < x1; xx++)
            row[xx] = color;
    }
}

void Sprite::progressBarFromBottom(int x, int y, int width, int height, double percent, uint16_t color)
{
    int computed_height = (int)(percent * height);
    fillRect(x, y, width, height, Color::COLOR_GRAY_DARK);
    fillRect(x, y + height - computed_height, width, computed_height, color);
}

void Sprite::progressBarFromLeft(int x, int y, int width, int height, double percent, uint16_t color)
{
    fillRect(x, y, (int)(width * percent), height, color);
}

// ---------------------------------------------------------------- fonts

int Sprite::glyphAdvance(const gfx_font_t *font, char c) const
{
    if (!font)
        return 0;
    if (font->kind == GfxFontKind::SEVEN_SEG)
        return (c == ' ') ? 16 : 32;
    unsigned char uc = (unsigned char)c;
    if (uc < font->first_char || uc > font->last_char)
        uc = ' ';
    return font->advances[uc - font->first_char];
}

int Sprite::scaledAdvance(const gfx_font_t *font, char c) const
{
    int adv = (int)lroundf(glyphAdvance(font, c) * _textSize);
    return adv < 1 ? 1 : adv;
}

int Sprite::textWidth(const char *text)
{
    if (!_font || !text)
        return 0;
    int w = 0;
    for (const char *p = text; *p; p++)
        w += scaledAdvance(_font, *p);
    return w;
}

void Sprite::drawGlyphBitmap(const gfx_font_t *font, int glyphIndex, int x, int y)
{
    const int gw = font->widths[glyphIndex];
    const int gh = font->height;
    const uint8_t *bits = font->bitmaps + font->offsets[glyphIndex];
    const int rowBytes = (gw + 7) / 8;
    const int dw = (int)lroundf(gw * _textSize);
    const int dh = (int)lroundf(gh * _textSize);
    for (int dy = 0; dy < dh; dy++) {
        int sy = (int)(dy / _textSize);
        if (sy >= gh)
            sy = gh - 1;
        const uint8_t *row = bits + sy * rowBytes;
        for (int dx = 0; dx < dw; dx++) {
            int sx = (int)(dx / _textSize);
            if (sx >= gw)
                sx = gw - 1;
            if (row[sx >> 3] & (0x80 >> (sx & 7)))
                drawPixel(x + dx, y + dy, _textColor);
        }
    }
}

// 7-segment segment map: bit0=A(top) bit1=B(upper right) bit2=C(lower right)
// bit3=D(bottom) bit4=E(lower left) bit5=F(upper left) bit6=G(middle)
static uint8_t sevenSegMask(char c)
{
    switch (c) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case '-': return 0x40;
    default:  return 0x00;
    }
}

void Sprite::drawSevenSegChar(char c, int x, int y)
{
    const float s = _textSize;
    const int w = (int)lroundf(26 * s);          // digit body width
    const int h = (int)lroundf(48 * s);          // cell height
    int t = (int)lroundf(6 * s);                 // segment thickness
    if (t < 1)
        t = 1;
    const int half = h / 2;
    const uint8_t m = sevenSegMask(c);
    if (c == '.') {
        fillRect(x + w - t, y + h - t, t, t, _textColor);
        return;
    }
    if (m & 0x01) fillRect(x, y, w, t, _textColor);                          // A
    if (m & 0x02) fillRect(x + w - t, y, t, half, _textColor);               // B
    if (m & 0x04) fillRect(x + w - t, y + half, t, h - half, _textColor);    // C
    if (m & 0x08) fillRect(x, y + h - t, w, t, _textColor);                  // D
    if (m & 0x10) fillRect(x, y + half, t, h - half, _textColor);            // E
    if (m & 0x20) fillRect(x, y, t, half, _textColor);                       // F
    if (m & 0x40) fillRect(x, y + half - t / 2, w, t, _textColor);           // G
}

void Sprite::drawString(const char *text, int x, int y)
{
    if (!_font || !text || !_buffer)
        return;
    int cx = x;
    for (const char *p = text; *p; p++) {
        if (_font->kind == GfxFontKind::SEVEN_SEG) {
            drawSevenSegChar(*p, cx, y);
        } else {
            unsigned char uc = (unsigned char)*p;
            if (uc < _font->first_char || uc > _font->last_char)
                uc = ' ';
            drawGlyphBitmap(_font, uc - _font->first_char, cx, y);
        }
        cx += scaledAdvance(_font, *p);
    }
}

void Sprite::drawRightString(const char *text, int x, int y)
{
    drawString(text, x - textWidth(text), y);
}

void Sprite::drawCenterString(const char *text, int x, int y)
{
    drawString(text, x - textWidth(text) / 2, y);
}

void Sprite::flush(Display *display)
{
#ifndef S3DASH_HOST_TEST
    if (display && _buffer)
        display->drawFrame(_buffer, _width, _height);
#else
    (void)display;
#endif
}
