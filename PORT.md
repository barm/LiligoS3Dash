# S3Dash → LilyGO T-Display-S3 Long port

Status: code complete, host-verified. **Not yet compiled with ESP-IDF and
not yet flashed** — ESP-IDF is not installed on the machine this port was
written on, so the first `idf.py build` is still to come (see Build steps).
Baseline: upstream HPDE-Tools/S3Dash main @ 66a0631c73 (Brian's fork
barm/LiligoS3Dash is 0 ahead / 5 behind upstream; his changes were merged
upstream and he asked to discard the fork delta, so the port starts from
upstream). Nothing has been pushed anywhere.

Target: LilyGO T-Display-S3 Long — ESP32-S3R8, 16 MB flash, 8 MB PSRAM,
3.4" 180×640 AMOLED (AXS15231B, QSPI), used as a 640×180 landscape bar.
QSPI pins: BL=GPIO1, SCK=17, RST=16, CS=12, D0=13, D1=18, D2=21, D3=14.

## What changed, file by file

Removed (LovyanGFX is gone entirely):
- `.gitmodules` and the `components/LovyanGFX` submodule.
- All LGFX includes/defines, the `LGFX` device class, and the leftover
  ESP-IDF ST7789 parallel-bus example defines in `main/S3Dash.cpp`.

New files:
- `main/display.cpp` + the `Display` class in `main/lcd.h` — panel driver
  on Espressif's `espressif/esp_lcd_axs15231b` component (v2.1.x, via the
  new `main/idf_component.yml`; requires ESP-IDF ≥ 5.3). QSPI bus + panel
  IO from the component's own config macros, component default init
  sequence, `swap_xy` + `mirror` for landscape, backlight as LEDC PWM on
  GPIO1 (the LEDC setup that used to drive GPIO38, moved here).
- `main/gfx_canvas.h/.cpp` — a small RGB565 framebuffer canvas that
  implements exactly the LovyanGFX API slice the views used
  (fillScreen, fillRect incl. the current-color overload, setColor,
  setTextColor for both RGB565 and RGB888 callers, setFont, setTextSize,
  drawString / drawRightString / drawCenterString, progress bars,
  drawRightNumber) plus `flush()` replacing `pushSprite`. The framebuffer
  (640×180×2 = 225 KB) is allocated in PSRAM in `app_main`.
- `main/fonts_dejavu.h` — generated bitmap fonts (DejaVu18 ≈19 px cell,
  DejaVu12 ≈14 px cell, printable ASCII) produced by
  `tools/gen_fonts.py` from the system DejaVuSans.ttf. LovyanGFX's Font7
  is replaced by a procedural 7-segment renderer in `gfx_canvas.cpp`
  (base geometry 32 px advance / 48 px height at size 1.0, linear
  scaling, so the views' 2 / 0.55 / 0.5 sizes behave as before; digits,
  `-`, `.` and space are supported — all the views ever draw with it).
- `main/drive_sim.h` — the driving-simulation state machine (below).
- `main/Kconfig.projbuild` — data-source choice (below).
- `tools/gen_fonts.py`, `tools/host_check.cpp`, `tools/run_host_check.sh`.

Edited:
- `main/lcd.h` — now the board-config header: logical/native resolution,
  all pin assignments in one place (`PIN_LCD_*`, `PIN_BUTTON_OILP`=0,
  `PIN_BUTTON_MODE`=48, `PIN_TWAI_TX/RX`=43/44, `PIN_BUZZER`=-1), and the
  `Display` class declaration.
- `main/S3Dash.cpp` —
  - GPIO15 display-power-enable removed: on the Long, GPIO15 is the
    touch/PMU I2C SDA line. Panel power comes from the board's SY6970
    PMU (see Risks).
  - Buttons: GPIO0 (BOOT) still toggles the oil-pressure sensor, as
    before. The display-mode button moved GPIO14 → GPIO48: GPIO14 is
    QSPI D3 on the Long. Wire the external mode button to expansion
    header IO48 (change `PIN_BUTTON_MODE` in lcd.h if another pin is
    used).
  - CAN frame decode refactored out of the BLE callback into a shared
    `decode_can_frame(can_id, payload)` used by both BLE and TWAI.
  - Data source selected from Kconfig at build time (was a hard-coded
    enum).
  - `vTask_LCD` now calls `sprite.flush(&display)` (full-frame push)
    instead of LovyanGFX sprite plumbing.
  - One upstream bug fixed in passing: `restoreDisplayMode()` closed
    the NVS *value* instead of the handle.
