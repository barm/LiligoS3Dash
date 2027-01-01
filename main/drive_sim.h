#ifndef S3DASH_DRIVE_SIM_H
#define S3DASH_DRIVE_SIM_H

// Driving simulation used by the MOCK data source (see S3Dash.cpp).
//
// A small phase state machine that produces correlated, always-moving
// dash data -- "simulate driving around", not static numbers:
//   cold start at fast idle with coolant/oil temps climbing over minutes,
//   pull away, acceleration runs through the gears to near redline (so
//   DashData::calcRpmLevel sequences the shift lights), lift + brake
//   spike + steering sweep into corners, throttle blips on downshifts,
//   cruise phases, an occasional stop, then it loops with variation.
//
// Oil pressure tracks RPM, throttle/brake/steering follow the phase.
// Pure C++ with its own LCG (no rand(), no ESP-IDF), so it is unit
// testable on a host -- see tools/host_check.cpp.

#include <cstdint>
#include <cmath>

struct drive_sim_output_t {
    int rpm;
    int oil_pressure0;
    int oil_pressure1;
    int oil_temp;            // deg F
    int engine_coolant_temp; // deg F
    int throttle_per;
    int brake_per;
    int steering;            // -900..900
};

class DriveSim
{
public:
    explicit DriveSim(uint32_t seed = 100) : _rng(seed ? seed : 1) {}

    void reset()
    {
        _phase = Phase::WARMUP_IDLE;
        _phaseMs = 0;
        _totalMs = 0;
        _gear = 1;
        _rpm = 1150;
        _throttle = 0;
        _brake = 0;
        _steering = 0;
        _ect = 68;      // cold garage, deg F
        _oilTemp = 72;
        _oilP = 42;     // cold oil, fast idle: healthy pressure
        _cornerDir = 1;
        _cornerTarget = 0;
        _cornerCount = 0;
        _blipMs = 0;
        _cruiseRpm = 3400;
        _phaseDurMs = 22000;
    }

