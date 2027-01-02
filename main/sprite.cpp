// RGB565 framebuffer canvas implementation. See sprite.h.
//
// This file is intentionally free of ESP-IDF includes so it can be
// compiled and exercised on a host machine (tools/host_check.cpp).

#include "sprite.h"
#include "color.h"
#include "fonts_roboto.h"
#include "display.h" // Display (firmware builds only; guarded out in host builds)

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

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
    if ((color >> 8) == (color & 0xFF)) // black and white: one repeated byte
        memset(_buffer, color & 0xFF, (size_t)_width * _height * sizeof(uint16_t));
    else
        std::fill_n(_buffer, _width * _height, color);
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

void Sprite::progressBarFromLeft(int x, int y, int width, int height, double fraction, uint16_t color)
{
    fillRect(x, y, (int)(width * fraction), height, color);
}

// ---------------------------------------------------------------- fonts

int Sprite::glyphAdvance(const gfx_font_t *font, char c) const
{
    if (!font)
        return 0;
    unsigned char uc = (unsigned char)c;
    if (uc < font->first_char || uc > font->last_char)
        uc = font->first_char; // a space, except in the values font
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
    const int rowBytes = (gw + 1) / 2; // 4bpp coverage, 2 px per byte
    const int dw = (int)lroundf(gw * _textSize);
    const int dh = (int)lroundf(gh * _textSize);
    // Coverage is box-filtered: each destination pixel averages the
    // source coverage under it, so downscaling (icons at 19px from a
    // 2x render, values at fractional sizes) keeps its antialiasing
    // instead of point-sampling it away. At scale >= 1 the box is a
    // single source pixel, i.e. plain nearest-neighbour.
    // The source span of each column is the same on every row, so work
    // those out once: the divisions are what made large digits slow.
    struct Span { int16_t from, to; };
    static std::vector<Span> cols; // see sprite.h
    cols.resize(dw);
    for (int dx = 0; dx < dw; dx++) {
        int sx0 = (int)(dx / _textSize);
        int sx1 = (int)((dx + 1) / _textSize);
        if (sx0 >= gw)
            sx0 = gw - 1;
        if (sx1 <= sx0)
            sx1 = sx0 + 1;
        if (sx1 > gw)
            sx1 = gw;
        cols[dx] = { (int16_t)sx0, (int16_t)sx1 };
    }
    // Most text lands on black, so those 16 blends are looked up.
    uint16_t onBlack[16];
    for (int cov = 0; cov < 16; cov++) {
        uint16_t px = 0;
        blend(&px, _textColor, cov * 17);
        onBlack[cov] = px;
    }
    const int dx0 = x < 0 ? -x : 0;
    const int dx1 = x + dw > _width ? _width - x : dw;
    static std::vector<uint8_t> coverage; // one destination row
    coverage.resize(dw);
    int haveFrom = -1, haveTo = -1; // source rows `coverage` was made from
    for (int dy = 0; dy < dh; dy++) {
        if (y + dy < 0 || y + dy >= _height)
            continue;
        int sy0 = (int)(dy / _textSize);
        int sy1 = (int)((dy + 1) / _textSize);
        if (sy0 >= gh)
            sy0 = gh - 1;
        if (sy1 <= sy0)
            sy1 = sy0 + 1;
        if (sy1 > gh)
            sy1 = gh;
        if (sy0 != haveFrom || sy1 != haveTo) { // enlarged text repeats rows
            haveFrom = sy0;
            haveTo = sy1;
            for (int dx = dx0; dx < dx1; dx++) {
                const int sx0 = cols[dx].from, sx1 = cols[dx].to;
                int sum = 0;
                for (int yy = sy0; yy < sy1; yy++) {
                    const uint8_t *row = bits + yy * rowBytes;
                    for (int xx = sx0; xx < sx1; xx++) {
                        const uint8_t packed = row[xx >> 1];
                        sum += (xx & 1) ? (packed & 0x0F) : (packed >> 4);
                    }
                }
                const int cnt = (sy1 - sy0) * (sx1 - sx0);
                coverage[dx] = (uint8_t)(cnt > 1 ? sum / cnt : sum);
            }
        }
        uint16_t *dst = _buffer + (y + dy) * _width + x;
        for (int dx = dx0; dx < dx1; dx++) {
            const int cov = coverage[dx];
            if (cov == 0)
                continue;
            if (cov == 15)
                dst[dx] = _textColor;
            else if (dst[dx] == 0)
                dst[dx] = onBlack[cov];
            else
                blend(&dst[dx], _textColor, cov * 17);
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
            uc = _font->first_char;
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
        display->drawFrame(_buffer);
#else
    (void)display;
#endif
}

namespace {

// Rasterized coverage (0-16) of a vector glyph, relative to its cell.
struct GlyphMask {
    const void *points = nullptr;
    float scale = 0;
    int left = 0, top = 0, width = 0, height = 0;
    std::vector<uint8_t> coverage;
};

GlyphMask rasterizeVectorGlyph(const fonts::VectorGlyph &vg, float scale)
{
    // Ink bounds in cell coords, from the polygon points.
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    int total = 0;
    for (int p = 0; p < vg.polyCount; p++)
        total += vg.counts[p];
    for (int i = 0; i < total; i++) {
        const float px = vg.points[2 * i] / 64.0f, py = vg.points[2 * i + 1] / 64.0f;
        if (px < minX) minX = px;
        if (px > maxX) maxX = px;
        if (py < minY) minY = py;
        if (py > maxY) maxY = py;
    }
    const int ox0 = (int)floorf(minX * scale), ox1 = (int)ceilf(maxX * scale);
    const int oy0 = (int)floorf(minY * scale), oy1 = (int)ceilf(maxY * scale);
    GlyphMask mask;
    mask.points = vg.points;
    mask.scale = scale;
    mask.left = ox0;
    mask.top = oy0;
    mask.width = ox1 - ox0;
    mask.height = oy1 - oy0;
    mask.coverage.reserve(mask.width * mask.height);
    for (int oy = oy0; oy < oy1; oy++) {
        for (int ox = ox0; ox < ox1; ox++) {
            int insideCount = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    const float qx = (ox + (sx + 0.5f) / 4.0f) / scale;
                    const float qy = (oy + (sy + 0.5f) / 4.0f) / scale;
                    bool inside = false;
                    int ofs = 0;
                    for (int p = 0; p < vg.polyCount; p++) {
                        const int n = vg.counts[p];
                        int j = n - 1;
                        for (int i = 0; i < n; i++) {
                            const float xi = vg.points[2 * (ofs + i)] / 64.0f;
                            const float yi = vg.points[2 * (ofs + i) + 1] / 64.0f;
                            const float xj = vg.points[2 * (ofs + j)] / 64.0f;
                            const float yj = vg.points[2 * (ofs + j) + 1] / 64.0f;
                            if ((yi > qy) != (yj > qy) &&
                                qx < (xj - xi) * (qy - yi) / (yj - yi) + xi)
                                inside = !inside;
                            j = i;
                        }
                        ofs += n;
                    }
                    if (inside)
                        insideCount++;
                }
            }
            mask.coverage.push_back((uint8_t)insideCount);
        }
    }
    return mask;
}

} // namespace

// Testing 16 points per pixel against the whole outline is far too slow
// to repeat every frame, so each glyph is rasterized once per size.
void Sprite::drawVectorGlyph(const fonts::VectorGlyph &vg, int x, int y, float scale, uint16_t color)
{
    if (!vg.points || vg.polyCount == 0 || scale <= 0)
        return;
    static std::vector<GlyphMask> masks; // see sprite.h
    auto mask = std::find_if(masks.begin(), masks.end(), [&](const GlyphMask &m) {
        return m.points == vg.points && m.scale == scale;
    });
    if (mask == masks.end()) {
        if (masks.size() >= 16) // the dash uses a handful; stay bounded
            masks.clear();
        masks.push_back(rasterizeVectorGlyph(vg, scale));
        mask = masks.end() - 1;
    }
    const uint8_t *cov = mask->coverage.data();
    for (int row = 0; row < mask->height; row++)
        for (int col = 0; col < mask->width; col++, cov++)
            if (*cov)
                blendPixel(x + mask->left + col, y + mask->top + row, color, *cov * 255 / 16);
}
