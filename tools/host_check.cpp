// Host-side sanity check for the T-Display-S3 Long port.
//
// Compiles the ESP-IDF-free parts of the firmware (framebuffer canvas,
// generated fonts, all three views, driving simulation) with a desktop
// g++ and exercises them: drawing must stay in bounds, text must land,
// and the driving sim must actually drive -- gears, corners, warm-up.
//
// Build & run: tools/run_host_check.sh

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

#include "gfx_canvas.h"
#include "ble_state.h"
#include "color.h"
#include "dash_data.h"
#include "drive_sim.h"
#include "lcd.h"
#include "sprite.h"
#include "views/ConnectingView.h"
#include "views/DashMountedView.h"
#include "views/SteeringWheelMountedView.h"

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static const int W = LCD_H_RES, H = LCD_V_RES;

static long countLit(const uint16_t *buf)
{
    long n = 0;
    for (int i = 0; i < W * H; i++)
        if (buf[i] != 0)
            n++;
    return n;
}

int main()
{
    // Framebuffer with guard words on both sides to catch stray writes.
    const uint32_t GUARD = 0xDEADBEEF;
    uint32_t *raw = (uint32_t *)malloc(64 + W * H * sizeof(uint16_t) + 64);
    uint16_t *fb = (uint16_t *)(raw + 16);
    for (int i = 0; i < 16; i++) {
        raw[i] = GUARD;
        raw[16 + W * H / 2 + i] = GUARD;
    }

    Sprite sprite;
    sprite.setBuffer(fb, W, H);

    // --- canvas basics ---
    sprite.fillScreen(0);
    CHECK(countLit(fb) == 0, "fillScreen(0) left pixels lit");
    sprite.fillRect(-50, -50, 200, 200, Color::COLOR_WHITE); // clipping
    sprite.fillRect(W - 10, H - 10, 500, 500, Color::COLOR_WHITE);
    sprite.fillRect(0, 0, 0, 0, Color::COLOR_WHITE);
    CHECK(countLit(fb) > 0, "fillRect drew nothing");

    // --- fonts ---
    sprite.setFont(&fonts::DejaVu18);
    sprite.setTextSize(1);
    int labelW = sprite.textWidth("OILP0 (PSI)");
    CHECK(labelW > 60 && labelW < 200, "DejaVu18 label width implausible: %d", labelW);
    sprite.setFont(&fonts::Font7);
    sprite.setTextSize(2);
    CHECK(sprite.textWidth("123") == 192, "Font7 x2 width for '123' = %d, want 192", sprite.textWidth("123"));
    sprite.setTextSize(0.55f);
    CHECK(sprite.textWidth("123") == 54, "Font7 x0.55 width for '123' = %d, want 54", sprite.textWidth("123"));
    sprite.setTextSize(0.5f);
    CHECK(sprite.textWidth("-450") == 64, "Font7 x0.5 width for '-450' = %d, want 64", sprite.textWidth("-450"));

    // --- text rendering incl. off-screen and negative values ---
    sprite.fillScreen(0);
    sprite.setFont(&fonts::DejaVu18);
    sprite.setTextColor(Color::COLOR_WHITE);
    sprite.drawString("OILT (F)", 258, 2);
    sprite.drawString("OFFSCREEN", -500, -500);
    sprite.setFont(&fonts::Font7);
    sprite.setTextSize(2);
    sprite.drawRightNumber(-450, 638, 23);
    sprite.drawRightNumber(7350, 248, 23);
    CHECK(countLit(fb) > 800, "text rendering lit too few pixels: %ld", countLit(fb));

    // --- views with plausible data ---
    dash_data_t data = { 6800, 62, 60, 221, 198, 85, 0, -320 };
    sprite.fillScreen(0);
    DashMountedView dash(&sprite);
    dash.setOilP(OilPressureMode::OILP_0);
    dash.setInvertColor(false);
    dash.render(&data);
    long dashPx = countLit(fb);
    CHECK(dashPx > 3000, "DashMountedView lit too few pixels: %ld", dashPx);

    dash.setInvertColor(true); // alarm highlight path
    dash.render(&data);
    CHECK(countLit(fb) > dashPx, "alarm render should light the highlight rect");

    sprite.fillScreen(0);
    SteeringWheelMountedView wheel(&sprite);
    wheel.render(&data);
    CHECK(countLit(fb) > 3000, "SteeringWheelMountedView lit too few pixels: %ld", countLit(fb));

    data.rpm = 7400; // SHIFT band
    sprite.fillScreen(0);
    wheel.render(&data);
    long shiftPx = countLit(fb);
    data.rpm = 2000; // no shift lights
    sprite.fillScreen(0);
    wheel.render(&data);
    CHECK(shiftPx > countLit(fb), "shift lights did not add pixels at high RPM");

    sprite.fillScreen(0);
    ConnectingView(&sprite).render();
    CHECK(countLit(fb) > 200, "ConnectingView lit too few pixels: %ld", countLit(fb));

    // guards intact after all drawing?
    for (int i = 0; i < 16; i++) {
        CHECK(raw[i] == GUARD, "guard word before framebuffer overwritten (i=%d)", i);
        CHECK(raw[16 + W * H / 2 + i] == GUARD, "guard word after framebuffer overwritten (i=%d)", i);
    }

    // --- driving simulation: 10 minutes at 100 ms ticks ---
    DriveSim sim(100);
    drive_sim_output_t out;
    int maxRpm = 0, maxBrake = 0, maxSteer = 0;
    int ectAt10s = 0, ectAt60s = 0;
    bool gearsSeen[7] = {};
    int throttleEpisodes = 0;
    bool prevHighThrottle = false;
    int oilpAtHighRpm = 0;
    for (int t = 0; t < 6000; t++) {
        sim.tick(100, &out);
        CHECK(out.rpm >= 800 && out.rpm <= 7600, "sim rpm out of range at t=%d: %d", t, out.rpm);
        CHECK(out.oil_pressure0 >= 5 && out.oil_pressure0 <= 80, "sim oilp out of range at t=%d: %d", t, out.oil_pressure0);
        CHECK(abs(out.steering) <= 900, "sim steering out of range at t=%d", t);
        if (failures > 20) { printf("too many failures, aborting sim loop\n"); break; }
        if (out.rpm > maxRpm) maxRpm = out.rpm;
        if (out.brake_per > maxBrake) maxBrake = out.brake_per;
        if (abs(out.steering) > maxSteer) maxSteer = abs(out.steering);
        if (sim.gear() >= 1 && sim.gear() <= 6) gearsSeen[sim.gear()] = true;
        bool high = out.throttle_per > 80;
        if (high && !prevHighThrottle) throttleEpisodes++;
        prevHighThrottle = high;
        if (out.rpm > 6000) oilpAtHighRpm = out.oil_pressure0;
        if (t == 100) ectAt10s = out.engine_coolant_temp;
        if (t == 600) ectAt60s = out.engine_coolant_temp;
    }
    int gearCount = 0;
    for (int g = 1; g <= 6; g++) gearCount += gearsSeen[g] ? 1 : 0;
    CHECK(maxRpm >= 7100, "sim never reached the shift-light band, max rpm %d", maxRpm);
    CHECK(maxBrake >= 60, "sim never braked hard, max brake %d", maxBrake);
    CHECK(maxSteer >= 280, "sim never cornered hard, max steering %d", maxSteer);
    CHECK(gearCount >= 4, "sim used only %d gears", gearCount);
    CHECK(throttleEpisodes >= 3, "sim had only %d full-throttle episodes", throttleEpisodes);
    CHECK(ectAt60s > ectAt10s, "coolant not warming: %dF @10s, %dF @60s", ectAt10s, ectAt60s);
    CHECK(out.engine_coolant_temp >= 180 && out.engine_coolant_temp <= 215,
          "coolant after 10 min = %dF", out.engine_coolant_temp);
    CHECK(out.oil_temp >= 175 && out.oil_temp <= 245, "oil temp after 10 min = %dF", out.oil_temp);
    CHECK(oilpAtHighRpm >= 48, "oil pressure at >6000 rpm = %d psi", oilpAtHighRpm);

    // --- RPM level band boundaries (calcRpmLevel threshold table) ---
    CHECK(DashData::calcRpmLevel(0) == DashData::NONE, "rpm 0 should be NONE");
    CHECK(DashData::calcRpmLevel(4699) == DashData::NONE, "rpm 4699 should be NONE");
    CHECK(DashData::calcRpmLevel(4700) == DashData::ONE, "rpm 4700 should be ONE");
    CHECK(DashData::calcRpmLevel(5099) == DashData::ONE, "rpm 5099 should be ONE");
    CHECK(DashData::calcRpmLevel(5100) == DashData::TWO, "rpm 5100 should be TWO");
    CHECK(DashData::calcRpmLevel(6299) == DashData::FOUR, "rpm 6299 should be FOUR");
    CHECK(DashData::calcRpmLevel(6300) == DashData::FIVE, "rpm 6300 should be FIVE");
    CHECK(DashData::calcRpmLevel(6799) == DashData::FIVE, "rpm 6799 should be FIVE");
    CHECK(DashData::calcRpmLevel(6800) == DashData::SIX, "rpm 6800 should be SIX");
    CHECK(DashData::calcRpmLevel(7199) == DashData::SIX, "rpm 7199 should be SIX");
    CHECK(DashData::calcRpmLevel(7200) == DashData::SHIFT, "rpm 7200 should be SHIFT");
    CHECK(DashData::calcRpmLevel(7524) == DashData::SHIFT, "rpm 7524 should be SHIFT");
    CHECK(DashData::calcRpmLevel(7525) == DashData::OVERREV, "rpm 7525 should be OVERREV");
    CHECK(DashData::calcRpmLevel(9999) == DashData::OVERREV, "rpm 9999 should be OVERREV");

    // --- BLE link state machine transition table (ble_state.h) ---
    {
        using S = BleLinkState;
        using E = BleLinkEvent;
        // Happy path: scan -> connect -> discover -> ready.
        S s = S::kScanning;
        s = ble_link_transition(s, E::kAdvertiserMatched);
        CHECK(s == S::kConnecting, "BLE: match should move scanning->connecting");
        s = ble_link_transition(s, E::kConnected);
        CHECK(s == S::kDiscovering, "BLE: connect should move connecting->discovering");
        s = ble_link_transition(s, E::kServiceFound);
        CHECK(s == S::kReady, "BLE: service found should move discovering->ready");
        // Disconnect resets to scanning from every state.
        CHECK(ble_link_transition(S::kReady, E::kDisconnected) == S::kScanning, "BLE: disconnect from ready");
        CHECK(ble_link_transition(S::kDiscovering, E::kDisconnected) == S::kScanning, "BLE: disconnect from discovering");
        CHECK(ble_link_transition(S::kConnecting, E::kDisconnected) == S::kScanning, "BLE: disconnect from connecting");
        CHECK(ble_link_transition(S::kScanning, E::kDisconnected) == S::kScanning, "BLE: disconnect from scanning");
        // A second advertiser match must not restart a connection in flight.
        CHECK(ble_link_transition(S::kConnecting, E::kAdvertiserMatched) == S::kConnecting, "BLE: duplicate match ignored");
        CHECK(ble_link_transition(S::kReady, E::kAdvertiserMatched) == S::kReady, "BLE: match while ready ignored");
        // Out-of-order events are no-ops.
        CHECK(ble_link_transition(S::kScanning, E::kServiceFound) == S::kScanning, "BLE: service found while scanning ignored");
        CHECK(ble_link_transition(S::kScanning, E::kConnected) == S::kScanning, "BLE: connected while scanning ignored");
    }

    // --- CAN frame decode: golden frames (dash_data.cpp) ---
    // Expectations are derived from the decode math itself; see PORT.md
    // for the two that look suspicious (brake scaling, oil truncation).
    {
        auto reset_share = []() {
            dash_data_share.rpm = -777;
            dash_data_share.oil_pressure0 = -777;
            dash_data_share.oil_pressure1 = -777;
            dash_data_share.oil_temp = -777;
            dash_data_share.engine_coolant_temp = -777;
            dash_data_share.throttle_per = -777;
            dash_data_share.brake_per = -777;
            dash_data_share.steering = -777;
            is_connected = false;
        };

        // 0x40: rpm = 14 bits at bit 16 -> 0x1964 = 6500; throttle byte 255 -> 100%.
        const uint8_t f_rpm[8] = {0x00, 0x00, 0x64, 0x19, 0xFF, 0x00, 0x00, 0x00};
        reset_share();
        decode_can_frame(kCanIdRpmThrottle, f_rpm);
        CHECK(dash_data_share.rpm == 6500, "0x40 rpm = %d, want 6500", (int)dash_data_share.rpm);
        CHECK(dash_data_share.throttle_per == 100, "0x40 throttle = %d, want 100", (int)dash_data_share.throttle_per);
        CHECK(is_connected, "decode should set is_connected");

        // 0x138: steering = int16 LE at byte 2, /10 -> 0xEE6C = -4500 -> -450.
        const uint8_t f_steer[8] = {0x00, 0x00, 0x6C, 0xEE, 0x00, 0x00, 0x00, 0x00};
        reset_share();
        decode_can_frame(kCanIdSteering, f_steer);
        CHECK(dash_data_share.steering == -450, "0x138 steering = %d, want -450", (int)dash_data_share.steering);

        // 0x139: brake = byte 5 * 128 / 100 -> 75 -> 96.
        const uint8_t f_brake[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 75, 0x00, 0x00};
        reset_share();
        decode_can_frame(kCanIdBrake, f_brake);
        CHECK(dash_data_share.brake_per == 96, "0x139 brake = %d, want 96", (int)dash_data_share.brake_per);

        // 0x345: temps are (byte - 40) C -> F. oil byte 140 -> 100C -> 212F;
        // coolant byte 130 -> 90C -> 194F.
        const uint8_t f_temps[8] = {0x00, 0x00, 0x00, 140, 130, 0x00, 0x00, 0x00};
        reset_share();
        decode_can_frame(kCanIdTemps, f_temps);
        CHECK(dash_data_share.oil_temp == 212, "0x345 oil temp = %d, want 212", (int)dash_data_share.oil_temp);
        CHECK(dash_data_share.engine_coolant_temp == 194, "0x345 coolant = %d, want 194", (int)dash_data_share.engine_coolant_temp);

        // 0x662: oil pressures are 16-bit LE / 10. 619 -> 61 (truncated),
        // 600 -> 60.
        const uint8_t f_oilp[8] = {0x6B, 0x02, 0x58, 0x02, 0x00, 0x00, 0x00, 0x00};
        reset_share();
        decode_can_frame(kCanIdOilPressure, f_oilp);
        CHECK(dash_data_share.oil_pressure0 == 61, "0x662 oilp0 = %d, want 61", (int)dash_data_share.oil_pressure0);
        CHECK(dash_data_share.oil_pressure1 == 60, "0x662 oilp1 = %d, want 60", (int)dash_data_share.oil_pressure1);

        // Unknown ID: no field touched, but the link flag still sets
        // (current decode behavior, pinned deliberately).
        reset_share();
        decode_can_frame(0x999, f_rpm);
        CHECK(dash_data_share.rpm == -777, "unknown ID should not decode, rpm = %d", (int)dash_data_share.rpm);
        CHECK(is_connected, "unknown ID still marks the link connected (pinned behavior)");
    }

    // --- freshness watchdog (DashData::frame_fresh / data_fresh) ---
    {
        using DashData::frame_fresh;
        CHECK(frame_fresh(1000, 1000, 2000), "watchdog: same instant is fresh");
        CHECK(frame_fresh(1000, 3000, 2000), "watchdog: exactly at timeout is fresh");
        CHECK(!frame_fresh(1000, 3001, 2000), "watchdog: past timeout is stale");
        CHECK(frame_fresh(0xFFFFFFF0u, 20u, 2000), "watchdog: wraparound stays fresh");
        CHECK(!frame_fresh(0xFFFFFFF0u, 5000u, 2000), "watchdog: wraparound still detects stale");

        DashData::set_host_time_ms(10000);
        DashData::note_frame_received();
        CHECK(DashData::data_fresh(2000), "watchdog: fresh right after a frame");
        DashData::set_host_time_ms(12000);
        CHECK(DashData::data_fresh(2000), "watchdog: fresh at the timeout boundary");
        DashData::set_host_time_ms(12001);
        CHECK(!DashData::data_fresh(2000), "watchdog: stale after the timeout");
    }

    free(raw);
    if (failures == 0)
        printf("HOST CHECK: all passed (maxRpm=%d maxBrake=%d maxSteer=%d gears=%d thrEpisodes=%d ect=%dF oil=%dF)\n",
               maxRpm, maxBrake, maxSteer, gearCount, throttleEpisodes,
               out.engine_coolant_temp, out.oil_temp);
    else
        printf("HOST CHECK: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
