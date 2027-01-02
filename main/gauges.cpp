#include "gauges.h"
#include "display.h" // kDashLabelSize

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Labels use the 48px font scaled down: it stays sharp, and the size can
// suit each board (kDashLabelSize, display.h).
constexpr float kLabelScale = kDashLabelSize / 48.0f;
constexpr int kLabelInkCenter = kDashLabelSize * 23 / 48; // the font's capitals: ink rows 9-37
constexpr int kBoxPad = kDashPad;
constexpr int kGlyphSize = kDashLabelSize;
constexpr int kGlyphGap = 8;
constexpr int kVialHeight = 16;
constexpr int kDotInset = 2; // steering dot to the edge of its bar
constexpr int kDotSize = kVialHeight - 2 * kDotInset;
constexpr int kPedalRadius = 12;

// Ink span of a glyph drawn at slot x with the given size: {left
// offset, width} in px, from the generator's measured ink boxes in
// the GlyphIcons cell; the wheel is drawn in px.
void glyph_ink_span(Glyph g, int size, int *left, int *width)
{
    if (g == Glyph::SteeringWheel) {
        *left = 2;
        *width = size + 1; // rim diameter incl. stroke
        return;
    }
    if (g == Glyph::None) {
        *left = 0;
        *width = 0;
        return;
    }
    const int idx = (int)g - 1;
    const float s = (float)size / (float)fonts::GlyphIcons.height;
    *left = (int)lroundf(fonts::GlyphInkLeft[idx] * s);
    *width = (int)lroundf(fonts::GlyphInkWidth[idx] * s);
}

// Label row of a metric cell: glyph (if any) + label text. Returns
// the value zone below the label row. Cells have no border -- the
// view separates them with divider lines (see DashView). The label
// starts a fixed gap after the glyph's INK (not its cell), so the
// visible spacing is the same for every glyph.
Rect labelRow(Sprite *sprite, Rect box, Glyph glyph, const char *label,
              const char *label2, uint16_t label2Color, int *endX = nullptr)
{
    Rect inner = rect_inset(box, kBoxPad);
    int textX = inner.x;
    if (glyph != Glyph::None) {
        draw_glyph(sprite, glyph, inner.x, inner.y, kGlyphSize,
                   Color::COLOR_GRAY_LIGHT);
        int inkLeft, inkWidth;
        glyph_ink_span(glyph, kGlyphSize, &inkLeft, &inkWidth);
        textX += inkLeft + inkWidth + kGlyphGap;
    }
    sprite->setFont(&fonts::RobotoBold48);
    sprite->setTextSize(kLabelScale);
    sprite->setTextColor(Color::COLOR_GRAY_LIGHT);
    sprite->drawString(label, textX, inner.y);
    if (label2) {
        sprite->setTextColor(label2Color);
        sprite->drawString(label2, textX + sprite->textWidth(label), inner.y);
    }
    if (endX)
        *endX = textX + sprite->textWidth(label) + (label2 ? sprite->textWidth(label2) : 0);
    return rect_below(inner, kDashLabelSize, kBoxPad);
}

// Share (0..1) of pixel (px, py) for which inside(x, y) holds.
template <typename F> float pixelCoverage(int px, int py, F inside)
{
    int hits = 0;
    for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++)
            hits += inside(px + (sx + 0.5f) / 4, py + (sy + 0.5f) / 4);
    return hits / 16.0f;
}

