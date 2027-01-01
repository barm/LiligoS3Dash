#ifndef S3DASH_CAN_ENCODE_H
#define S3DASH_CAN_ENCODE_H

// Builds the six CAN frames the dash reads: the reverse of
// decode_can_frame() in dash_data.cpp. Used by the bench CAN sender and
// the host check. The layouts mirror our decoder, so a passing test says
// nothing about what the car really sends.

#include <array>
#include <cstdint>

#include "dash_data.h"

struct CanFrame
{
    uint32_t id;
    uint8_t data[8];
};

inline std::array<CanFrame, 6> encode_can_frames(const dash_data_t &d, bool headlights)
{
    const auto lo = [](int v) { return static_cast<uint8_t>(v & 0xFF); };
    const auto hi = [](int v) { return static_cast<uint8_t>((v >> 8) & 0xFF); };
    // Round up where the decoder truncates, so throttle survives
    // exactly and brake (1.28% a step) within 1%.
    const auto scaleUp = [](int v, int num, int den) { return (v * num + den - 1) / den; };
    // Celsius + 40 on the wire; whole degrees, so up to 1 F is lost.
    const auto temp = [&](int f) { return lo(((f - 32) * 5 + (f >= 32 ? 4 : -4)) / 9 + 40); };
    const int steering = d.steering * 10;
    const int oil0 = d.oil_pressure0 * 10;
    const int oil1 = d.oil_pressure1 * 10;
    return {{
        {kCanIdRpmThrottle, {0, 0, lo(d.rpm), hi(d.rpm), lo(scaleUp(d.throttle_per, 255, 100)), 0, 0, 0}},
        {kCanIdSteering, {0, 0, lo(steering), hi(steering), 0, 0, 0, 0}},
        {kCanIdBrake, {0, 0, 0, 0, 0, lo(scaleUp(d.brake_per, 100, 128)), 0, 0}},
        {kCanIdTemps, {0, 0, 0, temp(d.oil_temp), temp(d.engine_coolant_temp), 0, 0, 0}},
        {kCanIdOilPressure, {lo(oil0), hi(oil0), lo(oil1), hi(oil1), 0, 0, 0, 0}},
        {kCanIdLights, {0, 0, 0, 0, 0, 0, 0, headlights ? kLowBeamBit : uint8_t{0}}},
    }};
}

#endif
