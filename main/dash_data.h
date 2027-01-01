#ifndef S3DASH_DASH_DATA_H
#define S3DASH_DASH_DATA_H

#include <algorithm>
#include <atomic>
#include <cstdint>

// Which of the two oil-pressure senders the dash shows (toggled by the
// GPIO0 button; persisted in NVS packed by input.h). Lives with the
// data so gauges and views can both use it.
enum class OilPressureMode { OILP_0, OILP_1 };

struct dash_data_t {
    int rpm;
    int oil_pressure0;
    int oil_pressure1;
    int oil_temp;
    int engine_coolant_temp;
    int throttle_per;
    int brake_per;
    int steering;
    int brightness = 0; // percent; filled in by the LCD task, not by CAN
};

// Shared dash data and its concurrency pattern (there is deliberately
// no mutex anywhere in this project):
//   * dash_data_share (dash_data.cpp) is the single shared instance, of
//     this all-atomic type. Producers (BLE notify callback, TWAI task,
//     mock task -- exactly one is compiled in per build) store fields
//     individually; a frame's fields are not updated atomically as a
//     group, and nothing may assume they are.
//   * The LCD task is the only consumer: it snapshots the atomics into
//     a plain dash_data_t with DashData::dash_data_copy(), then clamps
//     and renders from the snapshot. Never clamp or render from the
//     shared instance directly.
typedef struct {
    std::atomic<int> rpm;
    std::atomic<int> oil_pressure0;
    std::atomic<int> oil_pressure1;
    std::atomic<int> oil_temp;
    std::atomic<int> engine_coolant_temp;
    std::atomic<int> throttle_per;
    std::atomic<int> brake_per;
    std::atomic<int> steering;
} dash_data_atomic_t;

// The single shared instance and the link flag, defined in
// dash_data.cpp. is_connected means "frames are arriving": producers
// set it (decode_can_frame on every frame, the mock task at start),
// the BLE disconnect callback clears it, and the freshness watchdog in
// the LCD task clears it when frames stop (see data_fresh below).
extern dash_data_atomic_t dash_data_share;
extern std::atomic<bool> is_connected;

// CAN IDs streamed by the CANMIM board (and expected on the wired
// bus). The BLE filter setup in ble_client.cpp programs the CANMIM to
// forward exactly these.
static constexpr uint32_t kCanIdRpmThrottle = 0x40;
static constexpr uint32_t kCanIdSteering = 0x138;
static constexpr uint32_t kCanIdBrake = 0x139;
static constexpr uint32_t kCanIdTemps = 0x345;
static constexpr uint32_t kCanIdOilPressure = 0x662;

// Exterior lights, wired CAN only: the CANMIM filter does not forward
// this one. The ID is known to exist on the 2022+ BRZ / GR86 bus; the
// bit is what opendbc lists for other Subarus (message 940, BodyInfo).
// NOT confirmed in the car yet.
static constexpr uint32_t kCanIdLights = 0x3AC;
static constexpr int kLightsByte = 7;
static constexpr uint8_t kLowBeamBit = 0x02;

// Shared CAN frame decode, used by both the BLE notification callback
// and the TWAI receive task. payload points at the frame data bytes
// (decoders read at most the first 6, all 8 for kCanIdLights). Defined in dash_data.cpp; also
// stamps the freshness watchdog and sets is_connected.
void decode_can_frame(uint32_t can_id, const uint8_t *payload);

namespace DashData { 
    enum RpmLevel { NONE, ONE, TWO, THREE, FOUR, FIVE, SIX, SHIFT, OVERREV };

    /**
     * Clamp the values from the given struct to sensible default. Note: this is not thread-safe,
     * so it should never be applied to the shared dash data struct.
     */
    inline void clamp(dash_data_t *dash_data)
    {
        dash_data->rpm = std::clamp(dash_data->rpm, 0, 9999);
        dash_data->oil_pressure0 = std::clamp(dash_data->oil_pressure0, 0, 200);
        dash_data->oil_pressure1 = std::clamp(dash_data->oil_pressure1, 0, 200);
        dash_data->engine_coolant_temp = std::clamp(dash_data->engine_coolant_temp, 0, 300);
        dash_data->oil_temp = std::clamp(dash_data->oil_temp, 0, 300);
        dash_data->brake_per = std::clamp(dash_data->brake_per, 0, 100);
        dash_data->throttle_per = std::clamp(dash_data->throttle_per, 0, 100);
        dash_data->steering = std::clamp(dash_data->steering, -900, 900);
    }

    inline void dash_data_copy(const dash_data_atomic_t &src, dash_data_t &dst) {
        dst.rpm = src.rpm;
        dst.oil_pressure0 = src.oil_pressure0;
        dst.oil_pressure1 = src.oil_pressure1;
        dst.oil_temp = src.oil_temp;
        dst.engine_coolant_temp = src.engine_coolant_temp;
        dst.throttle_per = src.throttle_per;
        dst.brake_per = src.brake_per;
        dst.steering = src.steering;
    }

    RpmLevel calcRpmLevel(int rpm);

    // Data-freshness watchdog. note_frame_received() stamps the
    // arrival time of the latest decoded frame (decode_can_frame and
    // the mock task call it); data_fresh() reports whether the last
    // stamp is within timeout_ms. This is what lets the dash fall back
    // to the Connecting screen when a source silently stops (e.g. a
    // silent TWAI bus has no disconnect event to clear is_connected).
    void note_frame_received();
    bool data_fresh(uint32_t timeout_ms);

    // Headlight state, with its own freshness stamp: headlights_on() is
    // false when no lights frame arrived within timeout_ms, so losing
    // the message can never leave the screen dim in daylight.
    void set_headlights(bool on);
    bool headlights_on(uint32_t timeout_ms);

    // Pure freshness predicate behind data_fresh(); unsigned
    // subtraction makes it correct across millisecond-clock wraparound.
    inline bool frame_fresh(uint32_t last_ms, uint32_t now_ms, uint32_t timeout_ms)
    {
        return static_cast<uint32_t>(now_ms - last_ms) <= timeout_ms;
    }

#ifdef S3DASH_HOST_TEST
    // Host builds run the watchdog on a manual clock so
    // tools/host_check.cpp can advance time deterministically.
    void set_host_time_ms(uint32_t now_ms);
#endif
}

inline uint32_t bitsToUIntLe(const uint8_t *payload, uint32_t bitOffset, uint32_t bitLength) {
    uint32_t result = 0;
    if (bitOffset >= 64 || bitLength >32 || bitOffset + bitLength > 64)
        return 0;
    uint32_t startByte = bitOffset/8;
    uint32_t endByte = (bitOffset+bitLength - 1) / 8;
    uint8_t mask = 0;
    int shift = 0;
    for (uint32_t i = startByte; i <= endByte; i++ ) {
        if (i == startByte) {
            mask = (1U << (8 - bitOffset % 8)) - 1;
            result |= (payload[i] >> (bitOffset % 8)) & mask;
            shift += (8 - bitOffset % 8);
            continue;
        }
        if (i == endByte) {
            uint8_t bitsToRead = (bitOffset + bitLength) % 8;
            if (bitsToRead == 0) {
                result |= static_cast<uint32_t>(payload[i])<<shift;
            } else {
                mask = (1U << bitsToRead) - 1;
                result |= static_cast<uint32_t>(payload[i] & mask) <<shift;
            }
            continue;
        }
        result |= static_cast<uint32_t>(payload[i])<<shift;
        shift += 8;
    }
    return result;
}

#endif