    // Advance the simulation by dt_ms and write the new outputs.
    void tick(int dt_ms, drive_sim_output_t *out)
    {
        const float dt = dt_ms / 1000.0f;
        _phaseMs += dt_ms;
        _totalMs += dt_ms;
        if (_blipMs > 0)
            _blipMs -= dt_ms;

        switch (_phase) {
        case Phase::WARMUP_IDLE: {
            // Fast idle settling to normal idle; temps climb (below).
            float target = _phaseMs < 9000 ? 1150.0f : 950.0f;
            _rpm = approach(_rpm, target, 90 * dt);
            _throttle = approach(_throttle, 0, 200 * dt);
            _brake = approach(_brake, 0, 300 * dt);
            _steering = approach(_steering, 0, 300 * dt);
            if (_phaseMs >= _phaseDurMs)
                enter(Phase::PULL_AWAY, 2600);
            break;
        }
        case Phase::PULL_AWAY: {
            _gear = 1;
            _throttle = approach(_throttle, 48, 60 * dt);
            _rpm = approach(_rpm, 2700, 900 * dt);
            _steering = 26.0f * sinf(_totalMs * 0.0011f); // small wiggle
            if (_phaseMs >= _phaseDurMs)
                enter(Phase::ACCEL, 0);
            break;
        }
        case Phase::ACCEL:
        case Phase::ACCEL_OUT: {
            if (_phase == Phase::ACCEL_OUT)
                _steering = approach(_steering, 0, 420 * dt); // unwind the wheel
            float thrTarget = _phase == Phase::ACCEL ? 96.0f : 88.0f;
            _throttle = approach(_throttle, thrTarget, 160 * dt);
            _brake = approach(_brake, 0, 400 * dt);
            runRpmUp(dt);
            if (_phase == Phase::ACCEL_OUT && _phaseMs > 2600) {
                enter(Phase::CRUISE, 4500 + rnd(0, 4000));
            } else if (_phase == Phase::ACCEL && _gear >= 4 && _rpm > 6600) {
                // End of the run: alternate corner / cruise.
                if (_cornerCount % 2 == 0)
                    enter(Phase::BRAKE_CORNER, 2400 + rnd(0, 700));
                else
                    enter(Phase::CRUISE, 5000 + rnd(0, 4000));
            }
            break;
        }
        case Phase::CRUISE: {
            if (_gear < 5) { // settle into a tall gear
                _gear = 5;
                _rpm *= kGearRatio[5] / kGearRatio[4];
            }
            _throttle = 31 + 7.0f * sinf(_totalMs * 0.0006f) + rnd(-3, 3);
            _rpm = approach(_rpm, _cruiseRpm + 130.0f * sinf(_totalMs * 0.00045f), 260 * dt);
            _brake = approach(_brake, 0, 400 * dt);
            _steering = 11.0f * sinf(_totalMs * 0.0008f) + rnd(-3, 3);
            if (_phaseMs >= _phaseDurMs)
                enter(Phase::BRAKE_CORNER, 2400 + rnd(0, 800));
            break;
        }
        case Phase::BRAKE_CORNER: {
            _throttle = _blipMs > 0 ? 38.0f : approach(_throttle, 0, 500 * dt);
            // Brake spike: fast rise to 70-95%, then taper.
            float brakeTarget = _phaseMs < 350 ? 88.0f : 34.0f;
            _brake = approach(_brake, brakeTarget + rnd(-6, 6), (_phaseMs < 350 ? 700 : 90) * dt);
            _rpm -= 2150 * dt; // engine braking
            if (_rpm < 3300 && _gear > 2) { // downshift with a blip
                _gear--;
                _rpm += 750;
                _blipMs = 260;
            }
            if (_rpm < 1500)
                _rpm = 1500;
            // Steering sweeps toward the corner target and holds.
            float frac = _phaseMs / (float)_phaseDurMs;
            float sweep = frac < 0.45f ? frac / 0.45f : 1.0f;
            _steering = approach(_steering, _cornerTarget * sweep, 620 * dt);
            if (_phaseMs >= _phaseDurMs) {
                _cornerCount++;
                if (_cornerCount % 4 == 0)
                    enter(Phase::DECEL_STOP, 2200);
                else
                    enter(Phase::ACCEL_OUT, 0);
            }
            break;
        }
        case Phase::DECEL_STOP: {
            _throttle = approach(_throttle, 0, 400 * dt);
            _brake = approach(_brake, 52, 260 * dt);
            _steering = approach(_steering, 0, 380 * dt);
            _rpm = approach(_rpm, 980, 1500 * dt);
            if (_phaseMs >= _phaseDurMs) {
                _gear = 1;
                enter(Phase::IDLE_PAUSE, 3200 + rnd(0, 2600));
            }
            break;
        }
        case Phase::IDLE_PAUSE: {
            _rpm = approach(_rpm, 950 + 14.0f * sinf(_totalMs * 0.004f), 200 * dt);
            _throttle = approach(_throttle, 0, 300 * dt);
            _brake = approach(_brake, 65, 300 * dt); // foot on the brake at the stop
            _steering = approach(_steering, 0, 300 * dt);
            if (_phaseMs >= _phaseDurMs)
                enter(Phase::PULL_AWAY, 2400 + rnd(0, 600));
            break;
        }
        }

        updateTemperatures(dt);
        updateOilPressure(dt);

        out->rpm = (int)lroundf(_rpm);
        out->oil_pressure0 = (int)lroundf(_oilP);
        out->oil_pressure1 = (int)lroundf(_oilP - 2.5f < 4 ? 4 : _oilP - 2.5f);
        out->oil_temp = (int)lroundf(_oilTemp);
        out->engine_coolant_temp = (int)lroundf(_ect);
        out->throttle_per = clampi((int)lroundf(_throttle), 0, 100);
        out->brake_per = clampi((int)lroundf(_brake), 0, 100);
        out->steering = clampi((int)lroundf(_steering), -900, 900);
    }

