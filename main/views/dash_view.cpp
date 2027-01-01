#include "dash_view.h"

#include "layout.h"

// Landscape layout, declared as flex containers (layout.h); the column
// widths per board are in display.h:
//   root row:  [ OILP hero | OILT/ECT column | STEER + pedals column ]
// Each cell renders one gauge (gauges.h); cells are separated by
// divider lines drawn in the flex gaps, not by boxes.

namespace {

constexpr uint16_t kDividerColor = Color::COLOR_GRAY_MID;

constexpr int kDividerWidth = 2;

// Dividers sit in the middle of the flex gaps and run edge to edge:
// verticals the full panel height, horizontals the full column width
// (extending into the gaps so they meet the verticals and the panel
// edges, forming one continuous grid).
void verticalDivider(Sprite *sprite, Rect left)
{
    sprite->fillRect(left.right() + (kDashColumnGap - kDividerWidth) / 2, 0,
                     kDividerWidth, LCD_V_RES, kDividerColor);
}

void horizontalDivider(Sprite *sprite, Rect above)
{
    const int reach = (kDashColumnGap - kDividerWidth) / 2;
    sprite->fillRect(above.x - reach, above.bottom() + (kDashRowGap - kDividerWidth) / 2,
                     above.w + 2 * reach, kDividerWidth, kDividerColor);
}

} // namespace

DashView::DashView(Sprite *renderOn)
{
    sprite = renderOn;
}

void DashView::render(dash_data_t *dash_data)
{
    // Root row: three columns across the panel.
    Rect cols[3];
    const FlexItem rootItems[3] = { {kDashHeroWidth, 0}, {kDashMiddleWidth, 0}, {0, 1} };
    flex_layout({0, 0, LCD_H_RES, LCD_V_RES}, FlexDir::Row, 2, kDashColumnGap, rootItems, 3, cols);

    // Middle and right columns: two equal cells each.
    Rect midCells[2], rightCells[2];
    const FlexItem stackItems[2] = { {0, 1}, {0, 1} };
    flex_layout(cols[1], FlexDir::Column, 0, kDashRowGap, stackItems, 2, midCells);
    flex_layout(cols[2], FlexDir::Column, 0, kDashRowGap, stackItems, 2, rightCells);

    const bool all = repaintAll;
    repaintAll = false;
    if (all) {
        sprite->fillScreen(0);
        verticalDivider(sprite, cols[0]);
        verticalDivider(sprite, cols[1]);
        horizontalDivider(sprite, midCells[0]);
        horizontalDivider(sprite, rightCells[0]);
    }

    // Gauges. The framebuffer keeps the last frame, and clearing and
    // drawing it is most of the cost of a frame, so only repaint the
    // cells that changed.
    const struct { Gauge &gauge; Rect cell; } cells[] = {
        { oilpGauge, cols[0] },
        { oiltGauge, midCells[0] },
        { ectGauge, midCells[1] },
        { steerGauge, rightCells[0] },
        { pedalGauge, rightCells[1] },
    };
    for (const auto &c : cells) {
        if (!c.gauge.update(*dash_data) && !all)
            continue;
        sprite->fillRect(c.cell.x, c.cell.y, c.cell.w, c.cell.h, 0);
        c.gauge.paint(sprite, c.cell);
    }
}

void DashView::setOilP(OilPressureMode mode) {
    oilpGauge.setOilMode(mode);
}

void DashView::setInvertColor(bool inverted) {
    oilpGauge.setHighlight(inverted);
}
