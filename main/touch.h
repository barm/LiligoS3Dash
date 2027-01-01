#ifndef S3DASH_TOUCH_H
#define S3DASH_TOUCH_H

// Touchscreen of the T-Display-S3 Long (built into the AXS15231B, on
// I2C). Only taps are used, not where they land. Does nothing on boards
// without a touchscreen.

// Start polling. Call after Display::init(), which resets the chip. A
// failure is logged and leaves the dash running without touch.
void touch_start();

// True once per tap anywhere on the screen.
bool touch_take_tap();

#endif
