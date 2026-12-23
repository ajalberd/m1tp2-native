#include "patch.h"
#include "tc_gun.h"
#include "campaign_director.h"
#include "common.h"
#include <windows.h>
#include <algorithm>
#include <cstring>

namespace m1 {

namespace {

#pragma pack(push, 1)
struct MapPolyVert {
    int32_t x;
    int32_t y;
    int32_t z;
    int32_t pad[5]; // stride 0x20 per vertex as read by DrawMapOverlayPoly (0x4547B0)
};
struct MapOverlayPoly {
    uint32_t    next;
    int32_t     shape;       // 0 = 3-vertex triangle, 1 = 4-vertex quad
    int32_t     terrainType; // index into 0x4B01F8 (MAPRPCLR table; 7 = water, 11 = road1, 12 = road2)
    MapPolyVert v[4];
};
#pragma pack(pop)
static_assert(offsetof(MapOverlayPoly, v) == 0x0C, "MapOverlayPoly::v offset mismatch");
static_assert(sizeof(MapPolyVert) == 0x20, "MapPolyVert stride mismatch");

using DrawMapOverlayPolyFn = void(__cdecl*)(void* surf, const MapOverlayPoly* poly,
                                            int32_t worldX, int32_t worldZ,
                                            int32_t scale, int32_t isNight);
using DrawMapOverlaysFn    = void(__cdecl*)(void* surf, int32_t worldX, int32_t worldZ,
                                            int32_t scale, int32_t isNight);
using Get3dzModelDataFn    = uint8_t*(__cdecl*)(int32_t modelId);
using Render3dzBytecodeFn  = void(__cdecl*)(void* drawCtx);

alignas(16) static int16_t g_zero3dzAngles[256] = {};
static uint32_t g_bad3dzModelCount  = 0;
static uint32_t g_bad3dzAnglesCount = 0;

static uint8_t* __cdecl Hook_Get3dzModelData(int32_t modelId) {
    uint8_t* model = reinterpret_cast<Get3dzModelDataFn>(
        static_cast<uintptr_t>(addr::Get3dzModelData))(modelId);
    if (!model) return nullptr;
    // 0x44E660 allocates a 0x234-byte stack context with room for AT MOST 5 sub-part matrices
    // (pos[5] at +0x18..+0x53, ang[5] at +0x160..+0x17D, mat[5] at +0x17E..+0x231).
    // Stock 1998 3dz\tree_5.3dz in 3dz.cat is shifted +1 byte (leading 0x0D before "PINE_2.PCX"),
    // turning numMats=1 into numMats=256 and smashing ctx+0x58 (angleArray*) on iteration 5 ->
    // guaranteed crash at 0x44DA8C! Returning NULL triggers 0x44E697's clean early return.
    int16_t numMats = 0;
    std::memcpy(&numMats, model + 0x10, sizeof(numMats));
    if (numMats < 0 || numMats > 5) {
        ++g_bad3dzModelCount;
        if (g_bad3dzModelCount <= 5) {
            LogPrintf("[PATCH] Skipped corrupt 3DZ modelId=%d ptr=0x%08X numMats=%d (max 5; count=%u)\n",
                      modelId, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(model)),
                      static_cast<int>(numMats), g_bad3dzModelCount);
        }
        return nullptr;
    }
    return model;
}

static void __cdecl Hook_Render3dzBytecode(void* drawCtx) {
    uint8_t* ctx = *reinterpret_cast<uint8_t**>(static_cast<uintptr_t>(addr::g_3dzCullCtxPtr));
    if (ctx) {
        auto* anglesSlot = reinterpret_cast<uint32_t*>(ctx + 0x58);
        uint32_t ptr = *anglesSlot;
        if (ptr < 0x00010000u || ptr >= 0x7FFF0000u) {
            *anglesSlot = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_zero3dzAngles));
            ++g_bad3dzAnglesCount;
            if (g_bad3dzAnglesCount <= 5) {
                uint32_t modelPtr = *reinterpret_cast<uint32_t*>(ctx);
                LogPrintf("[PATCH] Guarded bad 3DZ angleArray ptr 0x%08X (model=0x%08X view=%d count=%u) -> zeroed safely\n",
                          ptr, modelPtr, g_stats.currentView, g_bad3dzAnglesCount);
            }
        }
        // The game never turns the commander's cupola with his gun. Its angle is the first of the turret model's
        // variables, which sit at +0xD8 in the vehicle.
        else if (const auto* model = *reinterpret_cast<const char* const*>(ctx);
                 reinterpret_cast<uintptr_t>(model) >= 0x10000 && !std::memcmp(model + 2, "M1NEW-T.", 8)) {
            const auto p = ptr - 0xD8;
            int32_t turned = 0;
            if (tc_gun::ring(mem<uint32_t>(p), turned) &&
                reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(p)) == p)
            {
                auto* const v = reinterpret_cast<int16_t*>(ptr);
                v[0] = int16_t(turned >> 16);
                // While the gun fires, the game flickers number 7, a flat picture of the commander and his open lid.
                // The muzzle flash is number 8. The man himself is a mesh now (crewman.h).
                const auto td = mem<uint32_t>(p + 0x288);
                v[7] = 0;
                v[8] = td >= 0x10000 && td < 0x80000000 && mem<int32_t>(td + 0x134) > 0 && mem<uint32_t>(addr::g_GameTicks) % 10 < 5;
            }
        }
    }
    reinterpret_cast<Render3dzBytecodeFn>(static_cast<uintptr_t>(addr::Render3dzBytecode))(drawCtx);
}

