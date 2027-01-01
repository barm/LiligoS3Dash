#include "dash_data.h"

#ifdef S3DASH_HOST_TEST
#define IRAM_ATTR // no IRAM placement in host builds
#else
#include "esp_attr.h"
#include "esp_timer.h"
#endif

// The shared dash data and link flag (declared in dash_data.h).
dash_data_atomic_t dash_data_share;
std::atomic<bool> is_connected = false;

// Lower RPM bound of each RpmLevel above NONE, in order: reaching
// kRpmLevelThresholds[i] lights level i+1 (ONE..OVERREV). These are
// the shift-light bands; the table stays as shared dash logic (the
// host check pins it).
static constexpr int kRpmLevelThresholds[] = {4700, 5100, 5500, 5900, 6300, 6800, 7200, 7525};

DashData::RpmLevel DashData::calcRpmLevel(int rpm)
{
    int level = 0;
    for (int threshold : kRpmLevelThresholds)
    {
        if (rpm < threshold)
            break;
        level++;
    }
    return static_cast<DashData::RpmLevel>(level);
}

// ---------------------------------------------------------------------
// Data-freshness watchdog (see dash_data.h). The millisecond clock is
// the ESP timer in firmware and a manual test clock in host builds.

namespace {

#ifdef S3DASH_HOST_TEST
uint32_t g_now_ms = 0;
uint32_t platform_now_ms() { return g_now_ms; }
#else
uint32_t platform_now_ms()
{
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}
#endif

std::atomic<uint32_t> g_last_frame_ms{0};
std::atomic<uint32_t> g_last_lights_ms{0};
std::atomic<bool> g_headlights{false};

} // namespace

#ifdef S3DASH_HOST_TEST
void DashData::set_host_time_ms(uint32_t now_ms)
{
    g_now_ms = now_ms;
}
#endif

void DashData::note_frame_received()
{
    g_last_frame_ms.store(platform_now_ms());
}

bool DashData::data_fresh(uint32_t timeout_ms)
{
    return frame_fresh(g_last_frame_ms.load(), platform_now_ms(), timeout_ms);
}

void DashData::set_headlights(bool on)
{
    g_last_lights_ms.store(platform_now_ms());
    g_headlights.store(on);
}

bool DashData::headlights_on(uint32_t timeout_ms)
{
    return g_headlights.load() && frame_fresh(g_last_lights_ms.load(), platform_now_ms(), timeout_ms);
}

// ---------------------------------------------------------------------
// CAN frame decode. Moved here from S3Dash.cpp so the BLE producer,
// the TWAI producer and the host check all share one implementation
// (tools/host_check.cpp pins the per-ID math with golden frames).

void IRAM_ATTR decode_can_frame(uint32_t can_id, const uint8_t *payload)
{
    DashData::note_frame_received();
    is_connected = true;
    switch (can_id)
    {
    case kCanIdRpmThrottle:
        dash_data_share.rpm = static_cast<uint16_t>(bitsToUIntLe(payload, 16, 14));
        dash_data_share.throttle_per = ((int)*(payload + 4)) * 100 / 255;
        break;
    case kCanIdSteering:
        dash_data_share.steering = *(int16_t *)(payload + 2) / 10;
        break;
    case kCanIdBrake:
        dash_data_share.brake_per = ((int)*(payload + 5)) * 128 / 100;
        break;
    case kCanIdTemps: {
        // The frame carries Celsius with a +40 offset; the dash shows F.
        const int oil_temp_f = ((int)*(payload + 3) - 40) * 9 / 5 + 32;
        const int coolant_temp_f = ((int)*(payload + 4) - 40) * 9 / 5 + 32;
        dash_data_share.oil_temp = oil_temp_f;
        dash_data_share.engine_coolant_temp = coolant_temp_f;
        break;
    }
    case kCanIdOilPressure:
        dash_data_share.oil_pressure0 = static_cast<uint16_t>(bitsToUIntLe(payload, 0, 16)) / 10;
        dash_data_share.oil_pressure1 = static_cast<uint16_t>(bitsToUIntLe(payload, 16, 16)) / 10;
        break;
    case kCanIdLights:
        DashData::set_headlights(payload[kLightsByte] & kLowBeamBit);
        break;
    }
}
