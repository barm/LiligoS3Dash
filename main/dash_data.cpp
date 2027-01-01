#include "dash_data.h"

// Lower RPM bound of each RpmLevel above NONE, in order: reaching
// kRpmLevelThresholds[i] lights level i+1 (ONE..OVERREV). These are
// the shift-light bands rendered by SteeringWheelMountedView.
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
