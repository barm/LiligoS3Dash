#include "DashMountedView.h"

// Layout for the 640x180 landscape bar (T-Display-S3 Long):
//   left column   : OILP hero value (Font7 x2), alarm highlight behind it
//   middle column : OILT (row 1), ECT (row 2)
//   right column  : STEER (row 1), throttle/brake bar below
#define UI_COLUMN_BEGIN_1 2
#define UI_COLUMN_1_RIGHT 248
#define UI_COLUMN_BEGIN_2 258
#define UI_COLUMN_2_RIGHT 430
#define UI_COLUMN_BEGIN_3 440
#define UI_COLUMN_3_RIGHT (LCD_H_RES - UI_SAFE_ZONE_MARGIN)
#define UI_LABEL_HEIGHT 21
#define UI_ROW_HEIGHT 58
#define UI_ROW_BEGIN_1 (UI_SAFE_ZONE_MARGIN)
#define UI_ROW_BEGIN_2 (UI_SAFE_ZONE_MARGIN + UI_ROW_HEIGHT)
#define UI_ROW_BEGIN_3 (UI_SAFE_ZONE_MARGIN + UI_ROW_HEIGHT * 2)
#define UI_ALARM_HIGHLIGHT_HEIGHT 98
#define UI_PEDAL_LABEL_Y 92
#define UI_PEDAL_BAR_Y 120
#define UI_PEDAL_BAR_HEIGHT 32

DashMountedView::DashMountedView(Sprite *renderOn)
{
    sprite = renderOn;
}

void DashMountedView::setupText(UseCase useCase)
{
    switch (useCase) {
    case UseCase::LABEL:
        sprite->setTextColor(Color::COLOR_GRAY_LIGHT);
        sprite->setFont(&fonts::DejaVu18);
        sprite->setTextSize(1);
        break;
    case UseCase::VALUE_LARGE:
        sprite->setTextColor(Color::COLOR_WHITE);
        sprite->setFont(&fonts::Font7);
        sprite->setTextSize(2);
        break;
    case UseCase::VALUE_SMALL:
        sprite->setTextColor(Color::COLOR_WHITE);
        sprite->setFont(&fonts::Font7);
        sprite->setTextSize(.55);
        break;
    case UseCase::VALUE_LARGE_ALARM:
        sprite->setTextColor(Color::COLOR_RED);
        sprite->setFont(&fonts::Font7);
        sprite->setTextSize(2);
        break;
    }
}

void DashMountedView::render(dash_data_t *dash_data)
{
    sprite->fillScreen(0);
    sprite->setColor(Color::COLOR_WHITE);

    // OilP (left, hero)
    setupText(UseCase::LABEL);
    if (oilPMode == OilPressureMode::OILP_0)
        sprite->drawString("OILP0 (PSI)", UI_COLUMN_BEGIN_1, UI_ROW_BEGIN_1);
    else
        sprite->drawString("OILP1 (PSI)", UI_COLUMN_BEGIN_1, UI_ROW_BEGIN_1);

    if (invertedColor) {
        setupText(UseCase::VALUE_LARGE_ALARM);
        sprite->setColor(Color::COLOR_YELLOW);
        sprite->fillRect(UI_SAFE_ZONE_MARGIN, UI_ROW_BEGIN_1 + UI_LABEL_HEIGHT,
                         UI_COLUMN_1_RIGHT - UI_COLUMN_BEGIN_1, UI_ALARM_HIGHLIGHT_HEIGHT);
    }
    else {
        setupText(UseCase::VALUE_LARGE);
    }
    if (oilPMode == OilPressureMode::OILP_0)
        sprite->drawRightNumber(dash_data->oil_pressure0, UI_COLUMN_1_RIGHT, UI_ROW_BEGIN_1 + UI_LABEL_HEIGHT);
    else
        sprite->drawRightNumber(dash_data->oil_pressure1, UI_COLUMN_1_RIGHT, UI_ROW_BEGIN_1 + UI_LABEL_HEIGHT);

    // OilT (middle, row 1)
    setupText(UseCase::LABEL);
    sprite->drawString("OILT (F)", UI_COLUMN_BEGIN_2, UI_ROW_BEGIN_1);

    setupText(UseCase::VALUE_SMALL);
    sprite->drawRightNumber(dash_data->oil_temp, UI_COLUMN_2_RIGHT, UI_ROW_BEGIN_1 + UI_LABEL_HEIGHT);

    // ECT (middle, row 2)
    setupText(UseCase::LABEL);
    sprite->drawString("ECT (F)", UI_COLUMN_BEGIN_2, UI_ROW_BEGIN_2);

    setupText(UseCase::VALUE_SMALL);
    sprite->drawRightNumber(dash_data->engine_coolant_temp, UI_COLUMN_2_RIGHT, UI_ROW_BEGIN_2 + UI_LABEL_HEIGHT);

    // Steer (right, row 1)
    setupText(UseCase::LABEL);
    sprite->drawString("STEER", UI_COLUMN_BEGIN_3, UI_ROW_BEGIN_1);

    setupText(UseCase::VALUE_SMALL);
    sprite->drawRightNumber(dash_data->steering, UI_COLUMN_3_RIGHT, UI_ROW_BEGIN_1 + UI_LABEL_HEIGHT);

    // PPS / Brake (right, below steer)
    setupText(UseCase::LABEL);
    sprite->drawString("THROTTLE /", UI_COLUMN_BEGIN_3, UI_PEDAL_LABEL_Y);
    sprite->setTextColor(Color::COLOR_RED);
    sprite->drawString("BRAKE", UI_COLUMN_BEGIN_3 + 120, UI_PEDAL_LABEL_Y);

    sprite->fillRect(UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_Y, UI_COLUMN_3_RIGHT - UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_HEIGHT, Color::COLOR_GRAY_DARK);
    sprite->progressBarFromLeft(UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_Y, UI_COLUMN_3_RIGHT - UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_HEIGHT, (double) dash_data->throttle_per / 100, Color::COLOR_WHITE);
    sprite->progressBarFromLeft(UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_Y, UI_COLUMN_3_RIGHT - UI_COLUMN_BEGIN_3, UI_PEDAL_BAR_HEIGHT, (double) dash_data->brake_per / 100, Color::COLOR_RED);
}

void DashMountedView::setOilP(OilPressureMode mode) {
    this->oilPMode = mode;
}

void DashMountedView::setInvertColor(bool inverted) {
    this->invertedColor = inverted;
}