static uint8_t PickVividWaterBlueIndex(int32_t isNight, uint8_t fallbackIdx) {
    const auto* pal = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(addr::g_Palette768));
    // Target a crisp medium-bright lake blue that stands out against tan contours, olive forests,
    // AND keeps dark-navy BLUFOR icons legible on top of water.
    const int tr = isNight ? 45  : 80;
    const int tg = isNight ? 105 : 145;
    const int tb = isNight ? 195 : 230;
    int bestIdx = -1;
    int bestDist = 0x7FFFFFFF;
    for (int i = 1; i < 256; ++i) {
        const int r = pal[i * 3 + 0];
        const int g = pal[i * 3 + 1];
        const int b = pal[i * 3 + 2];
        // Must clearly be blue (not grey/tan/black) and bright enough to contrast with dark-navy BLUFOR icons
        if (b < 110 || b <= r + 35 || b <= g + 15) continue;
        if (r + g + b < 170) continue; // skip near-black/very dark navy
        int dr = r - tr, dg = g - tg, db = b - tb;
        int d = dr * dr + dg * dg + db * db;
        if (d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestIdx > 0) return static_cast<uint8_t>(bestIdx);
    // Fallback: any noticeable blue entry in the active palette
    for (int i = 1; i < 256; ++i) {
        const int r = pal[i * 3 + 0];
        const int g = pal[i * 3 + 1];
        const int b = pal[i * 3 + 2];
        if (b > r + 25 && b > g + 10 && b >= 85) {
            int dr = r - tr, dg = g - tg, db = b - tb;
            int d = dr * dr + dg * dg + db * db;
            if (d < bestDist) {
                bestDist = d;
                bestIdx = i;
            }
        }
    }
    return (bestIdx > 0) ? static_cast<uint8_t>(bestIdx) : fallbackIdx;
}

