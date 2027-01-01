#ifndef S3DASH_GAUGES_H
#define S3DASH_GAUGES_H

#include "color.h"
#include "dash_data.h"
#include "filter.h"
#include "layout.h"
#include "sprite.h"

// Gauges: the reusable building blocks of the dash views. A gauge
// owns one metric box -- border, glyph, label, value -- and draws
// itself into whatever Rect the view's flex layout hands it. Adding
// a metric to a view is composing gauges; adding a way to SHOW a
// metric is adding a Gauge subclass.

// A channel of dash data a gauge can display.
enum class Metric {
    OilPressure,
    OilTemp,
    CoolantTemp,
    Steering,
    Throttle,
    Brake,
    Brightness,
};

int metric_value(Metric metric, const dash_data_t &data, OilPressureMode oilMode);

// Icon drawn next to a gauge's label (pre-rendered into
// fonts_roboto.h as fonts::GlyphIcons, index = Glyph - 1; drawn as
// vectors in tools/gen_fonts.py, modeled on the ISO 2575 tell-tales).
enum class Glyph {
    None,
    OilCan,        // oil pressure
    OilTemp,       // thermometer + droplet
    Coolant,       // thermometer + waves
    SteeringWheel, // wheel with three spokes
    Pedals,        // twin level bars
};

// Draw glyph `g` inside the square at (x, y) of `size` px.
void draw_glyph(Sprite *sprite, Glyph g, int x, int y, int size, uint16_t color);

// Warning/error thresholds for a numeric gauge. highBad gauges warn
// at or above `warn` and error at or above `error`; lowBad gauges
// (oil pressure) warn/error at or below. Disabled by default.
struct Thresholds {
    bool enabled = false;
    bool highBad = true;
    int warn = 0;
    int error = 0;
};

enum class GaugeState { Normal, Warn, Error };

GaugeState threshold_state(const Thresholds &t, int value);

class Gauge
{
public:
    virtual ~Gauge() = default;
    // Take in new data. Returns true when the gauge would look different
    // from the last paint, so a view can skip gauges that have not moved.
    // Call once per frame: smoothing counts calls.
    virtual bool update(const dash_data_t &data) = 0;
    // Draw the current state. The box must already be cleared.
    virtual void paint(Sprite *sprite, Rect box) = 0;

    void draw(Sprite *sprite, Rect box, const dash_data_t &data)
    {
        update(data);
        paint(sprite, box);
    }
};

// Label + one big number, fit-scaled into the box's value zone.
// Used for OILP (hero font), OILT, ECT and STEER.
class NumericGauge : public Gauge
{
public:
    // `label` includes a trailing space when `unit` is set; the unit
    // is drawn after it in gray, without parentheses ("OILT F").
    // smoothWindow > 1 runs the value through a moving average.
    NumericGauge(const char *label, const char *unit, Metric metric, Glyph glyph,
                 const gfx_font_t *font, float maxScale,
                 Thresholds thresholds = {}, int smoothWindow = 1)
        : label(label), unit(unit), metric(metric), glyph(glyph), font(font),
          maxScale(maxScale), thresholds(thresholds), filter(smoothWindow)
    {
    }

    bool update(const dash_data_t &data) override;
    void paint(Sprite *sprite, Rect box) override;

    // OilPressure only: which sender (drives value and label), and
    // the low-pressure alarm highlight (yellow zone, red digits).
    void setOilMode(OilPressureMode mode)
    {
        if (mode == oilMode)
            return;
        changed = true;
        oilMode = mode;
        filter.reset(); // do not blend the two sensors
    }
    void setHighlight(bool on)
    {
        changed |= on != highlight;
        highlight = on;
    }

    int shown() const { return value; }

private:
    const char *labelText() const;

    const char *label;
    const char *unit;
    Metric metric;
    Glyph glyph;
    const gfx_font_t *font;
    float maxScale;
    Thresholds thresholds;
    MovingAverage filter;
    OilPressureMode oilMode = OilPressureMode::OILP_0;
    bool highlight = false;
    bool changed = true;
    int value = 0;
};

// Bubble level for a bipolar value (steering angle): a horizontal
// vial with a bubble that sits between the center marks at zero and
// travels toward the ends at the range limits, with the numeric
// value written above it.
class BubbleLevelGauge : public Gauge
{
public:
    BubbleLevelGauge(const char *label, const char *unit, Metric metric, Glyph glyph,
                     int minValue, int maxValue, const gfx_font_t *font, float maxScale,
                     int smoothWindow = 1)
        : label(label), unit(unit), metric(metric), glyph(glyph),
          minValue(minValue), maxValue(maxValue), font(font),
          maxScale(maxScale), filter(smoothWindow)
    {
    }

    bool update(const dash_data_t &data) override;
    void paint(Sprite *sprite, Rect box) override;

private:
    const char *label;
    const char *unit;
    Metric metric;
    Glyph glyph;
    bool changed = true;
    int value = 0;
    int minValue, maxValue;
    const gfx_font_t *font;
    float maxScale;
    MovingAverage filter;
};

// X center of the bubble for `value` in a track of width `trackW`
// starting at `trackX`, bubble width `bubbleW`. Exposed for tests.
int bubble_center_x(int trackX, int trackW, int bubbleW,
                    int minValue, int maxValue, int value);

// Throttle/brake: two overlaid left-to-right bars (white throttle,
// red brake) under a two-tone label.
class PedalGauge : public Gauge
{
public:
    bool update(const dash_data_t &data) override;
    void paint(Sprite *sprite, Rect box) override;

private:
    bool changed = true;
    int throttle = 0;
    int brake = 0;
};

#endif
