// Host-side frame renderer for the T-Display-S3 Long port.
//
// Runs the driving simulation (drive_sim.h) from cold start at its
// native 100 ms tick, feeds the outputs into dash_data_share exactly
// like the firmware's mock task does, and renders DashView through
// the firmware's render path (dash_data_copy snapshot -> clamp ->
// view.render) into a host framebuffer. Frames are written as binary
// PPM (P6) files; tools/render_frames.sh converts them to PNG with
// PIL and builds a contact sheet.
//
// Segments captured (frame rate configurable, see usage):
//   idle/     first 3 s from cold start (fast idle, cold temps)
//   accel/    one full acceleration run through the gears
//   corner/   one hard braking + cornering segment
//   cruise/   60 s of driving sampled sparsely, starting at the
//             first cruise phase (the sim's route loops, so the
//             window also contains corners and stops)
//   frame_connecting.ppm at the top level (is_connected = false)
//
// Build & run: tools/render_frames.sh [output-dir]

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "sprite.h"
#include "dash_data.h"
#include "display.h"
#include "drive_sim.h"
#include "views/connecting_view.h"
#include "views/dash_view.h"

namespace fs = std::filesystem;

static const int W = LCD_H_RES, H = LCD_V_RES;
static const int kTickMs = 100; // DriveSim native tick (matches the mock task)

static uint16_t g_fb[W * H];
static Sprite g_sprite;

// Write the framebuffer as a binary PPM (RGB565 -> RGB888 expansion).
static bool writePpm(const fs::path &path)
{
    FILE *f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t px = g_fb[i];
        uint8_t r5 = (px >> 11) & 0x1F, g6 = (px >> 5) & 0x3F, b5 = px & 0x1F;
        uint8_t rgb[3] = {
            (uint8_t)((r5 << 3) | (r5 >> 2)),
            (uint8_t)((g6 << 2) | (g6 >> 4)),
            (uint8_t)((b5 << 3) | (b5 >> 2)),
        };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return true;
}

// Render one frame exactly like vTask_LCD in main.cpp does (minus the
// panel flush): snapshot the shared atomics, clamp, render the view.
static void renderDashFrame()
{
    dash_data_t data;
    DashData::dash_data_copy(dash_data_share, data);
    DashData::clamp(&data);
    DashView view(&g_sprite);
    view.setOilP(OilPressureMode::OILP_0);
    view.setInvertColor(false); // alarm flash is timer-driven on device; sim oil pressure never trips it
    view.render(&data);
}

static std::string frameName(int index, double simSeconds)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "frame_%04d_%07.1fs.ppm", index, simSeconds);
    return buf;
}

