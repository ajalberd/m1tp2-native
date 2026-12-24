#pragma once
#include "common.h"
#include "vehicle_shape.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1::shape {
using BuildRotFn = void(__cdecl*)(int32_t roll, int32_t pitch, int32_t yaw, void* outMat);
using MulVecFn   = void(__cdecl*)(int32_t* vecInOut, const void* mat);

// Model axis in the world, as the game turns it.
inline V3 turned(const void* mat, int32_t x, int32_t y, int32_t z) {
    int32_t v[3] = {x, y, z};
    reinterpret_cast<MulVecFn>(0x458DCBu)(v, mat);
    const double n = std::max(1., std::sqrt(double(v[0]) * v[0] + double(v[1]) * v[1] + double(v[2]) * v[2]));
    return {v[0] / n, v[1] / n, v[2] / n};
}

// How the vehicle lies on its slope.
inline Pose hullPose(uint32_t t, V3 at) {
    uint8_t mat[64]{};
    reinterpret_cast<BuildRotFn>(0x45918Fu)(mem<int32_t>(t + 0x54), mem<int32_t>(t + 0x50), mem<int32_t>(t + 0x4C), mat);
    return {at, turned(mat, 0x100000, 0, 0), turned(mat, 0, 0x100000, 0), turned(mat, 0, 0, 0x100000)};
}

// First vehicle or aircraft on the line nearer than `best`, which it shortens. 0 for none.
template <class Want> uint32_t trace(V3 from, V3 dir, double& best, Want want) {
    uint32_t hit = 0;
    const int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        const uint32_t t = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (t < 0x10000 || t >= 0x80000000 || mem<int>(t + 0x3C) < 0) continue;
        const int type = mem<int>(t + 0x38);
        if (type != 1 && type != 9 && type != 14) continue;
        const V3 at{double(mem<int32_t>(t + 0x40)), double(mem<int32_t>(t + 0x44)), double(mem<int32_t>(t + 0x48))};
        const V3 d{at.x - from.x, at.y - from.y, at.z - from.z};
        const double along = dot(d, dir), reach = 24. * 256;
        if (along < -reach || along > best + reach || dot(d, d) - along * along > reach * reach) continue;
        const auto* s = of(mem<int>(t + 0x74));
        if (!s || !want(t)) continue;
        const Pose pose = hullPose(t, at);
        const double r = enter(*s, pose, mem<int32_t>(t + 0x78) * (6.28318530718 / 4294967296.), from, dir);
        if (r > 0 && r < best) { best = r; hit = t; }
    }
    return hit;
}
} // namespace m1::shape
