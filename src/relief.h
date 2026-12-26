#pragma once
// The ground of a battle: the height map around it with the hills the native game adds.
// The game shapes its own copy with this, and the battle planner works out who can see whom on the same ground.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace m1::relief {
constexpr int kGrid = 64, kVerts = 65;
constexpr float kUnits = 256.f, kTileM = 750.f;
constexpr int kStep = 78; // game units in one step of height.dat, about a foot (0x40BCF3)

inline float gain(int mode) { return mode == 2 ? 2.75f : 1.90f; }

// The first tile of the map around a battle, on either axis (0x40BB50 and 0x43EDA0).
inline int firstTile(int grid) { return std::clamp(grid * 100 / int(kTileM) - kGrid / 2, 0, 255 - kGrid); }

inline void closeEdge(int* heights) {
    for (int i = 0; i < kVerts; ++i) heights[i * kVerts + kGrid] = heights[i * kVerts + kGrid - 1];
    std::memcpy(heights + kGrid * kVerts, heights + (kGrid - 1) * kVerts, kVerts * sizeof *heights);
}

// Heights in game units, two terrain types per tile, the map's corner in metres.
inline void shape(int* heights, const int* terrain, float orgX, float orgZ, int mode) {
    const float gain = relief::gain(mode);
    const float waveAmp = (mode == 2) ? 28.0f : 16.5f;
    const float maxStepM = (mode == 2) ? 122.0f : 84.0f; // <= ~9.2 deg / ~6.4 deg across 750m tile

    // 1. Lock any vertex touching a lake/water triangle (terrain == 7) so water stays 100% flat!
    uint8_t waterDist[kVerts * kVerts];
    std::memset(waterDist, 2, sizeof(waterDist));
    for (int tz = 0; tz < kGrid; ++tz) {
        for (int tx = 0; tx < kGrid; ++tx) {
            int base = (tz * kGrid + tx) * 2;
            if (terrain[base] != 7 && terrain[base + 1] != 7) continue;
            waterDist[tz * kVerts + tx] = 0;
            waterDist[tz * kVerts + (tx + 1)] = 0;
            waterDist[(tz + 1) * kVerts + tx] = 0;
            waterDist[(tz + 1) * kVerts + (tx + 1)] = 0;
        }
    }
    // 1-ring smooth basin shoulder around water
    for (int vz = 0; vz < kVerts; ++vz) {
        for (int vx = 0; vx < kVerts; ++vx) {
            if (waterDist[vz * kVerts + vx] == 0) continue;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = vx + dx, nz = vz + dz;
                    if (nx >= 0 && nx < kVerts && nz >= 0 && nz < kVerts &&
                        waterDist[nz * kVerts + nx] == 0) {
                        waterDist[vz * kVerts + vx] = 1;
                    }
                }
            }
        }
    }

    // 2. Compute sector mean elevation of dry vertices
    double sumDry = 0.0;
    int dryCount = 0;
    float origM[kVerts * kVerts];
    for (int i = 0; i < kVerts * kVerts; ++i) {
        origM[i] = float(heights[i]) / kUnits;
        if (waterDist[i] != 0) {
            sumDry += origM[i];
            ++dryCount;
        }
    }
    const float meanM = dryCount > 0 ? float(sumDry / double(dryCount)) : 50.f;

    // 3. Amplify local DEM relief + add world-continuous rolling ridges & valleys
    float outM[kVerts * kVerts];
    for (int vz = 0; vz < kVerts; ++vz) {
        for (int vx = 0; vx < kVerts; ++vx) {
            int idx = vz * kVerts + vx;
            if (waterDist[idx] == 0) {
                outM[idx] = origM[idx];
                continue;
            }
            float wx = orgX + vx * kTileM;
            float wz = orgZ + vz * kTileM;
            // Deterministic multi-axis rolling ridge/valley undulation in absolute world coordinates
            float w1 = std::sin(wx * 0.00185f + wz * 0.00112f + 0.7f);
            float w2 = std::cos(wx * 0.00095f - wz * 0.00230f + 1.9f);
            float w3 = std::sin((wx - wz) * 0.00275f + 2.4f) * 0.55f;
            float ridge = (w1 * 0.55f + w2 * 0.45f + w3 * 0.35f) * waveAmp;
            float blend = (waterDist[idx] == 1) ? 0.35f : 1.0f;
            float target = meanM + (origM[idx] - meanM) * gain + ridge;
            // Keep valleys naturally above water floor and non-negative
            outM[idx] = std::max(2.0f, origM[idx] + (target - origM[idx]) * blend);
        }
    }

    // 4. Tank-safe slope limiter (3 relaxation passes; never moves water vertices)
    for (int pass = 0; pass < 3; ++pass) {
        for (int vz = 0; vz < kVerts; ++vz) {
            for (int vx = 0; vx < kVerts; ++vx) {
                int i = vz * kVerts + vx;
                auto relax = [&](int j) {
                    float diff = outM[i] - outM[j];
                    if (std::fabs(diff) <= maxStepM) return;
                    float excess = (diff > 0 ? diff - maxStepM : diff + maxStepM);
                    if (waterDist[i] == 0) {
                        outM[j] += excess;
                    } else if (waterDist[j] == 0) {
                        outM[i] -= excess;
                    } else {
                        outM[i] -= excess * 0.5f;
                        outM[j] += excess * 0.5f;
                    }
                };
                if (vx + 1 < kVerts) relax(i + 1);
                if (vz + 1 < kVerts) relax(i + kVerts);
            }
        }
    }
    for (int i = 0; i < kVerts * kVerts; ++i) heights[i] = std::max(0, int(std::lround(outM[i] * kUnits)));
}

// The height in metres of a place on that map. A tile is two triangles, split from its first corner.
inline float at(const int* heights, float x, float z) {
    const float u = std::clamp(x / kTileM, 0.f, kGrid - 1e-3f), v = std::clamp(z / kTileM, 0.f, kGrid - 1e-3f);
    const int* h = heights + int(v) * kVerts + int(u);
    const float a = u - int(u), b = v - int(v), h0 = float(h[0]), h3 = float(h[kVerts + 1]);
    const float corner = a > b ? h[1] : h[kVerts], y = a > b ? h0 + (corner - h0) * a + (h3 - corner) * b
                                                            : h0 + (corner - h0) * b + (h3 - corner) * a;
    return y / kUnits;
}
}
