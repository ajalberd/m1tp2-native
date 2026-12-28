#include "diagnostics.h"
#include "glide_gl.h"
#include "common.h"
#include "patch.h"
#include "radio_chatter.h"
#include <initializer_list>
#include <cstdio>
#include <cstring>

// Runtime diagnostics for "shell / impact sometimes invisible" investigations:
//  1. World object pool usage. M1TP2 keeps every vehicle, shell, missile and smoke/dust/fire puff in
//     a fixed 512-slot table (0x486E60). SpawnObject (0x42E490) silently returns NULL when it is full,
//     and its callers simply skip the object (FireWeapon still spends the round).
//  2. CreateSurface (0x44FBB0) being asked for absurd w*h*bpp allocations (seen ~34,000x per mission
//     in logs as "TrackedAlloc FAILED size=1855662652 caller=0044FC39"). We record which game
//     function asks so the culprit can be identified.

namespace m1 {

namespace {

using SpawnObjectFn = void*(__cdecl*)(int32_t type, int32_t x, int32_t y, int32_t z,
                                      int32_t a, int32_t b, int32_t c);
using TrackedAllocFn = void*(__cdecl*)(uint32_t size);

// Every `call SpawnObject` in M1TP2.exe (verified at install time).
constexpr uint32_t kSpawnCallSites[] = {
    0x41D663, 0x41B1A1, 0x41DB6B, 0x457A3E, 0x418CB0, 0x408ED9, 0x406A15, 0x407551,
    0x42E3BB, 0x408BF1, 0x4067BB, 0x408D2B, 0x4192C0, 0x42DF28, 0x419328,
};

constexpr uint32_t kMaxSaneSurfaceBytes = 64u * 1024u * 1024u;

DiagSnapshot g_diag{};

// Distinct (type, site) pairs already logged, so the log shows each failing caller once per mission.
struct FailKey { int32_t type; uint32_t site; uint32_t count; };
FailKey  g_failKeys[32];
int      g_failKeyCount = 0;

struct SurfKey { uint32_t site; uint32_t count; int32_t w; int32_t h; uint32_t size; };
SurfKey  g_surfKeys[16];
int      g_surfKeyCount = 0;

int CountPoolSlots() {
    const uint32_t* slots = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(addr::g_ObjectSlots));
    int used = 0;
    for (int i = 0; i < kDiagObjectPoolSlots; ++i) {
        if (slots[i] != 0) ++used;
    }
    return used;
}

// Object layout (0x7E4-byte records at 0x776380): +0x38 = object type, +0x74 = effect kind (type 2)
// or ammo type (type 5).
constexpr uint32_t kObjType    = 0x38;
constexpr uint32_t kObjSubtype = 0x74;
constexpr int      kEffectType = 2;   // cosmetic smoke/dust/fire puff spawned by 0x418C80

bool g_compositionLogged = false;

void LogPoolComposition(const char* reason) {
    const uint32_t* slots = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(addr::g_ObjectSlots));
    uint32_t byType[kDiagObjectTypes] = {};
    uint32_t effectKinds[64] = {};
    uint32_t effectKindOther = 0;
    int used = 0;
    for (int i = 0; i < kDiagObjectPoolSlots; ++i) {
        if (!slots[i]) continue;
        ++used;
        const uint8_t* o = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(slots[i]));
        int32_t t = *reinterpret_cast<const int32_t*>(o + kObjType);
        byType[(t >= 0 && t < kDiagObjectTypes - 1) ? t : (kDiagObjectTypes - 1)]++;
        if (t == kEffectType) {
            int32_t k = *reinterpret_cast<const int32_t*>(o + kObjSubtype);
            if (k >= 0 && k < 64) effectKinds[k]++; else effectKindOther++;
        }
    }
    char line[512];
    int n = std::snprintf(line, sizeof(line), "[DIAG] Pool composition (%s, %d/%d used): by type", reason, used, kDiagObjectPoolSlots);
    for (int t = 0; t < kDiagObjectTypes && n < static_cast<int>(sizeof(line)) - 24; ++t) {
        if (byType[t]) n += std::snprintf(line + n, sizeof(line) - n, " t%d=%u", t, byType[t]);
    }
    LogPrintf("%s\n", line);
    n = std::snprintf(line, sizeof(line), "[DIAG]   effect (type 2) kinds:");
    for (int k = 0; k < 64 && n < static_cast<int>(sizeof(line)) - 24; ++k) {
        if (effectKinds[k]) n += std::snprintf(line + n, sizeof(line) - n, " k%d=%u", k, effectKinds[k]);
    }
    if (effectKindOther) std::snprintf(line + n, sizeof(line) - n, " other=%u", effectKindOther);
    LogPrintf("%s\n", line);
}

