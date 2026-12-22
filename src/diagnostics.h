#pragma once
#include <cstdint>

namespace m1 {

constexpr int kDiagObjectPoolSlots = 512;
constexpr int kDiagObjectTypes     = 16; // SpawnObject types 0..14, [15] = out-of-range
constexpr int kDiagPoolReserveSlots = 48; // slots cosmetic effects may not use (kept for shells/missiles/vehicles)

constexpr int kDiagImpactReserveSlots = 16; // slots left once shell impacts have used part of that reserve

// Set while a round goes off. Burning wrecks can hold every slot open to effects, and
// then a hit showed nothing at all.
inline bool g_diagImpact = false;

struct DiagSnapshot {
    // World object pool (sampled once per 3D frame; mission-scoped)
    int      poolUsed           = 0;
    int      poolPeak           = 0;
    uint32_t framesPoolFull     = 0;
    // SpawnObject() returning NULL (pool full) per object type, this mission
    uint32_t failedSpawns[kDiagObjectTypes] = {};
    uint32_t failedTotal        = 0;
    uint32_t lastFailSite       = 0;   // call site that got NULL most recently
    int32_t  lastFailType       = -1;
    uint32_t effectsSkippedForReserve = 0; // cosmetic effects skipped to keep the reserve free
    // CreateSurface asked for an absurd allocation (session-wide)
    uint32_t badSurfaceCount    = 0;
    uint32_t badSurfaceLastSite = 0;   // CreateSurface caller (call instruction address)
    uint32_t badSurfaceLastSize = 0;
    int32_t  badSurfaceLastW    = 0;
    int32_t  badSurfaceLastH    = 0;
};

void DiagnosticsInstallHooks();
void DiagnosticsOnMissionStart();
void DiagnosticsOnMissionEnd();
void DiagnosticsSampleFrame();
void DiagnosticsGetSnapshot(DiagSnapshot& out);
const char* DiagObjectTypeName(int type);

} // namespace m1
