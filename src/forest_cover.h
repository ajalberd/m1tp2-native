#pragma once
#include <cstdint>

namespace m1 {
inline bool IsDenseForest(int type) { return type == 6 || type == 14; }
void InstallForestCoverHooks();
// Pure spotting LOS check using native 0x43FDF0 wrapped with 3D forests, treelines, and groves.
// Mirrors CanSpotTarget (0x415DC8..0x415E10): returns true if clear or first hit is targetId.
bool CoverHasLineOfSight(const uint8_t* observer, const uint8_t* target, int32_t targetId, int32_t targetType);
} // namespace m1
