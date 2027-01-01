#include "gauges.h"

#include <cmath>
#include <string>

namespace {

constexpr int kLabelHeight = 21;
constexpr int kBoxPad = 4;
constexpr int kGlyphSize = 19;
constexpr int kGlyphGap = 5;
constexpr int kBarLabelGap = 12; // extra space between the pedal label and its bar

// Label row of a metric cell: glyph (if any) + label text. Returns
// the value zone below the label row. Cells have no border -- the
// view separates them with divider lines (see DashView).
Rect labelRow(Sprite *sprite, Rect box, Glyph glyph, const char *label,
              const char *label2, uint16_t label2Color)
{
    Rect inner = rect_inset(box, kBoxPad);
    int textX = inner.x;
    if (glyph != Glyph::None) {
        draw_glyph(sprite, glyph, inner.x, inner.y, kGlyphSize,
                   Color::COLOR_GRAY_LIGHT);
        textX += kGlyphSize + kGlyphGap;
    }
    sprite->setFont(&fonts::DejaVuBold18);
    sprite->setTextSize(1);
    sprite->setTextColor(Color::COLOR_GRAY_LIGHT);
    sprite->drawString(label, textX, inner.y);
    if (label2) {
        sprite->setTextColor(label2Color);
        sprite->drawString(label2, textX + sprite->textWidth(label), inner.y);
    }
    return rect_below(inner, kLabelHeight);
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
    }
    return 0;
}

// Glyph drawing works in a 42-unit design space (the FAIcons cell
// height). Composite glyphs match the universal ISO 2575 dash
// symbols: oil pressure is an oil can with a drop falling from the
// spout, coolant temperature is a thermometer standing in waves,
// oil temperature is a thermometer with an oil drop. Each composite's
// ink box (design units, measured from the rasterized parts) is used
// to center the ink on the label text's ink center, like the single
// icons before. The steering wheel is drawn procedurally: Font
// Awesome's is Pro-only, and a supercar wheel is three spokes.
namespace {

constexpr int kFaOilCan = 0, kFaTemp = 1, kFaGauge = 4, kFaDrop = 5;
constexpr int kLabelInkCenter = 9; // DejaVuBold18 caps: ink top 3, height 12

void iconPart(Sprite *sprite, int faIndex, float dx, float dy, float cellH,
              float scale, uint16_t color)
{
    sprite->setTextColor(color);
    sprite->setTextSize(cellH * scale / (float)fonts::FAIcons.height);
    sprite->drawIcon(&fonts::FAIcons, faIndex, (int)lroundf(dx), (int)lroundf(dy));
}

} // namespace

