#pragma once
#include <cstdint>

namespace m1 {
using TerrainQuery = int(__cdecl*)(int, int);
void FoliageWorldLoaded(bool desert, TerrainQuery terrain);
void FoliageInit();
void FoliageShutdown();
bool FoliageReady();
struct FoliageFrame {
    float focalX, fogNear, fogFar, fogR, fogG, fogB, gamma;
    const uint32_t* palette;
};
void FoliagePrepare(bool plants, int& draws, int& triangles);
void FoliageDraw(const FoliageFrame& frame, int& draws, int& triangles);
bool FoliageTraceOpenGrove(double sx, double sy, double sz, double ex, double ey, double ez, double& hitT);
} // namespace m1