- `main/views/DashMountedView.cpp` — 640×180 layout: oil pressure hero
  on the left (Font7 ×2, yellow alarm highlight behind it, same
  labels/logic), oil temp + coolant in the middle column, steering and
  the throttle/brake bar in the right column.
- `main/views/SteeringWheelMountedView.cpp` — geometry redone for
  640×180: wider pedal bars on the left, hero oil pressure, metric stack
  moved right, and the 6 shift lights now run down the right edge sized
  from `LCD_V_RES` (the old formula overflowed the 180 px height by a
  pixel with the new numbers; the gutter math was rewritten).
- `main/views/ConnectingView.cpp` — now clears the frame first (the old
  code relied on the sprite buffer already being blank); centering was
  already resolution-relative.
- `main/views/DisplayModeView.h` — unchanged (it's just the view
  interface; no geometry in it).
- `main/color.h` — added the `<cstdint>` include it previously got for
  free from LovyanGFX headers. (The host check caught this.)
- `main/CMakeLists.txt` — sources add `display.cpp` / `gfx_canvas.cpp`;
  REQUIRES drops LovyanGFX, adds `driver esp_lcd nvs_flash esp_timer`.
- `sdkconfig.defaults` — 16 MB flash, octal PSRAM on (framebuffer),
  and **console on USB CDC**: UART0 is GPIO43/44, which the breakout
  board owns (below). `ble.cpp`/`ble.h` and dash-data logic are
  otherwise untouched.

## Data sources (menuconfig → S3Dash → Dash data source)

- **BLE (default)** — stock behavior: BLE client of the CANMIM board,
  service 0x1FF8, characteristics 0x0001/0x0002, unchanged.
- **TWAI (wired CAN)** — new. ESP-IDF TWAI driver (legacy API),
  TX=GPIO43 / RX=GPIO44 (the Long's TX/RX JST-SH connector; TWAI routes
  through the GPIO matrix), bitrate from `S3DASH_TWAI_BITRATE_KBPS`
  (default 500, 125–1000). A receive task feeds standard data frames
  (DLC ≥ 6) into the same `decode_can_frame()` the BLE path uses, so
  IDs 0x40 / 0x138 / 0x139 / 0x345 / 0x662 decode identically.
- **MOCK (driving simulation)** — new behavior for the existing mock
  task. `DriveSim` (drive_sim.h) is a phase state machine ticking at
  100 ms: cold start at fast idle with coolant/oil temps climbing over
  minutes (ECT ≈196 °F, oil ≈201 °F after 10 simulated minutes), pull
  away, acceleration runs through the gears to the 7350 redline so
  `DashData::calcRpmLevel` sequences the shift lights, lift + brake
  spike (up to ~95%) + steering sweep (±300–720°) into corners,
  throttle blips on downshifts, cruise phases, an occasional full stop,
  then it loops with LCG-driven variation. Oil pressure tracks RPM
  (≈11 psi hot idle → ≈67 psi near redline, higher while the oil is
  cold). Nothing is static; `is_connected` is set so the dash renders
  immediately.

## Breakout board findings (from Brian's close-up photo)

The green breakout is **not** just a buzzer carrier. It contains:

1. An SOIC-8 CAN transceiver (SN65HVD230 class) with a VIO
   logic-voltage select jumper and a "CAN" solder jumper (likely the
   120 Ω termination). Its TX/RX pads are almost certainly CAN_TX /
   CAN_RX for the ESP32's built-in TWAI controller — i.e. this board
   gives the display a **wired** CAN feed, which is what the new TWAI
   data source is for.
2. An automotive buck power section: car 12 V in via the sealed
   connector, regulated 5 V / 3.3 V out (5V/3V select jumper) to power
   the display.
3. The magnetic buzzer, needing one drive GPIO.

**Open question for Brian (not resolved here):** stock S3Dash has no
TWAI support at all — data only ever arrived over BLE from CANMIM. So
either the unit in the car runs modified firmware that was never
published, or this breakout was built for a wired mode that was
planned but not finished. Worth confirming with zeroomega before
relying on the wired path.

Buzzer: **not driven by this port.** `PIN_BUZZER` in `main/lcd.h` is a
named config placeholder (-1 = unassigned) with a TODO, and the hook
point is marked in `tick_timer_cb()` in `main/S3Dash.cpp`: the flashing
low-oil-pressure alarm (RPM ≥ 3500 and oil pressure < 35 psi, the same
condition that flashes the yellow highlight in DashMountedView) is
where the buzzer should sound once Brian confirms which header IO the
buzzer line lands on.