void* __cdecl Hook_SpawnObject(int32_t type, int32_t x, int32_t y, int32_t z,
                               int32_t a, int32_t b, int32_t c) {
    // Keep the top kPoolReserveSlots slots for shells, missiles, vehicles etc.: once the pool is that
    // full, new cosmetic effects are skipped (they would be dropped at 512/512 anyway).
    if (type == kEffectType && g_cfg.reservePoolForShells) {
        int used = CountPoolSlots();
        if (used >= kDiagObjectPoolSlots - (g_diagImpact ? kDiagImpactReserveSlots : kDiagPoolReserveSlots)) {
            g_diag.effectsSkippedForReserve++;
            if (!g_compositionLogged) {
                g_compositionLogged = true;
                LogPoolComposition("reserve reached");
            }
            return nullptr;
        }
    }

    void* obj = reinterpret_cast<SpawnObjectFn>(addr::SpawnObject)(type, x, y, z, a, b, c);
    if (obj) {
        if (type == 5 || type == 6) RadioNoteProjectile(obj);  // who fired it, for friendly-fire radio calls
        return obj;
    }

    if (!g_compositionLogged) {
        g_compositionLogged = true;
        LogPoolComposition("pool full");
    }
    uint32_t site = reinterpret_cast<uint32_t>(__builtin_return_address(0)) - 5;
    int bucket = (type >= 0 && type < kDiagObjectTypes - 1) ? type : (kDiagObjectTypes - 1);
    g_diag.failedSpawns[bucket]++;
    g_diag.failedTotal++;
    g_diag.lastFailSite = site;
    g_diag.lastFailType = type;

    for (int i = 0; i < g_failKeyCount; ++i) {
        if (g_failKeys[i].type == type && g_failKeys[i].site == site) {
            g_failKeys[i].count++;
            return obj;
        }
    }
    if (g_failKeyCount < static_cast<int>(sizeof(g_failKeys) / sizeof(g_failKeys[0]))) {
        g_failKeys[g_failKeyCount++] = FailKey{ type, site, 1 };
        LogPrintf("[DIAG] Object pool FULL: SpawnObject(type=%d %s) from 0x%08X returned NULL (pool %d/%d)\n",
                  type, DiagObjectTypeName(type), site, CountPoolSlots(), kDiagObjectPoolSlots);
    }
    return obj;
}

} // namespace

// Called by the naked thunk at 0x44FC34 (inside CreateSurface) in place of TrackedAlloc(size).
extern "C" void* __cdecl Impl_SurfaceAlloc(uint32_t size, uint32_t createSurfaceRet, int32_t w, int32_t h) {
    if (size <= kMaxSaneSurfaceBytes) {
        return reinterpret_cast<TrackedAllocFn>(addr::TrackedAlloc)(size);
    }
    // Same outcome as before (allocation fails -> CreateSurface returns NULL), minus the log spam.
    uint32_t site = createSurfaceRet - 5;
    g_diag.badSurfaceCount++;
    g_diag.badSurfaceLastSite = site;
    g_diag.badSurfaceLastSize = size;
    g_diag.badSurfaceLastW    = w;
    g_diag.badSurfaceLastH    = h;

    for (int i = 0; i < g_surfKeyCount; ++i) {
        if (g_surfKeys[i].site == site) {
            g_surfKeys[i].count++;
            return nullptr;
        }
    }
    if (g_surfKeyCount < static_cast<int>(sizeof(g_surfKeys) / sizeof(g_surfKeys[0]))) {
        g_surfKeys[g_surfKeyCount++] = SurfKey{ site, 1, w, h, size };
        LogPrintf("[DIAG] CreateSurface asked for %u bytes (w=%d h=%d) from call site 0x%08X -> returning NULL\n",
                  size, w, h, site);
    }
    return nullptr;
}

