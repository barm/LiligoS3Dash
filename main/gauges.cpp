#include "gauges.h"
#include "display.h" // kDashLabelSize

#include <algorithm>
#include <cmath>
#include <string>

namespace {

// Labels use the 48px font scaled down: it stays sharp, and the size can
// suit each board (kDashLabelSize, display.h).
constexpr float kLabelScale = kDashLabelSize / 48.0f;
constexpr int kLabelHeight = kDashLabelSize + 2;
constexpr int kLabelInkCenter = kDashLabelSize * 23 / 48; // the font's capitals: ink rows 9-37
constexpr int kBoxPad = 4;
constexpr int kGlyphSize = kDashLabelSize;
constexpr int kGlyphGap = 8;
constexpr int kBarLabelGap = 12; // extra space between the pedal label and its bar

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
    return rect_below(inner, kLabelHeight);
}

// The scale drawValueFit would use for `text` in `zone`.
float fitScale(Sprite *sprite, const gfx_font_t *font, const char *text, Rect zone)
{
    sprite->setFont(font);
    sprite->setTextSize(1.0f);
    return std::min((float)zone.w / sprite->textWidth(text), (float)zone.h / font->height);
}

// Draw text right-aligned in the zone, scaled down to fit the zone's
// width and height (never above maxScale). The cell is vertically
// centered in the zone, or pinned to its top when topAlign is set.
void drawValueFit(Sprite *sprite, const gfx_font_t *font, const char *text,
                  Rect zone, float maxScale, bool topAlign = false)
{
    sprite->setFont(font);
    sprite->setTextSize(1.0f);
    float scale = maxScale;
    const int w1 = sprite->textWidth(text);
    if (w1 > 0 && w1 * scale > (float)zone.w)
        scale = (float)zone.w / (float)w1;
    const float hScale = (float)zone.h / (float)font->height;
    if (hScale < scale)
        scale = hScale;
    sprite->setTextSize(scale);
    const int cellH = (int)lroundf(font->height * scale);
    const int y = topAlign ? zone.y : zone.y + (zone.h - cellH) / 2;
    sprite->drawRightString(text, zone.right(), y);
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

int bubble_center_x(int trackX, int trackW, int bubbleW,
                    int minValue, int maxValue, int value)
{
    if (value < minValue)
        value = minValue;
    if (value > maxValue)
        value = maxValue;
    const int travel = trackW - bubbleW;
    const int offset = (int)((long)(value - minValue) * travel / (maxValue - minValue));
    return trackX + bubbleW / 2 + offset;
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
        sprite->fillRect(zone.x, zone.y, zone.w, zone.h, Color::COLOR_YELLOW);
        sprite->setTextColor(Color::COLOR_RED);
    } else {
        switch (threshold_state(thresholds, value)) {
        case GaugeState::Error: sprite->setTextColor(Color::COLOR_RED); break;
        case GaugeState::Warn: sprite->setTextColor(Color::COLOR_ORANGE); break;
        case GaugeState::Normal: sprite->setTextColor(Color::COLOR_WHITE); break;
        }
    }
    drawValueFit(sprite, font, std::to_string(value).c_str(), zone, maxScale);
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
    changed = false;
    int labelEnd = 0;
    Rect zone = labelRow(sprite, box, glyph, label, unit, Color::COLOR_GRAY_MID, &labelEnd);

    // Zone splits into the numeric value (grows) over the vial (16px).
    Rect rows[2];
    const FlexItem rowItems[2] = { {0, 1}, {16, 0} };
    flex_layout(zone, FlexDir::Column, 0, 6, rowItems, 2, rows);
    // In a wide, short cell the value is larger beside the label than
    // under it. Decided on the widest value, so it never jumps.
    const int top = box.y + kBoxPad, left = labelEnd + kGlyphGap;
    const Rect beside = { left, top, rows[0].right() - left, rows[0].bottom() - top };
    const bool useBeside = fitScale(sprite, font, "-888", beside) > fitScale(sprite, font, "-888", rows[0]);
    sprite->setTextColor(Color::COLOR_WHITE);
    drawValueFit(sprite, font, std::to_string(value).c_str(), useBeside ? beside : rows[0], maxScale, true);

    // The vial: 2px outline plus a single 2px center line (zero
    // mark) -- 1px lines wash out on the real panel.
    Rect vial = rows[1];
    sprite->fillRect(vial.x, vial.y, vial.w, 2, Color::COLOR_GRAY_DARK);
    sprite->fillRect(vial.x, vial.bottom() - 2, vial.w, 2, Color::COLOR_GRAY_DARK);
    sprite->fillRect(vial.x, vial.y, 2, vial.h, Color::COLOR_GRAY_DARK);
    sprite->fillRect(vial.right() - 2, vial.y, 2, vial.h, Color::COLOR_GRAY_DARK);
    const int cx = vial.x + vial.w / 2;
    const int bubbleW = vial.w / 8 < 10 ? 10 : (vial.w / 8 > 26 ? 26 : vial.w / 8);
    sprite->fillRect(cx - 1, vial.y - 2, 2, vial.h + 4, Color::COLOR_GRAY_LIGHT);
    // The bubble.
    const int bcx = bubble_center_x(vial.x + 2, vial.w - 4, bubbleW, minValue, maxValue, value);
    sprite->fillRect(bcx - bubbleW / 2, vial.y + 4, bubbleW, vial.h - 8, Color::COLOR_WHITE);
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
    Rect bar = labelRow(sprite, box, Glyph::Pedals, "PEDALS", nullptr, 0);
    bar = rect_below(bar, kBarLabelGap); // breathing room under the label
    sprite->fillRect(bar.x, bar.y, bar.w, bar.h, Color::COLOR_GRAY_DARK);
    sprite->progressBarFromLeft(bar.x, bar.y, bar.w, bar.h,
                                (double)throttle / 100, Color::COLOR_WHITE);
    sprite->progressBarFromLeft(bar.x, bar.y, bar.w, bar.h,
                                (double)brake / 100, Color::COLOR_RED);
}