## Build & flash

```
idf.py set-target esp32s3        # ESP-IDF >= 5.3
idf.py menuconfig                # optional: S3Dash → data source
                                 # (BLE default / TWAI / driving sim)
idf.py build
idf.py -p <port> flash monitor   # console is on USB CDC
```

For a first bench smoke test, selecting the MOCK source gives a fully
alive dash with no CAN hardware attached.

## Verification done

- `tools/run_host_check.sh` compiles the ESP-IDF-free code (canvas,
  generated fonts, all three views, drive sim) with desktop g++ and
  runs assertions — **all passed**: drawing stays inside guard-worded
  framebuffer bounds under abusive clipping/off-screen/negative-value
  inputs; Font7 metrics at sizes 2 / 0.55 / 0.5 match the expected
  advances; both views + alarm-highlight path + Connecting view render
  substantial pixels; shift lights add pixels in the SHIFT band only;
  a 10-minute sim run stays in range on every field, uses 5 gears,
  reaches 7347 RPM, brakes to 94%, steers to 709°, and warms coolant
  68 → 196 °F.
- The esp_lcd_axs15231b API was coded against the actual component
  source (registry v2.1.1), not from memory.
- **Not done:** a real `idf.py build` (no ESP-IDF on this machine) and
  any on-hardware test. `S3Dash.cpp` / `display.cpp` were reviewed but
  only the IDF-free files were compiler-checked.

## Open risks

1. **PMU rail (most likely first-flash blocker).** The Long's SY6970
   PMU may need its display rail configured before the panel lights —
   LilyGO's examples do this via XPowersLib over I2C (SDA=GPIO15,
   SCL=GPIO10, shared with touch). No register sequence was invented;
   there is a marked TODO at the top of `Display::init()`. Do **not**
   enable OTG boost: in the car the breakout feeds 5 V into that net.
2. **Panel init sequence.** The driver runs the esp_lcd_axs15231b
   component's *default* init commands, which are tuned for Espressif's
   reference panel, not necessarily LilyGO's 180×640 AMOLED. If colors
   or gamma look wrong, drop LilyGO's vendor init sequence (from their
   Arduino_GFX AXS15231B driver) into `axs15231b_vendor_config_t` in
   display.cpp — the hook is already there (`init_cmds = nullptr`).
3. **Orientation flags.** Landscape is `swap_xy(true)` +
   `mirror(true, false)`. If the image is upside down or mirrored on
   the real panel, flip those two booleans in display.cpp — they're
   commented as the only orientation knobs.
4. **AXS15231B refresh behavior.** The port pushes the full 225 KB frame
   every LCD task loop (~100 fps requested, QSPI at 40 MHz will cap it
   nearer ~20–30 fps). Some AXS15231B panels are unhappy with partial
   windows; full-frame pushes avoid that class of problem, at the cost
   of bus bandwidth. If tearing appears, the fix is a transfer-done
   semaphore (panel IO callback) instead of fire-and-forget draws.
5. **Font fidelity.** DejaVu cells are 19/14 px vs LovyanGFX's 18/12 —
   labels may sit a pixel or two differently than the old build. The
   7-segment renderer is a geometric approximation of Font7, not the
   same glyphs; digit proportions in the hero readouts will look
   slightly different.
6. **TWAI is bench-unproven.** The wired path compiles from the same
   decode logic as BLE, but transceiver VIO (3.3 V vs 5 V jumper),
   termination (the "CAN" jumper), and the actual bus bitrate on the
   car side are all unverified. First wired test should be on the
   bench with the fake peripheral below, not in the car.
7. **Mode button pin.** GPIO48 is a best-evidence pick from the
   expansion-header silkscreen; if that header IO isn't broken out the
   way the pin diagram suggests, it's a one-line change
   (`PIN_BUTTON_MODE`).

## Next step (approved, not built here)

A **fake CANMIM BLE peripheral** on a second ESP32: a GATT server
advertising service **0x1FF8** with notify characteristics **0x0001**
(CAN main) and **0x0002** (filter). Each notification is a 4-byte
little-endian CAN ID followed by the 8-byte payload, encoded exactly
as `decode_can_frame()` in `main/S3Dash.cpp` expects (0x40: RPM at
bits 16–29 + throttle byte 4; 0x138: steering; 0x139: brake; 0x345:
oil/coolant temps; 0x662: oil pressures). Scripting accel runs,
cornering and an oil-pressure alarm from the fake peripheral exercises
the BLE path end-to-end on the bench — and the same frame script can
later drive the TWAI path through a CAN transceiver.