int main(int argc, char **argv)
{
    fs::path outDir = argc > 1 ? argv[1] : "frames";
    int actionFps = argc > 2 ? atoi(argv[2]) : 10; // idle/accel/corner sampling
    int cruiseFps = argc > 3 ? atoi(argv[3]) : 1;  // cruise-window sampling
    if (actionFps <= 0 || 1000 / actionFps < kTickMs || 1000 % actionFps != 0) {
        fprintf(stderr, "action fps must divide the 100 ms tick (1, 2, 5 or 10)\n");
        return 1;
    }
    const int actionEvery = (1000 / actionFps) / kTickMs; // ticks between frames
    const int cruiseEvery = (1000 / cruiseFps) / kTickMs;
    if (cruiseEvery < 1) {
        fprintf(stderr, "cruise fps too high for a 100 ms tick\n");
        return 1;
    }

    const fs::path idleDir = outDir / "idle";
    const fs::path accelDir = outDir / "accel";
    const fs::path cornerDir = outDir / "corner";
    const fs::path cruiseDir = outDir / "cruise";
    for (const auto &d : {idleDir, accelDir, cornerDir, cruiseDir})
        fs::create_directories(d);

    g_sprite.setBuffer(g_fb, W, H);

    DriveSim sim(100);
    drive_sim_output_t out;

    enum class Stage { kIdle, kSeekAccel, kAccel, kSeekCorner, kCorner, kSeekCruise, kCruise, kDone };
    Stage stage = Stage::kIdle;
    int idleIdx = 0, accelIdx = 0, cornerIdx = 0, cruiseIdx = 0;
    int accelTail = 0, cornerTicks = 0;
    const int kMaxTicks = 20000; // 2000 s of sim time: safety cap

    for (int tick = 0; tick < kMaxTicks && stage != Stage::kDone; tick++) {
        sim.tick(kTickMs, &out);
        const int simMs = (tick + 1) * kTickMs;
        const double simSec = simMs / 1000.0;

        // Feed the shared data exactly like vTask_DataMock (main.cpp).
        DashData::set_host_time_ms(simMs);
        DashData::note_frame_received();
        dash_data_share.rpm = out.rpm;
        dash_data_share.oil_pressure0 = out.oil_pressure0;
        dash_data_share.oil_pressure1 = out.oil_pressure1;
        dash_data_share.oil_temp = out.oil_temp;
        dash_data_share.engine_coolant_temp = out.engine_coolant_temp;
        dash_data_share.throttle_per = out.throttle_per;
        dash_data_share.brake_per = out.brake_per;
        dash_data_share.steering = out.steering;
        is_connected = true;

        auto capture = [&](const fs::path &dir, int index) {
            renderDashFrame();
            writePpm(dir / frameName(index, simSec));
        };

        switch (stage) {
        case Stage::kIdle:
            if (tick % actionEvery == 0)
                capture(idleDir, idleIdx++);
            if (simMs > 3000)
                stage = Stage::kSeekAccel;
            break;
        case Stage::kSeekAccel:
            // ACCEL phase: full throttle in gear 1, after the 22 s warmup.
            if (simMs > 20000 && out.throttle_per >= 90)
                stage = Stage::kAccel;
            break;
        case Stage::kAccel:
            if (tick % actionEvery == 0)
                capture(accelDir, accelIdx++);
            if (accelTail > 0) {
                if (--accelTail == 0)
                    stage = Stage::kSeekCorner;
            } else if (sim.gear() >= 4 && out.rpm > 6600) {
                accelTail = 5; // 0.5 s of lift / corner entry, then stop
            }
            break;
        case Stage::kSeekCorner:
            if (out.brake_per >= 40)
                stage = Stage::kCorner;
            break;
        case Stage::kCorner:
            if (tick % actionEvery == 0)
                capture(cornerDir, cornerIdx++);
            cornerTicks++;
            if (cornerTicks >= 45 || (cornerTicks >= 20 && out.brake_per == 0 && out.throttle_per > 60))
                stage = Stage::kSeekCruise;
            break;
        case Stage::kSeekCruise:
            // CRUISE is the only phase that selects gear 5.
            if (sim.gear() == 5 && out.brake_per == 0 && out.throttle_per > 10)
                stage = Stage::kCruise;
            break;
        case Stage::kCruise:
            if (tick % cruiseEvery == 0)
                capture(cruiseDir, cruiseIdx++);
            if (cruiseIdx >= 60)
                stage = Stage::kDone;
            break;
        case Stage::kDone:
            break;
        }
    }
    if (stage != Stage::kDone) {
        fprintf(stderr, "renderer: sim ended before all segments were captured\n");
        return 1;
    }

    // Connecting screen (the is_connected = false path in vTask_LCD).
    is_connected = false;
    g_sprite.fillScreen(0);
    ConnectingView(&g_sprite).render();
    writePpm(outDir / "frame_connecting.ppm");

    printf("RENDER: idle=%d accel=%d corner=%d cruise=%d connecting=1 -> %s\n",
           idleIdx, accelIdx, cornerIdx, cruiseIdx, outDir.c_str());
    return 0;
}
