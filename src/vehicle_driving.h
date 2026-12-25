#pragma once

#include <cstdint>
namespace m1::driving {
// One step of `speed` (units a second) over dt hundredths. What does not make a whole unit waits for the next step.
inline int wholeStep(int speed, int dt, int& left) {
    if (!speed) { left = 0; return 0; }
    const int64_t total = int64_t(speed) * dt + left;
    left = int(total % 100);
    return int(total / 100);
}
} // namespace m1::driving
namespace m1 {
void VehicleDrivingInstallHooks();
}
