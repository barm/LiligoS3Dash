#ifndef S3DASH_DIMMER_H
#define S3DASH_DIMMER_H

#include <algorithm>
#include <cstdint>

// Screen brightness that follows the headlights: day level with them
// off, night level with them on. A change has to last kHoldMs before
// the screen reacts, then it fades. toggle() switches by hand, until the
// headlights next change. Pure C++, so the host check runs it.
class Dimmer
{
public:
    static constexpr uint32_t kHoldMs = 500; // ignore shorter changes
    static constexpr uint32_t kFadeMs = 700; // full day-to-night fade

    Dimmer(uint8_t day, uint8_t night) : _day(day), _night(night), _level(day) {}

    // Call once per frame; returns the brightness to show (0-255).
    uint8_t update(bool headlights, uint32_t now_ms)
    {
        // Capped, so the first call or a stall does not count as a long wait.
        const uint32_t dt = std::min<uint32_t>(now_ms - _lastMs, 100);
        _lastMs = now_ms;
        if (headlights == _dimmed)
            _heldMs = 0;
        else if ((_heldMs += dt) >= kHoldMs) {
            _dimmed = headlights;
            _byHand = false;
            _heldMs = 0;
        }
        const float target = night() ? _night : _day;
        const float step = static_cast<float>(_day - _night) * dt / kFadeMs;
        _level = _level < target ? std::min(target, _level + step) : std::max(target, _level - step);
        return static_cast<uint8_t>(_level + 0.5f);
    }

    void toggle() { _byHand = !_byHand; }
    bool night() const { return _dimmed != _byHand; }

private:
    const uint8_t _day, _night;
    float _level;
    bool _dimmed = false; // what the headlights ask for
    bool _byHand = false; // showing the opposite, by toggle()
    uint32_t _heldMs = 0, _lastMs = 0;
};

#endif
