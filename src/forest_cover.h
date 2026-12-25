#pragma once
#include <cstdint>

namespace m1 {
inline bool IsDenseForest(int type) { return type == 6 || type == 14; }
void InstallForestCoverHooks();
// Pure spotting LOS check using native 0x43FDF0 wrapped with 3D forests, treelines, and groves.
// Mirrors CanSpotTarget (0x415DC8..0x415E10): returns true if clear or first hit is targetId.
// Impact offset to use for a round that hit outside the stock vehicle box. False for ordinary hits.
bool CoverLongHit(uint32_t round, uint32_t target, uint32_t& dx, uint32_t& dy, uint32_t& dz);
bool CoverHasLineOfSight(const uint8_t* observer, const uint8_t* target, int32_t targetId, int32_t targetType);
// The same for a camera: metres in, the unit at the far end does not count as an obstacle. 0 for none.
bool CoverSeesPoint(const float (&from)[3], const float (&to)[3], uint32_t unit);
// True if a building or a refinery structure stands between two points, in metres. It stops shells and missiles too.
bool CoverBuildingBetween(const float (&from)[3], const float (&to)[3]);
} // namespace m1