// A bar with continuous corners: the curve starts about 1.5 radii from
// the corner and eases in, instead of switching from straight to a
// circle. Where the bar is too thin for that, its ends are half circles.
class RoundBar
{
public:
    RoundBar(Rect r, int radius) : r(r)
    {
        constexpr float kReach = 1.528f;
        const float reach = std::min(radius * kReach, std::min(r.w, r.h) / 2.0f);
        size = (int)ceilf(reach);
        const float n = 2 + 1.25f * (reach / radius - 1) / (kReach - 1);
        // The masks are slow to work out: keep one per bar.
        static std::vector<Corner> cache;
        for (size_t i = 0; i < cache.size(); i++)
            if (cache[i].reach == reach && cache[i].n == n)
                corner = i;
        if (corner < 0) {
            Corner c{ reach, n, std::vector<uint8_t>(size * size) };
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++)
                    c.mask[y * size + x] = (uint8_t)lroundf(255 * pixelCoverage(x, y, [&](float fx, float fy) {
                        const float u = std::max(0.0f, 1 - fx / reach), v = std::max(0.0f, 1 - fy / reach);
                        return powf(u, n) + powf(v, n) <= 1;
                    }));
            cache.push_back(std::move(c));
            corner = (int)cache.size() - 1;
        }
        mask = cache[corner].mask.data();
    }

    // The part of the bar between two columns.
    void fill(Sprite *sprite, int x0, int x1, uint16_t color) const
    {
        x0 = std::max(x0, r.x);
        x1 = std::min(x1, r.right());
        const int midFrom = std::max(x0, r.x + size), midTo = std::min(x1, r.right() - size);
        sprite->fillRect(midFrom, r.y, midTo - midFrom, r.h, color);
        for (int x = x0; x < x1; x++) {
            if (x == midFrom && midTo > midFrom)
                x = midTo; // the middle is done
            if (x >= x1)
                break;
            for (int y = r.y; y < r.bottom(); y++)
                sprite->blendPixel(x, y, color, alpha(x, y));
        }
    }

    // A circle centered in the bar's height, cut off at the bar's edge.
    void dot(Sprite *sprite, float cx, int diameter, uint16_t color) const
    {
        const float cy = r.y + r.h / 2.0f, rad = diameter / 2.0f;
        const int x0 = std::max(r.x, (int)floorf(cx - rad)), x1 = std::min(r.right(), (int)ceilf(cx + rad));
        for (int y = (int)floorf(cy - rad); y < (int)ceilf(cy + rad); y++)
            for (int x = x0; x < x1; x++) {
                const float c = pixelCoverage(x, y, [&](float fx, float fy) {
                    return (fx - cx) * (fx - cx) + (fy - cy) * (fy - cy) <= rad * rad;
                });
                sprite->blendPixel(x, y, color, (int)(c * alpha(x, y)));
            }
    }

private:
    struct Corner {
        float reach, n;
        std::vector<uint8_t> mask; // top left corner, 0..255
    };

    int alpha(int x, int y) const
    {
        const int dx = std::min(x - r.x, r.right() - 1 - x), dy = std::min(y - r.y, r.bottom() - 1 - y);
        return dx >= size || dy >= size ? 255 : mask[dy * size + dx];
    }

    Rect r;
    int size = 0;
    int corner = -1;
    const uint8_t *mask = nullptr;
};

// Where the digits' ink sits in their cells: the font leaves room above,
// below and beside it that must not count as padding.
struct DigitInk {
    int top = 255, bottom = 0;   // rows, bottom exclusive
    int left = 255, right = 255; // smallest empty margin of any digit
};

const DigitInk &digitInk()
{
    static const DigitInk ink = [] {
        DigitInk m;
        const gfx_font_t &f = fonts::RobotoBoldValues;
        for (char c = '0'; c <= '9'; c++) {
            const int i = c - f.first_char, w = f.widths[i];
            const uint8_t *bits = f.bitmaps + f.offsets[i];
            for (int y = 0; y < f.height; y++)
                for (int x = 0; x < w; x++) {
                    const uint8_t two = bits[y * ((w + 1) / 2) + x / 2];
                    if (!(x & 1 ? two & 0x0F : two >> 4))
                        continue;
                    m.top = std::min(m.top, y);
                    m.bottom = std::max(m.bottom, y + 1);
                    m.left = std::min(m.left, x);
                    m.right = std::min(m.right, w - 1 - x);
                }
        }
        return m;
    }();
    return ink;
}

// The largest scale at which the ink of `widest` fits `zone`, 0 if the
// zone is too small for a readable number.
float fitScale(Sprite *sprite, const char *widest, Rect zone)
{
    constexpr int kSmallest = 8; // px
    if (zone.h < kSmallest || zone.w < kSmallest * (int)strlen(widest))
        return 0;
    const DigitInk &ink = digitInk();
    sprite->setFont(&fonts::RobotoBoldValues);
    sprite->setTextSize(1.0f);
    float scale = std::min((float)zone.w / (sprite->textWidth(widest) - ink.left - ink.right),
                           (float)zone.h / (ink.bottom - ink.top));
    // Each digit's advance is rounded to whole pixels; take that back.
    for (;; scale *= 0.995f) {
        sprite->setTextSize(scale);
        if (sprite->textWidth(widest) - (int)((ink.left + ink.right) * scale) <= zone.w)
            return scale;
    }
}

