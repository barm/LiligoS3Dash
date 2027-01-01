#ifndef S3DASH_PRESS_H
#define S3DASH_PRESS_H

#include <cstdint>

// Turns a polled "is it pressed" level (button or touchscreen) into
// taps and holds. Pure C++, so the host check runs it.
class PressDetector
{
public:
    enum class Event { NONE, TAP, HOLD };
    static constexpr uint32_t kHoldMs = 800;

    // A tap is reported on release, a hold as soon as it is long enough.
    // A change counts once two polls in a row agree.
    Event update(bool pressed, uint32_t now_ms)
    {
        const bool settled = pressed == _last;
        _last = pressed;
        if (!settled)
            return Event::NONE;
        if (pressed && !_down) {
            _down = true;
            _held = false;
            _sinceMs = now_ms;
        } else if (pressed && !_held && now_ms - _sinceMs >= kHoldMs) {
            _held = true;
            return Event::HOLD;
        } else if (!pressed && _down) {
            _down = false;
            return _held ? Event::NONE : Event::TAP;
        }
        return Event::NONE;
    }

private:
    bool _last = false, _down = false, _held = false;
    uint32_t _sinceMs = 0;
};

#endif