namespace {

// 0x44FC34: `call TrackedAlloc` with [esp+4]=size; ebp=width, esi=height (CreateSurface locals).
// CreateSurface's own return address sits at [esp+28] (sub esp,4 + 4 pushes + arg + our return).
__attribute__((naked)) void Thunk_SurfaceAlloc() {
    asm volatile(
        "pushl %%esi\n\t"          // arg3: h
        "pushl %%ebp\n\t"          // arg2: w
        "pushl 36(%%esp)\n\t"      // arg1: CreateSurface return addr (orig esp+28, +8 pushed)
        "pushl 16(%%esp)\n\t"      // arg0: size (orig esp+4, +12 pushed)
        "call _Impl_SurfaceAlloc\n\t"
        "addl $16, %%esp\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// ---- Ground decal list guard ---------------------------------------------------------------------
// Replaces DrawDecalList (0x4439E0). One crash (EIP 0x442FEB, hatch view, night) came from a node whose
// `next` link had been overwritten with a float (0xC0850000), sending the walk to an unmapped address.
// Every legitimate node lives in the fixed pool, so a link that doesn't point at a pool node is cut off
// here and logged with the damaged node's contents to help find what wrote over it.
using DrawDecalPolyFn = void(__cdecl*)(void* ctx, uint8_t* node);

uint32_t g_badDecalLinks = 0;

// AddRoadFromFile -> recursive road builder. Both ROAD 1 and ROAD 2 use
// the same type-11 quad at 0x4C8E88. Remember the class of every split
// piece as it enters the stock pool, without modifying the game nodes.
static bool g_minorRoad[addr::kDecalPoolNodes]{};
constexpr uint32_t kBuildRoad = 0x444AD0;
static void __cdecl TrackRoad(int type, int x, int z, int heading, int x2, int z2, int heading2) {
    auto first = mem<uint32_t>(addr::g_DecalPoolUsed);
    reinterpret_cast<decltype(&TrackRoad)>(kBuildRoad)(type, x, z, heading, x2, z2, heading2);
    auto end = mem<uint32_t>(addr::g_DecalPoolUsed);
    if (end <= addr::kDecalPoolNodes)
        for (auto i = first; i < end; ++i) g_minorRoad[i] = type == 2;
}

bool IsDecalNode(uint32_t p) {
    const uint32_t base = addr::g_DecalPool;
    const uint32_t end  = base + addr::kDecalNodeSize * addr::kDecalPoolNodes;
    return p >= base && p < end && (p - base) % addr::kDecalNodeSize == 0;
}

void LogBadDecalLink(uint8_t* prev, uint32_t bad) {
    g_badDecalLinks++;
    if (g_badDecalLinks > 4) return;
    uint32_t used = mem<uint32_t>(addr::g_DecalPoolUsed);
    if (!prev) {
        LogPrintf("[DIAG] Ground decal list head is not a pool node (0x%08X); list skipped (pool %u/%u used)\n",
                  bad, used, addr::kDecalPoolNodes);
        return;
    }
    uint32_t idx = (reinterpret_cast<uint32_t>(prev) - addr::g_DecalPool) / addr::kDecalNodeSize;
    LogPrintf("[DIAG] Ground decal node #%u (0x%08X) has a corrupt next link 0x%08X; list cut there to avoid a crash "
              "(pool %u/%u used)\n", idx, reinterpret_cast<uint32_t>(prev), bad, used, addr::kDecalPoolNodes);
    const uint32_t* d = reinterpret_cast<const uint32_t*>(prev);
    for (uint32_t row = 0; row < addr::kDecalNodeSize / 4; row += 7) {
        char line[160];
        int n = std::snprintf(line, sizeof(line), "[DIAG]   +%02X:", row * 4);
        for (uint32_t k = row; k < row + 7 && k < addr::kDecalNodeSize / 4; ++k) {
            n += std::snprintf(line + n, sizeof(line) - n, " %08X", d[k]);
        }
        LogPrintf("%s\n", line);
    }
}

void __cdecl Guard_DrawDecalList(void* ctx, uint8_t* node) {
    auto draw = reinterpret_cast<DrawDecalPolyFn>(addr::DrawDecalPoly);
    uint8_t* prev = nullptr;
    int guard = 0;
    GlideBeginGroundDecals();
    while (node) {
        uint32_t p = reinterpret_cast<uint32_t>(node);
        if (!IsDecalNode(p) || ++guard > static_cast<int>(addr::kDecalPoolNodes)) {
            LogBadDecalLink(prev, p);
            if (prev) *reinterpret_cast<uint32_t*>(prev) = 0;  // cut the list so later walks stay safe
            break;
        }
        // Keep the validated list intact for stock mode and other views.
        int type = *reinterpret_cast<int*>(node + 8);
        if (!GlideSkipForestDecal(type)) {
            auto layer = GroundLayer::Ordinary;
            if (type == 11 || type == 12) {
                auto index = (p - addr::g_DecalPool) / addr::kDecalNodeSize;
                layer = type == 12 || g_minorRoad[index] ? GroundLayer::MinorRoad : GroundLayer::Highway;
            } else if (type == 13) layer = GroundLayer::Crater;
            GlideSetGroundLayer(layer);
            draw(ctx, node);
        }
        prev = node;
        node = *reinterpret_cast<uint8_t**>(node);
    }
    GlideEndGroundDecals();
}

// The 1998 campaign map draws the player's battalion with a picture from a table of 44 battalions. With a bad
// number in the campaign it read the picture before the first one and crashed (issue #19).
void __cdecl Guard_DrawMapUnit(uint8_t* sprite, int color, int x, int y, int frame, void* ctx) {
    if (sprite && (frame < 0 || frame >= (mem<int>(uint32_t(sprite) + 10) - 10) / 4)) return;
    reinterpret_cast<void(__cdecl*)(uint8_t*, int, int, int, int, void*)>(0x43E6B0)(sprite, color, x, y, frame, ctx);
}
void __cdecl Guard_DrawMapUnits(uint8_t* sprite, void* box, void* ctx, uint32_t campaign) {
    const int battalion = mem<int>(campaign + 0x28);
    if (battalion < 0 || battalion >= 44)
        LogPrintf("[DIAG] Campaign map: battalion %d is not in the table (theater %d, own unit %d of %d)\n", battalion,
                  mem<int>(campaign + 0x3F4), mem<int>(campaign + 0x460), mem<int>(campaign + 0x464));
    reinterpret_cast<void(__cdecl*)(uint8_t*, void*, void*, uint32_t)>(0x401680)(sprite, box, ctx, campaign);
}

} // namespace

const char* DiagObjectTypeName(int type) {
    switch (type) {
        case 1:  return "(vehicle)";
        case 2:  return "(smoke/dust/fire effect)";
        case 5:  return "(gun shell)";
        case 6:  return "(guided missile)";
        default: return "";
    }
}

void DiagnosticsInstallHooks() {
    int ok = 0;
    for (uint32_t site : kSpawnCallSites) {
        if (InstallCallVerified(site, addr::SpawnObject, reinterpret_cast<void*>(&Hook_SpawnObject))) ++ok;
    }
    bool surfOk = InstallCallVerified(addr::CreateSurfaceAllocCall, addr::TrackedAlloc,
                                      reinterpret_cast<void*>(&Thunk_SurfaceAlloc));
    bool decalOk = InstallJump(addr::DrawDecalList, reinterpret_cast<void*>(&Guard_DrawDecalList));
    for (uint32_t site : {0x4019F4u, 0x401A1Fu})
        if (!InstallCallVerified(site, 0x43E6B0, reinterpret_cast<void*>(&Guard_DrawMapUnit)))
            LogPrintf("[DIAG] Campaign map check not installed at 0x%X\n", site);
    if (!InstallCallVerified(0x401293, 0x401680, reinterpret_cast<void*>(&Guard_DrawMapUnits)))
        LogPrintf("[DIAG] Campaign map log not installed\n");
    bool roadsOk = decalOk && InstallCallVerified(0x444F7A, kBuildRoad, reinterpret_cast<void*>(&TrackRoad));
    LogPrintf("[DIAG] Ground decal list guard %s, road classes %s\n", decalOk ? "installed" : "FAILED",
              roadsOk ? "tracked" : "material fallback");
    LogPrintf("[DIAG] Object pool monitor on %d/%d SpawnObject call sites, CreateSurface size guard %s\n",
              ok, static_cast<int>(sizeof(kSpawnCallSites) / sizeof(kSpawnCallSites[0])),
              surfOk ? "installed" : "FAILED");
}

void DiagnosticsOnMissionStart() {
    g_diag.poolUsed       = 0;
    g_diag.poolPeak       = 0;
    g_diag.framesPoolFull = 0;
    std::memset(g_diag.failedSpawns, 0, sizeof(g_diag.failedSpawns));
    g_diag.failedTotal    = 0;
    g_diag.lastFailSite   = 0;
    g_diag.lastFailType   = -1;
    g_diag.effectsSkippedForReserve = 0;
    g_failKeyCount        = 0;
    g_compositionLogged   = false;
}

void DiagnosticsOnMissionEnd() {
    LogPrintf("[DIAG] Mission summary: object pool peak %d/%d, %u frames at 100%%, %u failed spawns "
              "(shells %u, missiles %u, effects %u, vehicles %u), %u effects skipped to keep %d slots reserved (%s)\n",
              g_diag.poolPeak, kDiagObjectPoolSlots, g_diag.framesPoolFull, g_diag.failedTotal,
              g_diag.failedSpawns[5], g_diag.failedSpawns[6], g_diag.failedSpawns[2], g_diag.failedSpawns[1],
              g_diag.effectsSkippedForReserve, kDiagPoolReserveSlots,
              g_cfg.reservePoolForShells ? "reserve ON" : "reserve OFF");
    for (int i = 0; i < g_failKeyCount; ++i) {
        LogPrintf("[DIAG]   failed SpawnObject type=%d %s from 0x%08X: %u times\n",
                  g_failKeys[i].type, DiagObjectTypeName(g_failKeys[i].type), g_failKeys[i].site, g_failKeys[i].count);
    }
    for (int i = 0; i < g_surfKeyCount; ++i) {
        LogPrintf("[DIAG]   bad CreateSurface request from 0x%08X (w=%d h=%d %u bytes): %u times so far\n",
                  g_surfKeys[i].site, g_surfKeys[i].w, g_surfKeys[i].h, g_surfKeys[i].size, g_surfKeys[i].count);
    }
}

void DiagnosticsSampleFrame() {
    int used = CountPoolSlots();
    g_diag.poolUsed = used;
    if (used > g_diag.poolPeak) g_diag.poolPeak = used;
    if (used >= kDiagObjectPoolSlots) g_diag.framesPoolFull++;
}

void DiagnosticsGetSnapshot(DiagSnapshot& out) {
    out = g_diag;
}

} // namespace m1