// Draw a number with its ink against the right edge of the zone and
// centered in its height. Sized for `widest`, so it never changes size.
void drawValueFit(Sprite *sprite, const char *text, const char *widest, Rect zone)
{
    const DigitInk &ink = digitInk();
    const float scale = fitScale(sprite, widest, zone);
    if (scale <= 0)
        return;
    sprite->setTextSize(scale);
    const float inkH = (ink.bottom - ink.top) * scale;
    const int y = zone.y + (int)lroundf((zone.h - inkH) / 2 - ink.top * scale);
    sprite->drawRightString(text, zone.right() + (int)(ink.right * scale), y);
}

} // namespace

int metric_value(Metric metric, const dash_data_t &data, OilPressureMode oilMode)
{
    switch (metric) {
    case Metric::OilPressure:
        return oilMode == OilPressureMode::OILP_0 ? data.oil_pressure0 : data.oil_pressure1;
    case Metric::OilTemp: return data.oil_temp;
    case Metric::CoolantTemp: return data.engine_coolant_temp;
    case Metric::Steering: return data.steering;
    case Metric::Throttle: return data.throttle_per;
    case Metric::Brake: return data.brake_per;
    case Metric::Brightness: return data.brightness;
    }
    return 0;
}

// Composite glyphs match the universal ISO 2575 dash symbols: oil
// pressure is an oil can with a drop falling from the spout, coolant
// temperature is a thermometer standing in waves, oil temperature is
// a thermometer with an oil drop. They are pre-rendered by the font
// generator into fonts::GlyphIcons at 2x display resolution with
// properly filtered coverage (assembled at 4x, LANCZOS downscale),
// and the sprite box-filters them the rest of the way -- so the
// antialiasing survives to label size. The steering wheel is drawn
// procedurally: Font Awesome's is Pro-only, and a supercar wheel is
// three spokes.
void draw_glyph(Sprite *sprite, Glyph g, int x, int y, int size, uint16_t color)
{
    if (g == Glyph::None)
        return;
    const int idx = (int)g - 1;
    const float scale = (float)size / (float)fonts::GlyphIcons.height;
    const float inkCenter = (fonts::GlyphInkTop[idx] +
                             fonts::GlyphInkHeight[idx] / 2.0f) * scale;
    const int cellY = y + kLabelInkCenter - (int)lroundf(inkCenter);
    if (fonts::VectorGlyphs[idx].points) { // traced vector glyph
        sprite->drawVectorGlyph(fonts::VectorGlyphs[idx], x, cellY, scale, color);
        return;
    }
    sprite->setTextColor(color);
    sprite->setTextSize(scale);
    sprite->drawIcon(&fonts::GlyphIcons, idx, x, cellY);
}

GaugeState threshold_state(const Thresholds &t, int value)
{
    if (!t.enabled)
        return GaugeState::Normal;
    if (t.highBad) {
        if (value >= t.error)
            return GaugeState::Error;
        if (value >= t.warn)
            return GaugeState::Warn;
    } else {
        if (value <= t.error)
            return GaugeState::Error;
        if (value <= t.warn)
            return GaugeState::Warn;
    }
    return GaugeState::Normal;
}

float dot_center_x(int trackX, int trackW, int dotSize,
                   int minValue, int maxValue, int value)
{
    const float frac = (float)(value - minValue) / (float)(maxValue - minValue);
    return trackX + dotSize / 2.0f + frac * (trackW - dotSize);
}

const char *NumericGauge::labelText() const
{
    if (metric == Metric::OilPressure)
        return oilMode == OilPressureMode::OILP_0 ? "OILP0 " : "OILP1 ";
    return label;
}

