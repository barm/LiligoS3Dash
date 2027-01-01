#ifndef S3DASH_INPUT_H
#define S3DASH_INPUT_H

// Button input, display-mode state and the 100 ms tick timer.
//
// The button and, on the Long, the touchscreen switch the oil-pressure
// sensor and the day/night brightness (board.h says which does what).
// The display mode is fixed: the dash view is the only view. The LCD
// task polls the inputs once per frame and writes a changed sensor
// selection to NVS with persist_display_mode_if_changed().
// The tick timer drives the low-oil-pressure alarm flash
// (invert_color, consumed by DashView via the LCD task).
//
// The display mode is persisted in NVS as one u32: the DisplayMode in
// the low 16 bits, the OilPressureMode in the high 16 bits. That
// packing is the on-flash format written by earlier firmware -- do not
// change it. It exists only at the NVS/atomic boundary; everywhere
// else works with the typed enums through the helpers below.

#include <atomic>
#include <cstdint>

#include "views/dash_view.h" // DisplayMode, OilPressureMode

extern std::atomic<uint32_t> atomic_display_mode;
extern std::atomic<bool> invert_color;

constexpr uint32_t pack_display_mode(DisplayMode mode, OilPressureMode oilp)
{
    return static_cast<uint32_t>(static_cast<uint16_t>(mode)) |
           (static_cast<uint32_t>(static_cast<uint16_t>(oilp)) << 16);
}

constexpr DisplayMode display_mode_of(uint32_t raw)
{
    return static_cast<DisplayMode>(static_cast<uint16_t>(raw & 0xFFFF));
}

constexpr OilPressureMode oil_pressure_mode_of(uint32_t raw)
{
    return static_cast<OilPressureMode>(static_cast<uint16_t>((raw >> 16) & 0xFFFF));
}

// The oil-pressure button cycles between the two sensors.
constexpr OilPressureMode next_oil_pressure_mode(OilPressureMode mode)
{
    return mode == OilPressureMode::OILP_1 ? OilPressureMode::OILP_0 : OilPressureMode::OILP_1;
}

// Configure the button GPIO. Init path: failures abort via
// ESP_ERROR_CHECK.
void configure_button_inputs();

// Poll the button and touchscreen; call once per frame from the LCD
// task. Handles the oil-pressure sensor itself and returns true when
// the brightness should switch.
bool poll_inputs(uint32_t now_ms);

// Load the persisted mode from NVS into atomic_display_mode,
// persisting the default on first boot or on out-of-range data.
void restore_display_mode();

// If a button press flagged a mode change, persist the current mode
// to NVS. Runtime path: failures are logged, never fatal. Safe to call
// every frame; it is a no-op when nothing changed.
void persist_display_mode_if_changed();

// Start the periodic 100 ms tick timer (alarm flash). Init path:
// failures abort via ESP_ERROR_CHECK.
void start_tick_timer();

#endif
