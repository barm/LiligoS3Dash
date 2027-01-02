// Host-side sanity check for the T-Display-S3 Long port.
//
// Compiles the ESP-IDF-free parts of the firmware (framebuffer canvas,
// generated fonts, both views, driving simulation) with a desktop
// g++ and exercises them: drawing must stay in bounds, text must land,
// and the driving sim must actually drive -- gears, corners, warm-up.
//
// Build & run: tools/run_host_check.sh

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

#include "can_encode.h"
#include "press.h"
#include "sprite.h"
#include "layout.h"
#include "gauges.h"
#include "ble_state.h"
#include "color.h"
#include "dash_data.h"
#include "dimmer.h"
#include "display.h"
#include "drive_sim.h"
#include "views/connecting_view.h"
#include "views/dash_view.h"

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
    sprite.setFont(&fonts::Roboto18);
    sprite.setTextSize(1);
    int labelW = sprite.textWidth("OILP0 (PSI)");
    CHECK(labelW > 60 && labelW < 200, "Roboto18 label width implausible: %d", labelW);
    sprite.setFont(&fonts::RobotoBold48);
    sprite.setTextSize(2);
    CHECK(sprite.textWidth("123") == 138, "RobotoBold48 x2 width for '123' = %d, want 138", sprite.textWidth("123"));
    sprite.setTextSize(0.55f);
    CHECK(sprite.textWidth("123") == 39, "RobotoBold48 x0.55 width for '123' = %d, want 39", sprite.textWidth("123"));
    sprite.setTextSize(0.5f);
    CHECK(sprite.textWidth("-450") == 44, "RobotoBold48 x0.5 width for '-450' = %d, want 44", sprite.textWidth("-450"));
    sprite.setFont(&fonts::RobotoBoldValues);
    sprite.setTextSize(1);
    CHECK(sprite.textWidth("74") == 212, "RobotoBoldValues width for '74' = %d, want 212", sprite.textWidth("74"));
    CHECK(sprite.textWidth("100") == 318, "RobotoBoldValues width for '100' = %d, want 318", sprite.textWidth("100"));

    // --- flex layout ---
    {
        Rect out[3];
        const FlexItem rootItems[3] = { {250, 0}, {176, 0}, {0, 1} };
        flex_layout({0, 0, 640, 180}, FlexDir::Row, 2, 6, rootItems, 3, out);
        CHECK(out[0].x == 2 && out[0].w == 250 && out[0].h == 176,
              "flex root col0 = {%d,%d,%d,%d}", out[0].x, out[0].y, out[0].w, out[0].h);
        CHECK(out[1].x == 258 && out[1].w == 176,
              "flex root col1 = {%d,%d}", out[1].x, out[1].w);
        CHECK(out[2].x == 440 && out[2].w == 198,
              "flex root col2 = {%d,%d}", out[2].x, out[2].w);
        Rect cells[2];
        const FlexItem growItems[2] = { {0, 1}, {0, 1} };
        flex_layout({0, 0, 100, 176}, FlexDir::Column, 0, 6, growItems, 2, cells);
        CHECK(cells[0].h == 85 && cells[1].y == 91 && cells[1].h == 85,
              "flex grow split = {%d, %d@%d}", cells[0].h, cells[1].h, cells[1].y);
    }

    // --- text rendering incl. off-screen and negative values ---
    sprite.fillScreen(0);
    sprite.setFont(&fonts::Roboto18);
    sprite.setTextColor(Color::COLOR_WHITE);
    sprite.drawString("OILT (F)", 258, 2);
    sprite.drawString("OFFSCREEN", -500, -500);
    sprite.setFont(&fonts::RobotoBold48);
    sprite.setTextSize(2);
    sprite.drawRightString("-450", 638, 23);
    sprite.drawRightString("7350", 248, 23);
    CHECK(countLit(fb) > 800, "text rendering lit too few pixels: %ld", countLit(fb));

    // --- views with plausible data ---
    dash_data_t data = { 6800, 62, 60, 221, 198, 85, 0, -320 };
    sprite.fillScreen(0);
    DashView dash(&sprite);
    dash.setOilP(OilPressureMode::OILP_0);
    dash.setInvertColor(false);
    dash.render(&data);
    long dashPx = countLit(fb);
    CHECK(dashPx > 3000, "DashView lit too few pixels: %ld", dashPx);

    // Repainting only what changed must give the same picture as
    // repainting everything, through a whole drive at 60 updates a
    // second, with the alarm flashing and the sensor being switched.
    {
        uint16_t *fb2 = (uint16_t *)calloc(W * H, sizeof(uint16_t));
        Sprite sprite2;
        sprite2.setBuffer(fb2, W, H);
        DashView partial(&sprite), full(&sprite2);
        DriveSim drive(100);
        drive_sim_output_t o;
        int differing = 0;
        for (int i = 0; i < 9000; i++) { // 150 s
            drive.tick(i % 3 == 2 ? 16 : 17, &o);
            dash_data_t d = { o.rpm, o.oil_pressure0, o.oil_pressure1, o.oil_temp,
                              o.engine_coolant_temp, o.throttle_per, o.brake_per, o.steering };
            for (DashView *v : { &partial, &full }) {
                v->setOilP(i / 700 % 2 ? OilPressureMode::OILP_1 : OilPressureMode::OILP_0);
                v->setInvertColor(i % 900 > 800 && i / 6 % 2);
            }
            full.invalidate();
            partial.render(&d);
            full.render(&d);
            if (memcmp(fb, fb2, W * H * sizeof(uint16_t)) != 0)
                differing++;
        }
        CHECK(differing == 0, "partial repaint differs from full repaint in %d frames", differing);
        free(fb2);
    }

    sprite.fillScreen(0);
    dash.invalidate();
    dash.setInvertColor(true); // alarm highlight path
    dash.render(&data);
    CHECK(countLit(fb) > dashPx, "alarm render should light the highlight rect");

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

    // --- gauges: metric extraction, glyphs, rendering ---
    {
        dash_data_t d{};
        d.oil_pressure0 = 74; d.oil_pressure1 = 61; d.oil_temp = 201;
        d.engine_coolant_temp = 196; d.steering = -450;
        d.throttle_per = 80; d.brake_per = 25;
        CHECK(metric_value(Metric::OilPressure, d, OilPressureMode::OILP_0) == 74, "metric oilp0");
        CHECK(metric_value(Metric::OilPressure, d, OilPressureMode::OILP_1) == 61, "metric oilp1");
        CHECK(metric_value(Metric::OilTemp, d, OilPressureMode::OILP_0) == 201, "metric oilt");
        CHECK(metric_value(Metric::CoolantTemp, d, OilPressureMode::OILP_0) == 196, "metric ect");
        CHECK(metric_value(Metric::Steering, d, OilPressureMode::OILP_0) == -450, "metric steer");
        CHECK(metric_value(Metric::Throttle, d, OilPressureMode::OILP_0) == 80, "metric throttle");
        CHECK(metric_value(Metric::Brake, d, OilPressureMode::OILP_0) == 25, "metric brake");

        const Glyph glyphs[] = { Glyph::OilCan, Glyph::OilTemp, Glyph::Coolant,
                                 Glyph::SteeringWheel, Glyph::Pedals };
        for (Glyph g : glyphs) {
            sprite.fillScreen(0);
            draw_glyph(&sprite, g, 10, 10, 19, Color::COLOR_WHITE);
            int n = 0;
            for (int i = 0; i < LCD_H_RES * LCD_V_RES; i++)
                if (fb[i]) n++;
            CHECK(n > 15, "glyph %d drew only %d px", (int)g, n);
        }

        sprite.fillScreen(0);
        NumericGauge gauge("TEST ", "F", Metric::OilTemp, Glyph::OilTemp);
        gauge.draw(&sprite, {0, 0, 250, 176}, d);
        int n = 0;
        for (int i = 0; i < LCD_H_RES * LCD_V_RES; i++)
            if (fb[i]) n++;
        CHECK(n > 1000, "NumericGauge drew only %d px", n);

        sprite.fillScreen(0);
        PedalGauge pedals;
        pedals.draw(&sprite, {0, 0, 250, 85}, d);
        n = 0;
        for (int i = 0; i < LCD_H_RES * LCD_V_RES; i++)
            if (fb[i]) n++;
        CHECK(n > 500, "PedalGauge drew only %d px", n);

        // Thresholds: high-bad and low-bad, boundaries inclusive.
        const Thresholds temp{ true, true, 250, 270 };
        CHECK(threshold_state(temp, 249) == GaugeState::Normal, "thresh temp 249");
        CHECK(threshold_state(temp, 250) == GaugeState::Warn, "thresh temp 250");
        CHECK(threshold_state(temp, 270) == GaugeState::Error, "thresh temp 270");
        const Thresholds press{ true, false, 12, 7 };
        CHECK(threshold_state(press, 74) == GaugeState::Normal, "thresh press 74");
        CHECK(threshold_state(press, 12) == GaugeState::Warn, "thresh press 12");
        CHECK(threshold_state(press, 7) == GaugeState::Error, "thresh press 7");
        CHECK(threshold_state(Thresholds{}, 9999) == GaugeState::Normal, "thresh disabled");

        // Moving average: window fills gradually, then slides.
        MovingAverage ma(3);
        CHECK(ma.push(10) == 10, "ma push 10 -> %d", 10);
        CHECK(ma.push(20) == 15, "ma mean(10,20)");
        CHECK(ma.push(30) == 20, "ma mean(10,20,30)");
        CHECK(ma.push(40) == 30, "ma mean(20,30,40)");
        ma.reset();
        CHECK(ma.push(50) == 50 && ma.push(70) == 60, "ma reset forgets old samples");
        {
            NumericGauge oil("OILP", "PSI", Metric::OilPressure, Glyph::None, {}, kOilSmoothFrames);
            dash_data_t o{};
            o.oil_pressure0 = 40;
            o.oil_pressure1 = 80;
            for (int i = 0; i < kOilSmoothFrames; i++)
                oil.update(o);
            CHECK(oil.shown() == 40, "oil pressure: steady value shown as is");
            o.oil_pressure0 = 64;
            oil.update(o);
            CHECK(oil.shown() > 40 && oil.shown() < 46, "oil pressure: a jump is smoothed, %d", oil.shown());
            for (int i = 1; i < kOilSmoothFrames; i++)
                oil.update(o);
            CHECK(oil.shown() == 64, "oil pressure: settled after the window, %d", oil.shown());
            oil.setOilMode(OilPressureMode::OILP_1);
            oil.update(o);
            CHECK(oil.shown() == 80, "oil pressure: switching sensor does not blend, %d", oil.shown());
        }
        MovingAverage pass(1);
        CHECK(pass.push(7) == 7 && pass.push(-3) == -3, "ma window 1 passthrough");

        // Dot geometry: center at 0, ends at the limits, outside beyond.
        CHECK(dot_center_x(0, 100, 10, -180, 180, 0) == 50, "dot center");
        CHECK(dot_center_x(0, 100, 10, -180, 180, -180) == 5, "dot min");
        CHECK(dot_center_x(0, 100, 10, -180, 180, 180) == 95, "dot max");
        CHECK(dot_center_x(0, 100, 10, -180, 180, 300) > 105, "dot leaves the track");

        // Three digits fill their cell: kDashPad clear on both sides,
        // and above and below unless the width is what limits it.
        auto checkFill = [&](const char *name, int w, int h) {
            int l = w, r = -1, t = h, b = -1;
            for (int digit = 1; digit <= 9; digit++) { // each has its own shape
                dash_data_t wide{};
                wide.oil_temp = digit * 111;
                sprite.fillScreen(0);
                NumericGauge g("", nullptr, Metric::OilTemp, Glyph::None);
                g.draw(&sprite, {0, 0, w, h}, wide);
                for (int yy = 0; yy < LCD_V_RES; yy++)
                    for (int xx = 0; xx < LCD_H_RES; xx++)
                        if (fb[yy * LCD_H_RES + xx]) {
                            l = std::min(l, xx); r = std::max(r, xx);
                            t = std::min(t, yy); b = std::max(b, yy);
                        }
            }
            const int left = l, right = w - 1 - r, bottom = h - 1 - b;
            const int top = t - kDashPad - kDashLabelSize; // gap under the label
            printf("%s: clear left %d right %d top %d bottom %d\n", name, left, right, top, bottom);
            CHECK(left >= kDashPad - 1 && right >= kDashPad - 1 && top >= kDashPad - 1 && bottom >= kDashPad - 1,
                  "%s: number too close to an edge", name);
            CHECK(right <= kDashPad + 1, "%s: right padding %d", name, right);
            CHECK(abs(top - bottom) <= 2, "%s: not centered, %d above %d below", name, top, bottom);
            CHECK(left <= kDashPad + 3 || bottom <= kDashPad + 1, "%s: number could be larger", name);
        };
        checkFill("oil pressure", kDashHeroWidth, LCD_V_RES);
        checkFill("temperature", kDashMiddleWidth, (LCD_V_RES - kDashDivider) / 2);

        // Bubble gauge renders, and the bubble follows the value:
        // white pixels in the vial row band, left half vs right half.
        auto vialWhite = [&](int steer) {
            dash_data_t sd{};
            sd.steering = steer;
            sprite.fillScreen(0);
            BubbleLevelGauge bg("STEER", nullptr, Metric::Steering, Glyph::SteeringWheel,
                                -180, 180, 1);
            bg.draw(&sprite, {0, 0, 200, 85}, sd);
            int left = 0, right = 0;
            for (int yy = 60; yy < 85; yy++)
                for (int xx = 0; xx < 200; xx++)
                    if (fb[yy * LCD_H_RES + xx] == Color::COLOR_WHITE) {
                        if (xx < 100) left++; else right++;
                    }
            return std::pair<int, int>(left, right);
        };
        auto atMin = vialWhite(-150), atMax = vialWhite(150), beyond = vialWhite(500);
        CHECK(atMin.first > atMin.second, "dot at -150: left %d right %d", atMin.first, atMin.second);
        CHECK(atMax.second > atMax.first, "dot at +150: left %d right %d", atMax.first, atMax.second);
        CHECK(beyond.first + beyond.second == 0, "dot past the end still shows %d px", beyond.first + beyond.second);

        // No size hangs the number fitting, however little room there is.
        for (int w = 0; w <= 220; w += 4)
            for (int h = 0; h <= 120; h += 8) {
                dash_data_t sd{};
                sd.steering = -888;
                BubbleLevelGauge bg("STEER", nullptr, Metric::Steering, Glyph::SteeringWheel, -180, 180, 1);
                NumericGauge ng("ECT ", "F", Metric::CoolantTemp, Glyph::Coolant);
                bg.draw(&sprite, {0, 0, w, h}, sd);
                ng.draw(&sprite, {0, 0, w, h}, sd);
            }

        // Round corners: empty at the very corner, and the four match.
        {
            dash_data_t pd{};
            pd.throttle_per = 100;
            sprite.fillScreen(0);
            PedalGauge pg;
            pg.draw(&sprite, {0, 0, 200, 85}, pd);
            const int x0 = kDashPad, x1 = 200 - kDashPad - 1, y0 = 2 * kDashPad + kDashLabelSize, y1 = 85 - kDashPad - 1;
            auto px = [&](int x, int y) { return fb[y * LCD_H_RES + x]; };
            CHECK(px(x0, y0) == 0 && px((x0 + x1) / 2, y0) == Color::COLOR_WHITE, "pedal bar: corner not rounded");
            for (int i = 0; i < 15; i++)
                for (int k = 0; k < 15; k++)
                    CHECK(px(x0 + i, y0 + k) == px(x1 - i, y0 + k) && px(x0 + i, y0 + k) == px(x0 + i, y1 - k),
                          "pedal bar: corners differ at %d,%d", i, k);
        }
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

    // --- bench sender: what it encodes, the dash decodes back ---
    {
        int bad = 0;
        const auto check = [&](const dash_data_t &in) {
            for (const CanFrame &f : encode_can_frames(in, in.rpm % 2))
                decode_can_frame(f.id, f.data);
            dash_data_t got;
            DashData::dash_data_copy(dash_data_share, got);
            if (DashData::headlights_on(2000) != (in.rpm % 2 != 0))
                bad++;
            if (got.rpm != in.rpm || got.steering != in.steering ||
                got.throttle_per != in.throttle_per ||
                abs(got.brake_per - in.brake_per) > 1 || // one wire step is 1.28%
                got.oil_pressure0 != in.oil_pressure0 || got.oil_pressure1 != in.oil_pressure1 ||
                abs(got.oil_temp - in.oil_temp) > 1 ||
                abs(got.engine_coolant_temp - in.engine_coolant_temp) > 1)
                bad++;
        };
        for (int i = 0; i <= 900; i++) {
            const int pct = i % 101;
            check({i * 11, i % 201, (i * 7) % 201, i % 301, (i * 3) % 301, pct, 100 - pct, i});
            check({i, 0, 200, 300 - i % 301, 32, 100 - pct, pct, -i});
        }
        CHECK(bad == 0, "bench sender round trip: %d of 1802 value sets differ", bad);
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

    // --- headlights: decode, staleness, dimming ---
    {
        uint8_t f[8] = {};
        DashData::set_host_time_ms(50000);
        f[7] = 0x02;
        decode_can_frame(0x3AC, f);
        CHECK(DashData::headlights_on(2000), "lights: low beam bit reads as on");
        DashData::set_host_time_ms(52001);
        decode_can_frame(0x40, f); // other traffic must not keep it alive
        CHECK(!DashData::headlights_on(2000), "lights: lost message reads as off");
        f[7] = 0xFD;
        decode_can_frame(0x3AC, f);
        CHECK(!DashData::headlights_on(2000), "lights: other bits do not count");

        Dimmer d(200, 30);
        uint32_t t = 100000; // the first call comes long after time zero
        const auto run = [&](bool on, int ms) {
            uint8_t v = 0;
            for (const uint32_t end = t + ms; t < end; t += 16)
                v = d.update(on, t);
            return v;
        };
        CHECK(run(false, 1000) == 200, "dimmer: starts at the day level");
        CHECK(run(true, 400) == 200 && run(false, 400) == 200 && run(true, 400) == 200,
              "dimmer: short changes are ignored");
        const int mid = run(true, 400);
        CHECK(mid > 30 && mid < 200, "dimmer: fades, mid = %d", mid);
        CHECK(run(true, 1000) == 30, "dimmer: reaches the night level");
        CHECK(run(false, 1400) == 200, "dimmer: returns to the day level");
        d.toggle();
        CHECK(run(false, 1000) == 30, "dimmer: by hand to night");
        d.toggle();
        CHECK(run(false, 1000) == 200, "dimmer: by hand back to day");
        d.toggle();
        CHECK(run(true, 1500) == 30, "dimmer: headlights on keeps night");
        d.toggle();
        CHECK(run(true, 1500) == 200, "dimmer: by hand to day with headlights on");
        CHECK(run(false, 1500) == 200 && run(true, 1500) == 30,
              "dimmer: headlights take over again after a change");
        Dimmer first(200, 30);
        CHECK(first.update(true, 100000) == 200 && !first.night(), "dimmer: first call does not skip the hold");
    }

    // --- taps and holds ---
    {
        PressDetector p;
        uint32_t t = 5000;
        int taps = 0, holds = 0;
        const auto run = [&](bool pressed, int polls) {
            for (int i = 0; i < polls; i++, t += 20) {
                const auto e = p.update(pressed, t);
                taps += e == PressDetector::Event::TAP;
                holds += e == PressDetector::Event::HOLD;
            }
        };
        run(false, 5);
        run(true, 1);
        run(false, 5);
        CHECK(taps == 0 && holds == 0, "press: a single stray poll is ignored");
        run(true, 5);
        CHECK(taps == 0, "press: a tap waits for the release");
        run(false, 5);
        CHECK(taps == 1 && holds == 0, "press: tap");
        run(true, 100);
        CHECK(taps == 1 && holds == 1, "press: a hold reports once, while held");
        run(false, 5);
        CHECK(taps == 1 && holds == 1, "press: no tap after a hold");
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
