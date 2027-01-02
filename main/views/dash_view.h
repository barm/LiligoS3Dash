#ifndef S3DASH_DASH_VIEW_H
#define S3DASH_DASH_VIEW_H

#include "color.h"
#include "dash_data.h"
#include "display.h"
#include "gauges.h"
#include "sprite.h"

// OilPressureMode lives in dash_data.h.
// Single value since the second view was removed: the dash
// view is the only run mode. The enum (and its NVS packing in input.h)
// stays so the persisted format is unchanged; a stored value from the
// old two-mode firmware is out of range here and reverts to default.
enum class DisplayMode { DASH_MOUNT };

// The one driving view (dash-mounted layout). Was DashMountedView
// before the rename; see PORT.md.
//
// The view is a composition of gauges (gauges.h) placed by the flex
// layout (layout.h); cells are separated by divider lines, not boxes.
class DashView
{
private:
    Sprite *sprite;
    bool repaintAll = true;

    // Thresholds: oil pressure is low-bad (warn <= 12 psi, error
    // <= 7; the RPM-aware alarm in input.cpp stays the primary
    // warning, and uses the unsmoothed value), temps are high-bad.
    // Steering is a bubble level over one turn of the wheel, half a turn
    // each way, with a 5-frame smoothing window.
    NumericGauge oilpGauge{ "OILP", "PSI", Metric::OilPressure, Glyph::OilCan,
                            Thresholds{ true, false, 12, 7 }, kOilSmoothFrames };
    NumericGauge oiltGauge{ "OILT ", "F", Metric::OilTemp, Glyph::OilTemp,
                            Thresholds{ true, true, 250, 270 } };
    NumericGauge ectGauge{ "ECT ", "F", Metric::CoolantTemp, Glyph::Coolant,
                           Thresholds{ true, true, 225, 240 } };
#if CONFIG_S3DASH_SHOW_BRIGHTNESS
    NumericGauge steerGauge{ "BRIGHT ", "%", Metric::Brightness, Glyph::None };
#else
    BubbleLevelGauge steerGauge{ "STEER", nullptr, Metric::Steering, Glyph::SteeringWheel,
                                 -180, 180, 5 };
#endif
    PedalGauge pedalGauge;

public:
    DashView(Sprite *renderOn);

    // Draws over the previous frame, repainting only what changed.
    void render(dash_data_t *dash_data);

    // Call when something else has drawn on the sprite: the next render
    // repaints everything.
    void invalidate() { repaintAll = true; }

    void setOilP(OilPressureMode mode);

    void setInvertColor(bool invert);
};

#endif
