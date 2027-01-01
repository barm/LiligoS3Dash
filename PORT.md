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

## Refactor pass (Dec 31, 2026, after the initial push)

A code-quality pass over the whole tree, requested by Brian ("find any
implicit state machines"). Ground rule: **no behavior changes** — same
BLE flow outcomes, same pixels, same sim profile, same decode results.
The host check passes with a sim summary identical to the pre-refactor
run (maxRpm 7347, maxBrake 94, maxSteer 709, 5 gears, ECT 196 °F,
oil 201 °F), and it now also asserts the two refactored tables below.

### Implicit state machines made explicit

1. **BLE link state (ble.cpp → new main/ble_state.h).** The GATT
   client flow was two independent booleans: `connect` (set on
   advertiser match, cleared on disconnect) and `get_server` (set on
   service match, cleared on disconnect), read in combination by four
   different event handlers. It is now `enum class BleLinkState`
   (kScanning / kConnecting / kDiscovering / kReady) with a single
   transition point, `ble_link_transition()` in ble_state.h — pure and
   ESP-IDF-free, so the host check asserts the full table (happy path,
   disconnect reset from every state, duplicate-match and
   out-of-order-event no-ops). ble.cpp feeds it events via a
   `link_event()` helper and never assigns the state directly.
   kConnecting/kDiscovering share the old flags' encoding; they are
   split only because CONNECT is a real step in the flow.
2. **Display mode (S3Dash.cpp).** `DisplayMode` and `OilPressureMode`
   are now `enum class` (they were unscoped enums whose values were
   stuffed into a struct and `reinterpret_cast` to/from the NVS u32 in
   four places). The packing itself — DisplayMode in the low 16 bits,
   OilPressureMode in the high 16 — is the on-flash format and is
   **unchanged**; it is now confined to three pure bit-operation
   helpers (`pack_display_mode` / `display_mode_of` /
   `oil_pressure_mode_of`, ISR-safe) plus `next_display_mode()` /
   `next_oil_pressure_mode()` replacing the ISR's increment-and-wrap
   arithmetic. Everything outside the NVS/atomic boundary works with
   the typed enums. `DataSource` became `enum class` too (and
   `TWAI_SRC` is now just `TWAI`).
3. **Oil-pressure alarm (S3Dash.cpp).** The condition buried in
   `tick_timer_cb` (RPM ≥ 3500 and selected sensor < 35 psi, toggle
   the flash) is now named constants `kOilAlarmMinRpm` /
   `kOilAlarmMinPressurePsi` and a single predicate,
   `oil_pressure_alarm_active(mode)`. The buzzer TODO still sits at
   exactly this hook point.
4. **RPM shift-light bands (dash_data.cpp, SteeringWheelMountedView).**
   `calcRpmLevel`'s if-ladder is now a threshold table
   (`kRpmLevelThresholds`, same eight values) with a loop; the host
   check asserts every band boundary. The wheel view's 27-line
   ShiftIndicator switch — the same ShiftRect calls repeated per
   level — is now a per-light color table plus two loops (progressive
   levels light the first N lights; SHIFT = all blue, OVERREV = all
   red). Pixel-identical.
5. **DriveSim (drive_sim.h) — checked, already explicit.** It already
   has an `enum class Phase` and a single `enter()` transition point;
   its remaining members are timers/counters, not side flags. No
   change.

### Other cleanups

- **ble.cpp:** the six near-identical CAN-filter writes after
  discovery are now a `kCanFilterWrites` byte table + one loop (same
  bytes, same order, same lengths — the table is commented as
  protocol-as-captured). `char_elem_result` / `descr_elem_result`
  were file-scope statics used inside single handler invocations;
  they are locals now. All commented-out debug blocks removed. The
  scan duration `30` (×3) is `SCAN_DURATION_SEC`. ble.h lost its
  duplicated includes.
- **S3Dash.cpp:** dead declaration of the never-defined
  `vTask_DataInput` removed, along with the unused
  `freertos/queue.h` / `freertos/semphr.h` includes. CAN IDs in
  `decode_can_frame` are named constants (`kCanIdRpmThrottle` …
  `kCanIdOilPressure`); the 0x345 handler computes both temperatures
  in locals instead of read-modify-writing the shared atomics;
  `notify_cb` reads the CAN ID with `memcpy` instead of an unaligned
  `*(uint32_t*)` dereference (same little-endian value). `while (3)`
  in vTask_LCD is `while (true)`. The shared NVS handle global is
  gone — each NVS function opens/closes its own handle.
- **dash_data.h:** the sharing pattern is now documented where the
  types live. (Note: this tree has no `dash_data_lock` — sharing is
  the all-atomic `dash_data_atomic_t` plus snapshot-via-
  `dash_data_copy()` in the LCD task; the refactor verified every
  access follows that pattern and documented it rather than adding a
  lock.) `bitsToUIntLe` takes a `const uint8_t*` now, which also
  removed the sign-compare warnings in its loop.
- **Views:** DashMountedView's `UseCase` is `enum class`; its pedal
  bar / alarm-highlight literals joined the existing UI_* defines.
  The pointless `volatile` on both views' `invertedColor` is gone —
  and in SteeringWheelMountedView the member was write-only dead
  state (never read), so it was removed and the interface setter is
  now a documented no-op. ConnectingView set the same text color
  twice (0xFFFF, then 0xFFFFFF → also 0xFFFF); the duplicate call is
  removed.
- **display.cpp:** `Display::setBrightness` now checks the LEDC
  return values and logs a warning instead of silently ignoring them.
- **Error paths (only):** `set_nvs_display_mode` /
  `restoreDisplayMode` no longer call NVS set/get on a handle whose
  `nvs_open` failed — they log and bail / fall back to defaults.
  Success paths are untouched.

### Deliberately NOT changed

- **The NVS packing format and the packed atomic mirror** — changing
  them would orphan modes persisted by the current build.
- **`is_connected` semantics (resolved Dec 31, 2026, Brian's call).**
  Originally nothing cleared it on BLE disconnect, so after a drop
  the dash kept rendering stale data. Brian chose to clear it: ble.cpp
  now takes a disconnect callback (`set_ble_disconnect_callback`),
  fired on ESP_GATTC_DISCONNECT_EVT, and S3Dash.cpp's
  `ble_disconnected_cb()` clears `is_connected` so the dash returns
  to the Connecting screen until `decode_can_frame` sets it again on
  the first frame of the new link.
- **The CAN filter byte layout** in ble.cpp (see the table comment)
  and the `param->cfg_mtu.conn_id` quirk in the DIS_SRVC_CMPL handler
  (works via union layout; touching it risks the one BLE path that is
  known to work against the real CANMIM).
- **Espressif sample structure** in ble.cpp (`esp_gattc_cb` profile
  loop, `gl_profile_tab`) — verbose but idiomatic and matches the
  upstream examples anyone debugging this will compare against.
- **A duplicated, mislabeled error log** in the REG_FOR_NOTIFY
  handler (it re-checks `ret_status` but logs "write_char_descr
  error") — left because it is upstream's text and harmless; noted
  here so it is a known wart, not a discovered one.

### Remaining recommendations

- Do the first `idf.py build` before anything else: S3Dash.cpp,
  ble.cpp and display.cpp are still only review-checked, not
  compiler-checked (unchanged from the port's original caveat), and
  this pass edited all three.
- Consider moving `decode_can_frame` + the CAN ID constants into
  dash_data.cpp/h so the TWAI/BLE producers and the host check can
  share them; decode is currently not host-testable because it lives
  in S3Dash.cpp behind ESP-IDF headers.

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
