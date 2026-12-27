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
// A broken track digs in. With the 1.2 m/s2 at which the game lets a halted vehicle roll out, this makes about 4.
inline int brokenTrackBrake(int speed, int dt) {
    const int loss = 725 * (dt < 0 ? 0 : dt > 20 ? 20 : dt) / 100;
    return speed > loss ? speed - loss : speed < -loss ? speed + loss : 0;
}
// A tank with one track left turns on the spot, slowly: degrees a second.
constexpr int pivotRate = 14;
inline int pivotStep(int turn) {
    constexpr int most = int(pivotRate * (4294967296. / 360.));
    return turn > most ? most : turn < -most ? -most : turn;
}
} // namespace m1::driving
namespace m1 {
void VehicleDrivingInstallHooks();
}
