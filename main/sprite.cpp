// RGB565 framebuffer canvas implementation. See sprite.h.
//
// This file is intentionally free of ESP-IDF includes so it can be
// compiled and exercised on a host machine (tools/host_check.cpp).

#include "sprite.h"
#include "color.h"
#include "fonts_dejavu.h"
#include "display.h" // Display (firmware builds only; guarded out in host builds)

#include <cmath>
#include <cstring>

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

void Sprite::drawRect(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0)
        return;
    fillRect(x, y, w, 1, color);
    fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color);
    fillRect(x + w - 1, y, 1, h, color);
}

void Sprite::drawLine(int x0, int y0, int x1, int y1, uint16_t color)
{
    const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        drawPixel(x0, y0, color);
        if (x0 == x1 && y0 == y1)
            break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Sprite::drawCircle(int cx, int cy, int r, uint16_t color)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        drawPixel(cx + x, cy + y, color);
        drawPixel(cx - x, cy + y, color);
        drawPixel(cx + x, cy - y, color);
        drawPixel(cx - x, cy - y, color);
        drawPixel(cx + y, cy + x, color);
        drawPixel(cx - y, cy + x, color);
        drawPixel(cx + y, cy - x, color);
        drawPixel(cx - y, cy - x, color);
        y++;
        if (err < 0)
            err += 2 * y + 1;
        else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void Sprite::fillCircle(int cx, int cy, int r, uint16_t color)
{
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r)
            dx++;
        fillRect(cx - dx, cy + dy, 2 * dx + 1, 1, color);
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

void Sprite::drawString(const char *text, int x, int y)
{
    if (!_font || !text || !_buffer)
        return;
    int cx = x;
    for (const char *p = text; *p; p++) {
        unsigned char uc = (unsigned char)*p;
        if (uc < _font->first_char || uc > _font->last_char)
            uc = ' ';
        drawGlyphBitmap(_font, uc - _font->first_char, cx, y);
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

void Sprite::drawIcon(const gfx_font_t *font, int index, int x, int y)
{
    if (!font || !_buffer || index < 0 || index > font->last_char - font->first_char)
        return;
    drawGlyphBitmap(font, index, x, y);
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
