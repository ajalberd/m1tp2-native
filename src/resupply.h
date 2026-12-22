#pragma once
// An ammunition truck for the push past the main objective. A HEMTT waits behind the start line,
// the player calls it once for command points, and it drives up. Own tanks parked beside it reload.
#include <cstdint>

namespace m1::resupply {
inline constexpr int platoon = 30;      // stock row with four M985 HEMTTs, spawned as one
inline constexpr int rearGrid = 10;     // squares behind the start line
inline constexpr int steps = 10, stepTicks = 600; // a full load takes a minute
inline constexpr float reach = 150;     // metres, wide enough for a platoon in formation
// Rounds to add at one step, so that ten steps fill an empty rack.
constexpr int refill(int now, int full) {
    const int step = (full + steps - 1) / steps;
    return now >= full ? 0 : full - now < step ? full - now : step;
}

void newBattle();
void beginSpawn();                      // trims the platoon to one truck
void endSpawn(int group);
void request();                         // Ctrl+A
void frame();
bool drive(uint32_t p);                 // movement update of the truck, false for every other vehicle
void endDrive(uint32_t p);
}