bool NumericGauge::update(const dash_data_t &data)
{
    const int now = filter.push(metric_value(metric, data, oilMode));
    changed |= now != value;
    value = now;
    return changed;
}

void NumericGauge::paint(Sprite *sprite, Rect box)
{
    changed = false;
    // Unit follows the name with no parentheses, in dark gray.
    Rect zone = labelRow(sprite, box, glyph, labelText(), unit, Color::COLOR_GRAY_MID);
    if (highlight) {
        // Everything under the label, so the padding is yellow too.
        const int top = zone.y - kBoxPad;
        sprite->fillRect(box.x, top, box.w, box.bottom() - top, Color::COLOR_YELLOW);
        sprite->setTextColor(Color::COLOR_RED);
    } else {
        switch (threshold_state(thresholds, value)) {
        case GaugeState::Error: sprite->setTextColor(Color::COLOR_RED); break;
        case GaugeState::Warn: sprite->setTextColor(Color::COLOR_ORANGE); break;
        case GaugeState::Normal: sprite->setTextColor(Color::COLOR_WHITE); break;
        }
    }
    drawValueFit(sprite, std::to_string(value).c_str(), "888", zone);
}

bool BubbleLevelGauge::update(const dash_data_t &data)
{
    const int now = filter.push(metric_value(metric, data, OilPressureMode::OILP_0));
    changed |= now != value;
    value = now;
    return changed;
}

void BubbleLevelGauge::paint(Sprite *sprite, Rect box)
{
    static constexpr char kWidest[] = "-888";
    changed = false;
    int labelEnd = 0;
    Rect zone = labelRow(sprite, box, glyph, label, unit, Color::COLOR_GRAY_MID, &labelEnd);

    // The value sits above the vial, under the label or, where that
    // makes it larger, beside it.
    const Rect inner = rect_inset(box, kBoxPad);
    const Rect vial = { inner.x, inner.bottom() - kVialHeight, inner.w, kVialHeight };
    const int valueBottom = vial.y - kBoxPad, left = labelEnd + kBoxPad;
    const Rect under = { zone.x, zone.y, zone.w, valueBottom - zone.y };
    const Rect beside = { left, inner.y, inner.right() - left, valueBottom - inner.y };
    const bool useBeside = fitScale(sprite, kWidest, beside) > fitScale(sprite, kWidest, under);
    sprite->setTextColor(Color::COLOR_WHITE);
    drawValueFit(sprite, std::to_string(value).c_str(), kWidest, useBeside ? beside : under);

    // The bar, its zero mark, and the dot on top. Past the ends of the
    // range the dot slides out of the bar.
    const RoundBar bar(vial, vial.h / 2);
    bar.fill(sprite, vial.x, vial.right(), Color::COLOR_GRAY_DARK);
    bar.fill(sprite, vial.x + vial.w / 2 - 1, vial.x + vial.w / 2 + 1, Color::COLOR_GRAY_LIGHT);
    bar.dot(sprite, dot_center_x(vial.x + kDotInset, vial.w - 2 * kDotInset, kDotSize, minValue, maxValue, value),
            kDotSize, Color::COLOR_WHITE);
}

bool PedalGauge::update(const dash_data_t &data)
{
    changed |= data.throttle_per != throttle || data.brake_per != brake;
    throttle = data.throttle_per;
    brake = data.brake_per;
    return changed;
}

void PedalGauge::paint(Sprite *sprite, Rect box)
{
    changed = false;
    const Rect bar = labelRow(sprite, box, Glyph::Pedals, "PEDALS", nullptr, 0);
    // Brake in front of throttle in front of the empty bar, drawn side
    // by side so that no color shows through at the soft edges.
    auto at = [&](int percent) { return bar.x + bar.w * std::clamp(percent, 0, 100) / 100; };
    const int brakeEnd = at(brake), throttleEnd = std::max(brakeEnd, at(throttle));
    const RoundBar round(bar, kPedalRadius);
    round.fill(sprite, bar.x, brakeEnd, Color::COLOR_RED);
    round.fill(sprite, brakeEnd, throttleEnd, Color::COLOR_WHITE);
    round.fill(sprite, throttleEnd, bar.right(), Color::COLOR_GRAY_DARK);
}