static uint8_t PickClosestPaletteColor(int tr, int tg, int tb, bool requireNeutral, bool requireWarmBrown,
                                       uint8_t fallbackIdx) {
    const auto* pal = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(addr::g_Palette768));
    int bestIdx = -1;
    int bestDist = 0x7FFFFFFF;
    for (int i = 1; i < 256; ++i) {
        const int r = pal[i * 3 + 0];
        const int g = pal[i * 3 + 1];
        const int b = pal[i * 3 + 2];
        if (requireNeutral) {
            int spread = std::max({r, g, b}) - std::min({r, g, b});
            if (spread > 22 || r < 40 || r > 115) continue;
        }
        if (requireWarmBrown) {
            if (r < g + 14 || g < b + 10 || r < 65 || r > 150 || b > 75) continue;
        }
        int dr = r - tr, dg = g - tg, db = b - tb;
        int d = dr * dr + dg * dg + db * db;
        if (d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    return (bestIdx > 0) ? static_cast<uint8_t>(bestIdx) : fallbackIdx;
}

static void DrawCrisp1PxLine(SurfaceObj* surf, int x0, int y0, int x1, int y1,
                             int clipL, int clipT, int clipR, int clipB, uint8_t color) {
    if (!surf || !surf->pixels || surf->bytesPerPx != 1 || clipL > clipR || clipT > clipB) return;
    const int pitch = static_cast<int>(surf->pitch);
    if (pitch <= clipR || static_cast<int>(surf->height) <= clipB) return;
    if (std::max(x0, x1) < clipL || std::min(x0, x1) > clipR ||
        std::max(y0, y1) < clipT || std::min(y0, y1) > clipB) return;
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    // Guard against degenerate offscreen coordinates
    int maxSteps = std::min(dx - dy + 2, 4096);
    for (int step = 0; step < maxSteps; ++step) {
        if (x0 >= clipL && x0 <= clipR && y0 >= clipT && y0 <= clipB) {
            surf->pixels[y0 * pitch + x0] = color;
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void __cdecl Hook_DrawMapOverlayPoly(void* surfPtr, const MapOverlayPoly* poly,
                                            int32_t worldX, int32_t worldZ,
                                            int32_t scale, int32_t isNight) {
    // At zoomed-out 2D map scales (scale <= 2, where 14m road < 1.2 px), M1TP2's inclusive quad/tri fill
    // rounds roads up to 2-3px (~50-70m) wide. Draw a crisp 1-pixel topo centerline instead!
    if (g_cfg.smartRoads && poly && surfPtr && scale > 0 && scale <= 2 &&
        (poly->shape == 1 || poly->shape == 0) && (poly->terrainType == 11 || poly->terrainType == 12)) {
        auto* surf = reinterpret_cast<SurfaceObj*>(surfPtr);
        if (surf->kind != 4 && surf->pixels && surf->bytesPerPx == 1 && surf->width > 0 && surf->height > 0) {
            uint32_t clr = mem<uint32_t>(0x4B01F8u + static_cast<uint32_t>(poly->terrainType) * 192u);
            if (clr != 0) {
                uint8_t colorIdx = static_cast<uint8_t>(isNight ? ((clr >> 16) & 0xFFu) : (clr & 0xFFu));
                const int64_t viewSpan = 0x271000 / scale;
                // Match SetDrawSurface (0x459664) & DrawPolyEdge (0x459CA6):
                // viewport origin on surface is (clipX0, clipY0), viewport size is (width, clipY1).
                const int viewX = static_cast<int>(surf->clipX0);
                const int viewY = static_cast<int>(surf->clipY0);
                const int viewW = static_cast<int>(surf->width);
                const int viewH = (surf->clipY1 > 0) ? static_cast<int>(surf->clipY1) : static_cast<int>(surf->height);
                const int clipL = std::max(0, viewX);
                const int clipR = std::min(static_cast<int>(surf->pitch) - 1, viewX + viewW - 1);
                const int clipT = std::max(0, viewY);
                const int clipB = std::min(static_cast<int>(surf->height) - 1, viewY + viewH - 1);
                const int64_t mapW = static_cast<int64_t>(viewW);
                int64_t ax, az, bx, bz;
                if (poly->shape == 1) {
                    // Road quad vertices from AddRoad (0x444D30): v[0],v[1] are start edges; v[2],v[3] are end edges
                    ax = (static_cast<int64_t>(poly->v[0].x) + static_cast<int64_t>(poly->v[1].x)) / 2;
                    az = (static_cast<int64_t>(poly->v[0].z) + static_cast<int64_t>(poly->v[1].z)) / 2;
                    bx = (static_cast<int64_t>(poly->v[2].x) + static_cast<int64_t>(poly->v[3].x)) / 2;
                    bz = (static_cast<int64_t>(poly->v[2].z) + static_cast<int64_t>(poly->v[3].z)) / 2;
                } else {
                    // Clipped tile-boundary road triangle: draw only its longest edge (road axis) as 1px
                    int bi = 0, bj = 1;
                    int64_t bestD2 = -1;
                    for (int i = 0; i < 3; ++i) {
                        int j = (i + 1) % 3;
                        int64_t dx = static_cast<int64_t>(poly->v[j].x) - poly->v[i].x;
                        int64_t dz = static_cast<int64_t>(poly->v[j].z) - poly->v[i].z;
                        int64_t d2 = dx * dx + dz * dz;
                        if (d2 > bestD2) { bestD2 = d2; bi = i; bj = j; }
                    }
                    ax = poly->v[bi].x; az = poly->v[bi].z;
                    bx = poly->v[bj].x; bz = poly->v[bj].z;
                }
                int sx0 = viewX + static_cast<int>(((ax - worldX) * mapW) / viewSpan);
                int sy0 = viewY + static_cast<int>(((az - worldZ) * mapW) / viewSpan);
                int sx1 = viewX + static_cast<int>(((bx - worldX) * mapW) / viewSpan);
                int sy1 = viewY + static_cast<int>(((bz - worldZ) * mapW) / viewSpan);
                DrawCrisp1PxLine(surf, sx0, sy0, sx1, sy1, clipL, clipT, clipR, clipB, colorIdx);
                return;
            }
        }
    }
    reinterpret_cast<DrawMapOverlayPolyFn>(static_cast<uintptr_t>(addr::DrawMapOverlayPoly))(
        surfPtr, poly, worldX, worldZ, scale, isNight);
}

// The stock map shades one step per 7.6 m above the lowest point and masks the step with 31.
// Ground more than 244 m up wrapped back to the lowest colour, with hard edges where it did.
constexpr int kMapStep = 0x79E, kMapSteps = 32;
static int g_mapLow = 0, g_mapSpan = kMapStep * (kMapSteps - 1);

static int32_t __cdecl Hook_MapTerrainHeight(int32_t x, int32_t z) {
    const int h = reinterpret_cast<int32_t(__cdecl*)(int32_t, int32_t)>(
        static_cast<uintptr_t>(addr::MapTerrainHeight))(x, z);
    // Stay just inside the last step: the shading interpolates between samples.
    constexpr int top = kMapStep * (kMapSteps - 1);
    const int shade = static_cast<int>(static_cast<int64_t>(std::max(0, h - g_mapLow)) * top / g_mapSpan);
    return mem<int32_t>(addr::g_WorldMinHeight) + std::min(shade, top);
}

// Fit the shades to the 10 km around the view, leaving out the few extreme corners.
// The whole theater spans far more height than any one battlefield, which then looks flat.
static void FitMapHeights(int32_t worldX, int32_t worldZ, int32_t scale) {
    constexpr int side = 65, area = 0x271000, least = kMapStep * 12; // 90 m
    static int sorted[side * side];
    const int* heights = &mem<int>(addr::g_WorldHeights);
    const int cell = std::max(1, mem<int32_t>(addr::g_WorldTileSize));
    const int middle = area / std::max(1, scale) / 2;
    const int left = worldX + middle - area / 2 - mem<int32_t>(addr::g_WorldOriginX);
    const int top = worldZ + middle - area / 2 - mem<int32_t>(addr::g_WorldOriginZ);
    int count = 0;
    for (int z = std::max(0, top / cell); z <= std::min(side - 1, (top + area) / cell); ++z)
        for (int x = std::max(0, left / cell); x <= std::min(side - 1, (left + area) / cell); ++x)
            sorted[count++] = heights[z * side + x];
    if (!count) return;
    std::sort(sorted, sorted + count);
    const int low = sorted[count / 50], high = sorted[count - 1 - count / 100];
    g_mapSpan = std::max(least, high - low);
    g_mapLow = low - (g_mapSpan - (high - low)) / 2; // gentle ground sits mid-ramp
}

using DrawMapTerrainFn = void(__cdecl*)(void* surf, int32_t worldX, int32_t worldZ, int32_t scale, int32_t view);

static void __cdecl Hook_DrawMapTerrain(void* surf, int32_t worldX, int32_t worldZ, int32_t scale, int32_t view) {
    FitMapHeights(worldX, worldZ, scale);
    reinterpret_cast<DrawMapTerrainFn>(static_cast<uintptr_t>(addr::DrawMapTerrain))(surf, worldX, worldZ, scale, view);
}

// The battle planner. Its stock ramp starts at dark olive, which reads as forest in a desert.
static void __cdecl Hook_DrawPlannerTerrain(void* surf, int32_t worldX, int32_t worldZ, int32_t scale, int32_t view) {
    auto* ramp = &mem<uint8_t>(addr::g_MapHeightRamp);
    uint8_t stock[kMapSteps];
    std::memcpy(stock, ramp, sizeof stock);
    if (CampaignDirectorDesertWorld()) {
        // One warm hue only: the palette also holds olive shades of the same brightness.
        const auto* pal = &mem<uint8_t>(addr::g_Palette768);
        for (int i = 0; i < kMapSteps; ++i) {
            const auto mix = [&](int low, int high) { return low + (high - low) * i / (kMapSteps - 1); };
            int best = 3 * 40 * 40;
            for (int c = 1; c < 255; ++c) {
                const int r = pal[c * 3], g = pal[c * 3 + 1], b = pal[c * 3 + 2];
                if (r * 100 < g * 124) continue;
                const int dr = r - mix(117, 212), dg = g - mix(91, 168), db = b - mix(59, 118);
                const int d = dr * dr + dg * dg + db * db;
                if (d < best) { best = d; ramp[i] = static_cast<uint8_t>(c); }
            }
        }
    }
    Hook_DrawMapTerrain(surf, worldX, worldZ, scale, view);
    std::memcpy(ramp, stock, sizeof stock);
}

static bool g_loggedMapLakes = false;
static bool g_loggedMapRoads = false;

static void __cdecl Hook_DrawMapOverlays(void* surf, int32_t worldX, int32_t worldZ,
                                         int32_t scale, int32_t isNight) {
    // Distinguish paved highways (ROAD 1 = charcoal) from unpaved dirt roads (ROAD 2 = dark brown) on daytime 2D maps
    if (!isNight && g_cfg.smartRoads) {
        constexpr uint32_t kRoad1ClrAddr = 0x4B01F8u + 11u * 192u;
        constexpr uint32_t kRoad2ClrAddr = 0x4B01F8u + 12u * 192u;
        uint32_t origR1 = mem<uint32_t>(kRoad1ClrAddr);
        uint32_t origR2 = mem<uint32_t>(kRoad2ClrAddr);
        uint8_t r1Idx = PickClosestPaletteColor(68, 70, 74, true, false, static_cast<uint8_t>(origR1 & 0xFFu));
        uint8_t r2Idx = PickClosestPaletteColor(112, 68, 36, false, true, static_cast<uint8_t>(origR2 & 0xFFu));
        mem<uint32_t>(kRoad1ClrAddr) = (origR1 & 0xFFFF0000u) | static_cast<uint32_t>(r1Idx) | (static_cast<uint32_t>(r1Idx) << 8);
        mem<uint32_t>(kRoad2ClrAddr) = (origR2 & 0xFFFF0000u) | static_cast<uint32_t>(r2Idx) | (static_cast<uint32_t>(r2Idx) << 8);
        if (!g_loggedMapRoads) {
            g_loggedMapRoads = true;
            const auto* pal = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(addr::g_Palette768));
            LogPrintf("[PATCH] 2D Map road colors: paved=pal[%u] RGB(%u,%u,%u), dirt=pal[%u] RGB(%u,%u,%u)\n",
                      r1Idx, pal[r1Idx * 3 + 0], pal[r1Idx * 3 + 1], pal[r1Idx * 3 + 2],
                      r2Idx, pal[r2Idx * 3 + 0], pal[r2Idx * 3 + 1], pal[r2Idx * 3 + 2]);
        }
    }
    if (g_cfg.showMapLakes && surf && scale > 0) {
        const int32_t orgX   = mem<int32_t>(addr::g_WorldOriginX);
        const int32_t orgZ   = mem<int32_t>(addr::g_WorldOriginZ);
        const int32_t tileSz = mem<int32_t>(addr::g_WorldTileSize);
        if (tileSz > 0) {
            const int64_t viewSpan = 0x271000 / scale;
            int tx0 = static_cast<int>((static_cast<int64_t>(worldX) - orgX) / tileSz) - 1;
            int tx1 = static_cast<int>((static_cast<int64_t>(worldX) + viewSpan - orgX) / tileSz) + 1;
            int tz0 = static_cast<int>((static_cast<int64_t>(worldZ) - orgZ) / tileSz) - 1;
            int tz1 = static_cast<int>((static_cast<int64_t>(worldZ) + viewSpan - orgZ) / tileSz) + 1;
            tx0 = std::clamp(tx0, 0, 63);
            tx1 = std::clamp(tx1, 0, 63);
            tz0 = std::clamp(tz0, 0, 63);
            tz1 = std::clamp(tz1, 0, 63);

            // Replace MAPRPCLR: 7's uninitialized/black index 210 with a vivid blue entry from the live palette!
            constexpr uint32_t kWaterMapClrAddr = 0x4B01F8u + 7u * 192u;
            uint32_t origClr = mem<uint32_t>(kWaterMapClrAddr);
            uint8_t fallbackIdx = static_cast<uint8_t>(isNight ? ((origClr >> 16) & 0xFFu) : (origClr & 0xFFu));
            uint8_t blueIdx = PickVividWaterBlueIndex(isNight, fallbackIdx);
            uint32_t packedBlue = static_cast<uint32_t>(blueIdx) |
                                  (static_cast<uint32_t>(blueIdx) << 8) |
                                  (static_cast<uint32_t>(blueIdx) << 16) |
                                  (static_cast<uint32_t>(blueIdx) << 24);
            mem<uint32_t>(kWaterMapClrAddr) = packedBlue;

            const auto* terr = reinterpret_cast<const int32_t*>(static_cast<uintptr_t>(addr::g_WorldTerrainGrid));
            auto drawPoly = reinterpret_cast<DrawMapOverlayPolyFn>(static_cast<uintptr_t>(addr::DrawMapOverlayPoly));

            MapOverlayPoly poly{};
            poly.next        = 0;
            poly.shape       = 0; // 3-vertex triangle
            poly.terrainType = 7; // water (uses 0x4B01F8 + 7*192)

            const int32_t edge = tileSz - 2;
            int waterTrisDrawn = 0;
            for (int tz = tz0; tz <= tz1; ++tz) {
                const int32_t baseZ = orgZ + tz * tileSz;
                for (int tx = tx0; tx <= tx1; ++tx) {
                    const int idx = (tz * 64 + tx) * 2;
                    const int32_t loTri = terr[idx + 0]; // 0x49BF28
                    const int32_t hiTri = terr[idx + 1]; // 0x49BF2C
                    if (loTri != 7 && hiTri != 7) continue;

                    const int32_t baseX = orgX + tx * tileSz;
                    if (loTri == 7) {
                        // Matches stock template 0x4C92C0: (0,0), (tileSz-2, tileSz-1), (0, tileSz-2)
                        poly.v[0].x = baseX;            poly.v[0].z = baseZ;
                        poly.v[1].x = baseX + edge;     poly.v[1].z = baseZ + tileSz - 1;
                        poly.v[2].x = baseX;            poly.v[2].z = baseZ + edge;
                        drawPoly(surf, &poly, worldX, worldZ, scale, isNight);
                        ++waterTrisDrawn;
                    }
                    if (hiTri == 7) {
                        // Matches stock template 0x4C9230: (0,0), (tileSz-2, 0), (tileSz-2, tileSz-2)
                        poly.v[0].x = baseX + 1;        poly.v[0].z = baseZ;
                        poly.v[1].x = baseX + 1 + edge; poly.v[1].z = baseZ;
                        poly.v[2].x = baseX + 1 + edge; poly.v[2].z = baseZ + edge;
                        drawPoly(surf, &poly, worldX, worldZ, scale, isNight);
                        ++waterTrisDrawn;
                    }
                }
            }

            if (!g_loggedMapLakes && waterTrisDrawn > 0) {
                g_loggedMapLakes = true;
                const auto* pal = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(addr::g_Palette768));
                LogPrintf("[PATCH] 2D Map lakes drawn: %d water tris (isNight=%d scale=%d origClr=0x%08X -> pal[%u]=RGB(%u,%u,%u))\n",
                          waterTrisDrawn, isNight, scale, origClr, blueIdx,
                          pal[blueIdx * 3 + 0], pal[blueIdx * 3 + 1], pal[blueIdx * 3 + 2]);
            }
        }
    }
    reinterpret_cast<DrawMapOverlaysFn>(static_cast<uintptr_t>(addr::DrawMapOverlays))(
        surf, worldX, worldZ, scale, isNight);
}

} // namespace

bool WriteBytes(uint32_t addr, const void* data, size_t len) {
    void* ptr = reinterpret_cast<void*>(static_cast<uintptr_t>(addr));
    DWORD oldProt = 0;
    if (!VirtualProtect(ptr, len, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogPrintf("ERROR: VirtualProtect failed at 0x%08X (err=%lu)\n", addr, GetLastError());
        return false;
    }
    std::memcpy(ptr, data, len);
    VirtualProtect(ptr, len, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), ptr, len);
    return true;
}

bool InstallJump(uint32_t addr, void* target) {
    uint8_t jmp[5];
    jmp[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(target) - (static_cast<uintptr_t>(addr) + 5));
    std::memcpy(&jmp[1], &rel, 4);
    return WriteBytes(addr, jmp, sizeof(jmp));
}

bool InstallCall(uint32_t addr, void* target) {
    uint8_t call_ins[5];
    call_ins[0] = 0xE8;
    int32_t rel = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(target) - (static_cast<uintptr_t>(addr) + 5));
    std::memcpy(&call_ins[1], &rel, 4);
    return WriteBytes(addr, call_ins, sizeof(call_ins));
}