    int gear() const { return _gear; }

private:
    enum class Phase { WARMUP_IDLE, PULL_AWAY, ACCEL, CRUISE, BRAKE_CORNER, ACCEL_OUT, DECEL_STOP, IDLE_PAUSE };

    // Relative gear ratios, index 1..6.
    static constexpr float kGearRatio[7] = { 0, 3.25f, 2.15f, 1.58f, 1.22f, 0.97f, 0.79f };
    static constexpr float kRedline = 7350.0f;

    uint32_t nextRand()
    {
        _rng = _rng * 1664525u + 1013904223u;
        return _rng >> 16;
    }
    int rnd(int lo, int hi) // inclusive
    {
        return lo + (int)(nextRand() % (uint32_t)(hi - lo + 1));
    }
    static float approach(float cur, float target, float maxDelta)
    {
        if (cur < target)
            return cur + maxDelta < target ? cur + maxDelta : target;
        return cur - maxDelta > target ? cur - maxDelta : target;
    }
    static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

    void enter(Phase p, int durMs)
    {
        _phase = p;
        _phaseMs = 0;
        _phaseDurMs = durMs;
        if (p == Phase::BRAKE_CORNER) {
            _cornerDir = (nextRand() & 1) ? 1 : -1;
            _cornerTarget = _cornerDir * (300 + rnd(0, 420)); // 300..720 deg
        }
        if (p == Phase::CRUISE)
            _cruiseRpm = 3150 + rnd(0, 1050);
    }

    void runRpmUp(float dt)
    {
        // RPM climb rate falls off in higher gears.
        float rate = (_throttle / 100.0f) * 2750.0f * (1.18f - 0.085f * _gear);
        _rpm += rate * dt;
        if (_rpm >= kRedline) {
            if (_gear < 6) {
                _rpm *= kGearRatio[_gear + 1] / kGearRatio[_gear];
                _gear++;
            } else {
                _rpm = kRedline - 60;
            }
        }
    }

    void updateTemperatures(float dt)
    {
        // Load = smoothed throttle; warms the targets, never instant.
        _load += ((_throttle / 100.0f) - _load) * (dt / 6.0f);
        float ectTarget = 191 + 15 * _load;
        float oilTarget = ectTarget + 9 + 17 * _load;
        _ect += (ectTarget - _ect) * (dt / 85.0f);      // ~4-5 min to operating temp
        _oilTemp += (oilTarget - _oilTemp) * (dt / 230.0f); // oil lags coolant
    }

    void updateOilPressure(float dt)
    {
        // ~11 psi at hot idle, ~67 psi near redline; cold oil reads higher.
        float base = 11.0f + (_rpm - 950.0f) * (56.0f / 6400.0f);
        float coldBonus = _oilTemp < 150 ? (150 - _oilTemp) * 0.32f : 0.0f;
        float target = base + coldBonus;
        if (target < 9) target = 9;
        if (target > 74) target = 74;
        _oilP += (target - _oilP) * (dt / 0.12f < 1 ? dt / 0.12f : 1);
        _oilP += 0.55f * sinf(_totalMs * 0.031f); // needle flutter
    }

    uint32_t _rng;
    Phase _phase = Phase::WARMUP_IDLE;
    int _phaseMs = 0;
    int _phaseDurMs = 22000;
    int _totalMs = 0;
    int _gear = 1;
    int _cornerCount = 0;
    int _blipMs = 0;
    int _cornerDir = 1;
    float _rpm = 1150, _throttle = 0, _brake = 0, _steering = 0;
    float _ect = 68, _oilTemp = 72, _oilP = 42, _load = 0;
    float _cornerTarget = 0, _cruiseRpm = 3400;
};

#endif
