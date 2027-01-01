#ifndef S3DASH_SPRITE_H
#define S3DASH_SPRITE_H

// Sprite: minimal RGB565 framebuffer canvas replacing LovyanGFX.
// (This file was gfx_canvas.h before the rename; the class has always
// been Sprite -- the old sprite.h was only a forwarding shim.)
//
// The S3Dash views only ever used a small slice of the LovyanGFX API
// (fillScreen / fillRect / setColor / setTextColor / setFont / setTextSize /
// drawString / drawRightString / drawCenterString / pushSprite). This class
// implements exactly that slice against a caller-owned framebuffer so the
// views render unchanged. Text uses bitmap fonts generated from
// Roboto / Roboto Bold (fonts_roboto.h).

#include <cstdint>
#include <cstddef>
#include <string>

class Display;

struct gfx_font_t {
    uint8_t height;            // glyph cell height in px at text size 1.0
    uint8_t first_char;
    uint8_t last_char;
    const uint8_t *bitmaps;    // 4bpp coverage (16 AA levels), row-major, high nibble first; per-glyph rows byte aligned
    const uint32_t *offsets;   // byte offset of each glyph in bitmaps (u32: the 147px hero font's blob exceeds 64K)
    const uint8_t *widths;     // bitmap width (px) of each glyph
    const uint8_t *advances;   // horizontal advance (px) of each glyph
};

namespace fonts {
    extern const gfx_font_t Roboto18;     // defined in fonts_roboto.h
    extern const gfx_font_t Roboto12;     // defined in fonts_roboto.h
    extern const gfx_font_t RobotoBold18; // defined in fonts_roboto.h (labels)
    extern const gfx_font_t RobotoBold48; // defined in fonts_roboto.h (values; tabular digits)
    extern const gfx_font_t RobotoBold148; // defined in fonts_roboto.h (hero value; tabular digits)
    extern const gfx_font_t GlyphIcons; // pre-rendered dash glyphs at 2x, AA-filtered (index = Glyph - 1)
    extern const uint8_t GlyphInkLeft[];   // per-glyph ink box within the GlyphIcons cell
    extern const uint8_t GlyphInkTop[];
    extern const uint8_t GlyphInkWidth[];
    extern const uint8_t GlyphInkHeight[];
    struct VectorGlyph {
        const int16_t *points; // x,y pairs, stored-cell coords x64
        const uint8_t *counts; // points per polygon
        uint8_t polyCount;
    };
    extern const VectorGlyph VectorGlyphs[5]; // traced vectors (OilCan, Coolant); null elsewhere
}

class Sprite
{
public:
    Sprite() = default;

    // Attach the framebuffer (RGB565, row-major, width*height pixels).
    // The buffer is owned by the caller (PSRAM in the firmware).
    void setBuffer(uint16_t *buffer, int width, int height);

    void fillScreen(uint16_t color);
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void drawRect(int x, int y, int w, int h, uint16_t color); // 1px outline
    void drawLine(int x0, int y0, int x1, int y1, uint16_t color); // Bresenham
    void drawCircle(int cx, int cy, int r, uint16_t color);        // 1px outline
    void fillCircle(int cx, int cy, int r, uint16_t color);
    // LovyanGFX-style overload: fills with the color last passed to setColor().
    void fillRect(int x, int y, int w, int h) { fillRect(x, y, w, h, _drawColor); }
    void setColor(uint16_t color) { _drawColor = color; }

    // Accepts either an RGB565 value (uint16_t, e.g. Color::COLOR_WHITE) or
    // a 24-bit RGB888 value (e.g. 0xFFFFFF), like the LovyanGFX overloads did.
    template <typename T>
    void setTextColor(T color)
    {
        if constexpr (sizeof(T) <= 2)
            _textColor = (uint16_t)color;
        else
            _textColor = rgb888to565((uint32_t)color);
    }

    void setFont(const gfx_font_t *font) { _font = font; }
    void setTextSize(float size) { _textSize = size; }

    int textWidth(const char *text);
    void drawString(const char *text, int x, int y);
    void drawRightString(const char *text, int x, int y);
    void drawCenterString(const char *text, int x, int y);
    void drawIcon(const gfx_font_t *font, int index, int x, int y); // one glyph by index, current size/color
    // Fill a vector glyph (fonts::VectorGlyph, stored-cell coords)
    // with an even-odd rule and 4x4 supersampled antialiasing.
    // (x, y) is the cell origin, scale maps cell px to output px.
    void drawVectorGlyph(const fonts::VectorGlyph &vg, int x, int y, float scale, uint16_t color);

    // Helpers carried over from the old LGFX_Sprite subclass (sprite.h).
    void progressBarFromBottom(int x, int y, int width, int height, double percent, uint16_t color);
    void progressBarFromLeft(int x, int y, int width, int height, double percent, uint16_t color);
    void drawRightNumber(int value, int x, int y) { drawRightString(std::to_string(value).c_str(), x, y); }

    // Push the whole framebuffer to the panel (replaces pushSprite).
    void flush(Display *display);

private:
    static uint16_t rgb888to565(uint32_t rgb)
    {
        return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
    }

    void drawPixel(int x, int y, uint16_t color)
    {
        if ((unsigned)x < (unsigned)_width && (unsigned)y < (unsigned)_height)
            _buffer[y * _width + x] = color;
    }
    // Alpha-blend a pixel over the framebuffer (alpha 0..255) --
    // the AA path for glyphs, lines and circles.
    void blendPixel(int x, int y, uint16_t color, int alpha)
    {
        if ((unsigned)x < (unsigned)_width && (unsigned)y < (unsigned)_height && alpha > 0)
            blend(&_buffer[y * _width + x], color, alpha);
    }
    static void blend(uint16_t *px, uint16_t color, int alpha)
    {
        if (alpha >= 255) {
            *px = color;
            return;
        }
        const uint16_t bg = *px;
        const int ia = 255 - alpha;
        const int r = (((color >> 11) & 0x1F) * alpha + ((bg >> 11) & 0x1F) * ia) / 255;
        const int g = (((color >> 5) & 0x3F) * alpha + ((bg >> 5) & 0x3F) * ia) / 255;
        const int b = ((color & 0x1F) * alpha + (bg & 0x1F) * ia) / 255;
        *px = (uint16_t)((r << 11) | (g << 5) | b);
    }
    void drawGlyphBitmap(const gfx_font_t *font, int glyphIndex, int x, int y);
    int glyphAdvance(const gfx_font_t *font, char c) const;
    int scaledAdvance(const gfx_font_t *font, char c) const;

    uint16_t *_buffer = nullptr;
    int _width = 0;
    int _height = 0;
    uint16_t _drawColor = 0xFFFF;
    uint16_t _textColor = 0xFFFF;
    const gfx_font_t *_font = nullptr;
    float _textSize = 1.0f;
};

#endif