bool InstallCallVerified(uint32_t site, uint32_t expectedTarget, void* target) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(site));
    int32_t rel = 0;
    std::memcpy(&rel, p + 1, 4);
    uint32_t curTarget = site + 5 + static_cast<uint32_t>(rel);
    if (p[0] != 0xE8 || curTarget != expectedTarget) {
        LogPrintf("ERROR: call site 0x%08X does not call 0x%08X (byte=%02X target=0x%08X), hook skipped\n",
                  site, expectedTarget, p[0], curTarget);
        return false;
    }
    return InstallCall(site, target);
}

void InstallMapLakesHook() {
    bool okT1 = InstallCallVerified(addr::CallDrawMapTerrain1, addr::DrawMapTerrain,
                                    reinterpret_cast<void*>(&Hook_DrawMapTerrain));
    bool okT2 = InstallCallVerified(addr::CallDrawMapTerrain2, addr::DrawMapTerrain,
                                    reinterpret_cast<void*>(&Hook_DrawPlannerTerrain));
    bool okH1 = InstallCallVerified(addr::CallMapTerrainHeight1, addr::MapTerrainHeight,
                                    reinterpret_cast<void*>(&Hook_MapTerrainHeight));
    bool okH2 = InstallCallVerified(addr::CallMapTerrainHeight2, addr::MapTerrainHeight,
                                    reinterpret_cast<void*>(&Hook_MapTerrainHeight));
    LogPrintf("[PATCH] 2D map height shading: draw=%s/%s height=%s/%s\n", okT1 ? "OK" : "SKIP",
              okT2 ? "OK" : "SKIP", okH1 ? "OK" : "SKIP", okH2 ? "OK" : "SKIP");
    bool ok1 = InstallCallVerified(addr::CallDrawMapOverlays1, addr::DrawMapOverlays,
                                   reinterpret_cast<void*>(&Hook_DrawMapOverlays));
    bool ok2 = InstallCallVerified(addr::CallDrawMapOverlays2, addr::DrawMapOverlays,
                                   reinterpret_cast<void*>(&Hook_DrawMapOverlays));
    bool okR1 = InstallCallVerified(addr::CallDrawMapPoly1, addr::DrawMapOverlayPoly,
                                    reinterpret_cast<void*>(&Hook_DrawMapOverlayPoly));
    bool okR2 = InstallCallVerified(addr::CallDrawMapPoly2, addr::DrawMapOverlayPoly,
                                    reinterpret_cast<void*>(&Hook_DrawMapOverlayPoly));
    LogPrintf("[PATCH] 2D Tactical Map lake/road overlay hooks: map=%s/%s road1px=%s/%s (lakes=%d roads=%d)\n",
              ok1 ? "OK" : "SKIP", ok2 ? "OK" : "SKIP",
              okR1 ? "OK" : "SKIP", okR2 ? "OK" : "SKIP",
              g_cfg.showMapLakes ? 1 : 0, g_cfg.smartRoads ? 1 : 0);
}

void Install3dzAnglesGuardHook() {
    bool okModel = InstallCallVerified(addr::CallGet3dzModelData, addr::Get3dzModelData,
                                       reinterpret_cast<void*>(&Hook_Get3dzModelData));
    bool okAng   = InstallCallVerified(addr::CallRender3dzBytecode, addr::Render3dzBytecode,
                                       reinterpret_cast<void*>(&Hook_Render3dzBytecode));
    LogPrintf("[PATCH] 3DZ corrupt-model & angle-array guards (0x44E681=%s, 0x44E6F5=%s)\n",
              okModel ? "OK" : "SKIP", okAng ? "OK" : "SKIP");
}

} // namespace m1
