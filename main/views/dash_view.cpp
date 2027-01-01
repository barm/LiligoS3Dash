#include "dash_view.h"

#include "layout.h"

// Layout for the 640x180 landscape bar (T-Display-S3 Long), declared
// as flex containers (layout.h):
//   root row:  [ OILP hero | OILT/ECT column | STEER + pedals column ]
// Each cell renders one gauge (gauges.h); cells are separated by
// divider lines drawn in the flex gaps, not by boxes.

namespace {

constexpr uint16_t kDividerColor = Color::COLOR_GRAY_MID;

// Dividers run edge to edge: verticals the full panel height,
// horizontals the full column width (extending into the flex gaps
// so they meet the verticals and the panel edges, forming one
// continuous grid).
void verticalDivider(Sprite *sprite, int x)
{
    sprite->fillRect(x, 0, 2, LCD_V_RES, kDividerColor);
}

void horizontalDivider(Sprite *sprite, Rect col, int y)
{
    sprite->fillRect(col.x - 4, y, col.w + 8, 2, kDividerColor);
}

} // namespace

DashView::DashView(Sprite *renderOn)
{
    sprite = renderOn;
}

void DashView::render(dash_data_t *dash_data)
{
    sprite->fillScreen(0);

    // Root row: three columns across the panel.
    Rect cols[3];
    const FlexItem rootItems[3] = { {250, 0}, {176, 0}, {0, 1} };
    flex_layout({0, 0, LCD_H_RES, LCD_V_RES}, FlexDir::Row, 2, 6, rootItems, 3, cols);

    // Middle and right columns: two equal cells each.
    Rect midCells[2], rightCells[2];
    const FlexItem stackItems[2] = { {0, 1}, {0, 1} };
    flex_layout(cols[1], FlexDir::Column, 0, 6, stackItems, 2, midCells);
    flex_layout(cols[2], FlexDir::Column, 0, 6, stackItems, 2, rightCells);

    // Dividers in the flex gaps between cells.
    verticalDivider(sprite, cols[0].right() + 2);
    verticalDivider(sprite, cols[1].right() + 2);
    horizontalDivider(sprite, cols[1], midCells[0].bottom() + 2);
    horizontalDivider(sprite, cols[2], rightCells[0].bottom() + 2);

    // Gauges.
    dash_data_t &d = *dash_data;
    oilpGauge.draw(sprite, cols[0], d);
    oiltGauge.draw(sprite, midCells[0], d);
    ectGauge.draw(sprite, midCells[1], d);
    steerGauge.draw(sprite, rightCells[0], d);
    pedalGauge.draw(sprite, rightCells[1], d);
}

void DashView::setOilP(OilPressureMode mode) {
    oilpGauge.setOilMode(mode);
}

void DashView::setInvertColor(bool inverted) {
    oilpGauge.setHighlight(inverted);
}