void draw_glyph(Sprite *sprite, Glyph g, int x, int y, int size, uint16_t color)
{
    if (g == Glyph::None)
        return;
    const float s = (float)size / 42.0f; // design units -> px
    // Composite ink boxes in design units: {inkTop, inkHeight}.
    int inkTop = 0, inkH = 42;
    switch (g) {
    case Glyph::OilCan: inkTop = 8; inkH = 23; break;
    case Glyph::OilTemp: inkTop = 1; inkH = 40; break;
    case Glyph::Coolant: inkTop = 1; inkH = 37; break;
    case Glyph::Pedals: inkTop = 1; inkH = 40; break;
    default: break;
    }
    const float oy = y + kLabelInkCenter - (inkTop + inkH / 2.0f) * s;
    auto px = [&](float dx) { return x + dx * s; };
    auto py = [&](float dy) { return oy + dy * s; };

    switch (g) {
    case Glyph::OilCan: // oil can + drop falling from the spout
        iconPart(sprite, kFaOilCan, px(0), py(3), 36 * s, 1.0f, color);
        iconPart(sprite, kFaDrop, px(41), py(17), 10 * s, 1.0f, color);
        break;
    case Glyph::OilTemp: // thermometer + oil drop at the bulb
        iconPart(sprite, kFaTemp, px(6), py(0), 42 * s, 1.0f, color);
        iconPart(sprite, kFaDrop, px(31), py(25), 12 * s, 1.0f, color);
        break;
    case Glyph::Coolant: { // thermometer standing in two wave lines
        // Waves first (the thermometer silhouette draws over them),
        // spanning the full glyph width below the bulb.
        for (int row = 0; row < 2; row++) {
            const float wy = 31 + row * 6;
            int prevX = 0, prevY = 0;
            for (int i = 0; i <= 7; i++) {
                const int xx = (int)lroundf(px(i * 6));
                const int yy = (int)lroundf(py(wy - (i % 2 ? 4 : 0)));
                if (i > 0)
                    sprite->drawLine(prevX, prevY, xx, yy, color);
                prevX = xx;
                prevY = yy;
            }
        }
        iconPart(sprite, kFaTemp, px(14), py(0), 38 * s, 1.0f, color);
        break;
    }
    case Glyph::SteeringWheel: { // three-spoke wheel, drawn vectorially
        const int cx = x + size / 2 + 2, cy = y + kLabelInkCenter;
        const int r = size / 2;
        sprite->drawCircle(cx, cy, r, color);
        sprite->drawCircle(cx, cy, r - 1, color); // 2px rim
        sprite->fillCircle(cx, cy, 2, color);     // hub
        for (int d = 0; d < 2; d++) {             // spokes, 2px
            sprite->drawLine(cx - r + 1, cy + d, cx - 2, cy + d, color); // left
            sprite->drawLine(cx + 2, cy + d, cx + r - 1, cy + d, color); // right
            sprite->drawLine(cx + d, cy + 2, cx + d, cy + r - 1, color); // bottom
        }
        break;
    }
    case Glyph::Pedals:
        iconPart(sprite, kFaGauge, px(1), py(1), 40 * s, 1.0f, color);
        break;
    case Glyph::None:
        break;
    }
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

void NumericGauge::draw(Sprite *sprite, Rect box, const dash_data_t &data)
{
    // Unit follows the name with no parentheses, in dark gray.
    Rect zone = labelRow(sprite, box, glyph, labelText(), unit, Color::COLOR_GRAY_MID);
    const int value = filter.push(metric_value(metric, data, oilMode));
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

void BubbleLevelGauge::draw(Sprite *sprite, Rect box, const dash_data_t &data)
{
    Rect zone = labelRow(sprite, box, glyph, label, unit, Color::COLOR_GRAY_MID);
    const int value = filter.push(metric_value(metric, data, OilPressureMode::OILP_0));

    // Zone splits into the numeric value (grows) over the vial (16px).
    Rect rows[2];
    const FlexItem rowItems[2] = { {0, 1}, {16, 0} };
    flex_layout(zone, FlexDir::Column, 0, 6, rowItems, 2, rows);
    sprite->setTextColor(Color::COLOR_WHITE);
    drawValueFit(sprite, font, std::to_string(value).c_str(), rows[0], maxScale, true);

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

void PedalGauge::draw(Sprite *sprite, Rect box, const dash_data_t &data)
{
    Rect zone = labelRow(sprite, box, Glyph::Pedals, "PEDALS", nullptr, 0);
    zone = rect_below(zone, kBarLabelGap); // breathing room under the label

    // Two pedal stations: brake (wide pedal, red fill) on the left,
    // throttle (narrow pedal, white fill) on the right, each filling
    // from the bottom by its percentage, captioned underneath.
    Rect stations[2];
    const FlexItem items[2] = { {0, 1}, {0, 1} };
    flex_layout(zone, FlexDir::Row, 0, 6, items, 2, stations);
    struct Pedal { int percent; int width; uint16_t fill; const char *caption; };
    const Pedal pedals[2] = {
        { data.brake_per, 34, Color::COLOR_RED, "BRAKE" },
        { data.throttle_per, 22, Color::COLOR_WHITE, "THROTTLE" },
    };
    for (int i = 0; i < 2; i++) {
        const Pedal &p = pedals[i];
        const Rect st = stations[i];
        const int pedalH = st.h - 14; // caption takes the bottom 14px
        const int pedalX = st.x + (st.w - p.width) / 2;
        // Outline (2px) and fill from the bottom.
        sprite->fillRect(pedalX, st.y, p.width, 2, Color::COLOR_GRAY_MID);
        sprite->fillRect(pedalX, st.y + pedalH - 2, p.width, 2, Color::COLOR_GRAY_MID);
        sprite->fillRect(pedalX, st.y, 2, pedalH, Color::COLOR_GRAY_MID);
        sprite->fillRect(pedalX + p.width - 2, st.y, 2, pedalH, Color::COLOR_GRAY_MID);
        int pct = p.percent < 0 ? 0 : (p.percent > 100 ? 100 : p.percent);
        const int fillH = (pedalH - 4) * pct / 100;
        if (fillH > 0)
            sprite->fillRect(pedalX + 2, st.y + pedalH - 2 - fillH,
                             p.width - 4, fillH, p.fill);
        // Caption, centered under the pedal.
        sprite->setFont(&fonts::DejaVu12);
        sprite->setTextSize(1);
        sprite->setTextColor(Color::COLOR_GRAY_LIGHT);
        sprite->drawCenterString(p.caption, st.x + st.w / 2, st.bottom() - 13);
    }
}
