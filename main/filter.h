#ifndef S3DASH_FILTER_H
#define S3DASH_FILTER_H

// Windowed moving-average smoothing for gauge values. A gauge with
// window N displays the mean of the last N samples it was shown
// (fewer until the window fills); window 1 is a passthrough. The
// window is counted in rendered frames -- at 60 fps a window of 5 is
// just under a tenth of a second of smoothing, enough to take
// the jitter out of a steering angle or a noisy sender without
// lagging a temperature. Header-only, host-tested.

class MovingAverage
{
public:
    static constexpr int kMaxWindow = 32;

    explicit MovingAverage(int window = 1)
        : window(window < 1 ? 1 : (window > kMaxWindow ? kMaxWindow : window))
    {
    }

    // Feed one sample, get the smoothed value back.
    int push(int value)
    {
        if (window == 1)
            return value;
        if (count < window) {
            buf[head] = value;
            sum += value;
            count++;
        } else {
            sum += value - buf[head];
            buf[head] = value;
        }
        head = (head + 1) % window;
        return (int)(sum / count);
    }

    // Forget the samples, e.g. when the value now comes from elsewhere.
    void reset() { count = head = 0; sum = 0; }

private:
    int buf[kMaxWindow] = {};
    int window;
    int count = 0;
    int head = 0;
    long sum = 0;
};

#endif
