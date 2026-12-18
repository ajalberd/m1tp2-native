#include "combat_ai.h"
#include "common.h"
#include "patch.h"
#include "net_lan.h"
#include "radio_chatter.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace m1 {

namespace {

constexpr uint32_t kWeaponTableAddr   = 0x46AE38u; // 69 entries x 112 bytes (0x70)
constexpr uint32_t kWeaponStride      = 112u;
constexpr int      kWeaponCount       = 69;

constexpr uint32_t kArmorTableAddr    = 0x4696C8u; // 30 entries x 200 bytes (0xC8)
constexpr uint32_t kArmorStride       = 200u;
constexpr int      kArmorCount        = 30;

constexpr uint32_t kUnitTableAddr     = 0x479A08u; // 94 entries x 128 bytes (0x80)
constexpr uint32_t kUnitStride        = 128u;
constexpr int      kUnitCount         = 94;

constexpr uint32_t kSelectBestWeapon  = 0x415AE0u;
constexpr uint32_t kSetActiveWeapon   = 0x415900u;
constexpr uint32_t kCanSpotTarget     = 0x415DA0u;
constexpr uint32_t kGetTargetObj      = 0x42B740u;
constexpr uint32_t kDist3D            = 0x458DA7u;
constexpr uint32_t kBearing3D         = 0x406330u;
constexpr uint32_t kHeloFindRetreat   = 0x404DE0u;
constexpr uint32_t kHeloRetreatSite   = 0x4059EAu;

constexpr uint32_t kHeloAcquireSelectSite = 0x405B01u;
constexpr uint32_t kSelectWeaponSites[] = {
    0x405C35u, 0x416EE6u, 0x416F45u, 0x420ED3u
};
constexpr uint32_t kCanSpotSites[] = {
    0x416086u, 0x416E74u, 0x4200DBu
};

static inline float CurrentOpforLowVis() {
    int32_t skyPreset = mem<int32_t>(addr::g_SkyPreset);
    bool isNight      = (mem<int32_t>(addr::g_WorldNight) != 0);
    float fogStart    = mem<float>(addr::g_SkyFogStart);
    return combat_ai::OpforLowVisFactor(skyPreset, isNight, fogStart);
}

struct WeaponPatchOrig {
    int32_t maxRange = 0;
    int32_t keClose  = 0;
    int32_t keFar    = 0;
    bool    captured = false;
};

WeaponPatchOrig g_origW38{}; // 125mm APFSDS (T-80U / T-90E)
WeaponPatchOrig g_origW39{}; // 125mm APDS   (T-72B1 / T-72M1)
bool            g_tablesEnhanced = false;

std::unordered_map<uint32_t, int> g_heloShotsSinceRetreat;
uint32_t g_nightRng = 0xA171C3B5u;

static inline float NightRandUnit() {
    g_nightRng ^= g_nightRng << 13;
    g_nightRng ^= g_nightRng >> 17;
    g_nightRng ^= g_nightRng << 5;
    return static_cast<float>(g_nightRng & 0xFFFFu) / 65536.0f;
}

// Triangular bell-curve random in [-1, +1] for realistic aiming dispersion.
static inline float NightRandSignedTri() {
    return (NightRandUnit() + NightRandUnit()) - 1.0f;
}

static inline bool CombatAIActive() {
    return g_cfg.realisticCombatAI && !NetLanSessionActive();
}

static inline bool ValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000u && v < 0x80000000u;
}

static void PatchWeaponKe(int wid, WeaponPatchOrig& orig, bool enhance,
                          int32_t newMaxRangeM, int32_t newKeClose, int32_t newKeFar) {
    if (wid < 0 || wid >= kWeaponCount) return;
    uint32_t row = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
    if (!orig.captured) {
        orig.maxRange = mem<int32_t>(row + 8u);
        orig.keClose  = mem<int32_t>(row + 12u);
        orig.keFar    = mem<int32_t>(row + 16u);
        orig.captured = true;
    }
    int32_t vals[3];
    if (enhance) {
        vals[0] = newMaxRangeM * 256;
        vals[1] = newKeClose;
        vals[2] = newKeFar;
    } else {
        vals[0] = orig.maxRange;
        vals[1] = orig.keClose;
        vals[2] = orig.keFar;
    }
    WriteBytes(row + 8u, vals, sizeof(vals));
}

} // namespace

void CombatAIWeaponName(int32_t wid, char* out, unsigned cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (wid < 0 || wid >= kWeaponCount) {
        std::snprintf(out, cap, "AT round");
        return;
    }
    uint32_t row = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
    uint32_t namePtr = mem<uint32_t>(row + 100u);
    if (namePtr < 0x400000u || namePtr >= 0x600000u) {
        std::snprintf(out, cap, "AT round");
        return;
    }
    const char* src = reinterpret_cast<const char*>(static_cast<uintptr_t>(namePtr));
    size_t dst = 0;
    bool prevSpace = true;
    for (size_t i = 0; i < 40 && src[i] != '\0' && dst + 1 < cap; ++i) {
        unsigned char ch = static_cast<unsigned char>(src[i]);
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            if (!prevSpace) {
                out[dst++] = ' ';
                prevSpace = true;
            }
        } else if (ch >= 32 && ch < 127) {
            out[dst++] = static_cast<char>(ch);
            prevSpace = false;
        }
    }
    while (dst > 0 && out[dst - 1] == ' ') --dst;
    out[dst] = '\0';
    if (dst == 0) std::snprintf(out, cap, "AT round");
}

namespace {

static int32_t SelectBestWeaponImpl(void* shooterVeh, bool allowOutOfRange) {
    using SelectFn  = int32_t(__cdecl*)(void*);
    using SetWepFn  = int32_t(__cdecl*)(void*, int32_t, int32_t);
    using GetTgtFn  = void*(__cdecl*)(void*);
    using Dist3DFn  = int32_t(__cdecl*)(int32_t, int32_t, int32_t);
    using BearingFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);

    if (!CombatAIActive() || !ValidPtr(shooterVeh)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    const uint8_t* shooter = static_cast<const uint8_t*>(shooterVeh);
    const uint8_t* sData = *reinterpret_cast<const uint8_t* const*>(shooter + 0x288);
    if (!ValidPtr(sData)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    // Keep the player's manual ammo selection completely stock
    uint32_t shooterId = *reinterpret_cast<const uint32_t*>(shooter + 0x00);
    if (static_cast<int32_t>(shooterId) == mem<int32_t>(addr::g_PlayerVehicleId) &&
        *reinterpret_cast<const int32_t*>(sData + 0xF0) != 0) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    void* tgtPtr = reinterpret_cast<GetTgtFn>(kGetTargetObj)(shooterVeh);
    if (!ValidPtr(tgtPtr)) {
        reinterpret_cast<SetWepFn>(kSetActiveWeapon)(shooterVeh, -1, 0);
        return -1;
    }

    const uint8_t* target = static_cast<const uint8_t*>(tgtPtr);
    const uint8_t* tData = *reinterpret_cast<const uint8_t* const*>(target + 0x288);
    if (!ValidPtr(tData)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    int32_t sx = *reinterpret_cast<const int32_t*>(shooter + 0x40);
    int32_t sy = *reinterpret_cast<const int32_t*>(shooter + 0x44);
    int32_t sz = *reinterpret_cast<const int32_t*>(shooter + 0x48);
    int32_t tx = *reinterpret_cast<const int32_t*>(target + 0x40);
    int32_t ty = *reinterpret_cast<const int32_t*>(target + 0x44);
    int32_t tz = *reinterpret_cast<const int32_t*>(target + 0x48);

    int32_t dist = reinterpret_cast<Dist3DFn>(kDist3D)(tx - sx, ty - sy, tz - sz);

    // Match stock aspect calculation (0x415B48..0x415B91): 0=front, 1=side, 2=rear
    int32_t bearing = reinterpret_cast<BearingFn>(kBearing3D)(sx, sy, sz, tx, ty, tz);
    int32_t tHeading = *reinterpret_cast<const int32_t*>(target + 0x4C);
    int32_t rel = bearing - tHeading;
    int32_t absRel = (rel < 0) ? -rel : rel;
    int32_t aspect = 0;
    if (absRel > 0x1FFFFFE0) aspect = 1;
    if (absRel > 0x5FFFFFA0) aspect = 2;

    int32_t armorCls = *reinterpret_cast<const int32_t*>(tData + 0x84);
    armorCls = std::clamp(armorCls, 0, kArmorCount - 1);
    uint32_t armorRow = kArmorTableAddr + static_cast<uint32_t>(armorCls) * kArmorStride;
    uint32_t zoneAddr = armorRow + 4u + static_cast<uint32_t>(aspect) * 28u;
    uint32_t topAddr  = armorRow + 4u + 6u * 28u;

    combat_ai::TargetArmorInfo tgt{};
    tgt.flags = *reinterpret_cast<const uint32_t*>(tData + 0x30);
    tgt.ke    = mem<int32_t>(zoneAddr + 0u);
    tgt.ce    = mem<int32_t>(zoneAddr + 4u);
    tgt.he    = mem<int32_t>(zoneAddr + 8u);
    tgt.topKe = mem<int32_t>(topAddr + 0u);
    tgt.topCe = mem<int32_t>(topAddr + 4u);

    int32_t unitType = *reinterpret_cast<const int32_t*>(shooter + 0x74);
    int32_t objType  = *reinterpret_cast<const int32_t*>(shooter + 0x38);
    bool isOpforMbt = false;
    if (unitType >= 0 && unitType < kUnitCount) {
        uint32_t uRow = kUnitTableAddr + static_cast<uint32_t>(unitType) * kUnitStride;
        uint32_t uSide = mem<uint32_t>(uRow + 64u) & 0xC000u;
        uint32_t uRole = mem<uint32_t>(uRow + 116u);
        isOpforMbt = (uSide == 0x4000u && uRole == 1u);
    }

    combat_ai::ShooterContext sc{};
    sc.shooterId  = shooterId;
    sc.isOpforMbt = isOpforMbt;
    sc.isHelo     = (objType == 9);
    sc.isMoving        = ((*reinterpret_cast<const uint32_t*>(sData + 0xB4) & 4u) != 0);
    sc.dist            = dist;
    sc.allowOutOfRange = allowOutOfRange && sc.isHelo;

    combat_ai::WeaponCandidate slots[6]{};
    const int32_t* wepIds = reinterpret_cast<const int32_t*>(sData + 0x34);
    const int32_t* ammos  = reinterpret_cast<const int32_t*>(sData + 0x4C);
    for (int i = 0; i < 6; ++i) {
        int32_t wid = wepIds[i];
        if (wid < 0 || wid >= kWeaponCount) continue;
        uint32_t wRow = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
        slots[i].id         = wid;
        slots[i].minRange   = mem<int32_t>(wRow + 4u);
        slots[i].maxRange   = mem<int32_t>(wRow + 8u);
        slots[i].keClose    = mem<int32_t>(wRow + 12u);
        slots[i].keFar      = mem<int32_t>(wRow + 16u);
        slots[i].cePen      = mem<int32_t>(wRow + 20u);
        slots[i].blast      = mem<int32_t>(wRow + 24u);
        slots[i].targetMask = mem<uint32_t>(wRow + 32u);
        slots[i].guidance   = mem<int32_t>(wRow + 40u);
        slots[i].ammo       = ammos[i];
    }

    int32_t chosen = combat_ai::ChooseBestWeapon(sc, tgt, slots, 6);
    reinterpret_cast<SetWepFn>(kSetActiveWeapon)(shooterVeh, chosen, 0);
    return chosen;
}

static int32_t __cdecl Hook_SelectBestWeapon(void* shooterVeh) {
    return SelectBestWeaponImpl(shooterVeh, false);
}

static int32_t __cdecl Hook_SelectBestWeaponHeloAcquire(void* shooterVeh) {
    return SelectBestWeaponImpl(shooterVeh, true);
}

static int32_t __cdecl Hook_HeloPostShotRetreat(void* heloVeh, int32_t x, int32_t z) {
    using RetreatFn = int32_t(__cdecl*)(void*, int32_t, int32_t);
    if (!CombatAIActive() || !ValidPtr(heloVeh)) {
        return reinterpret_cast<RetreatFn>(kHeloFindRetreat)(heloVeh, x, z);
    }

    const uint8_t* helo = static_cast<const uint8_t*>(heloVeh);
    const uint8_t* hData = *reinterpret_cast<const uint8_t* const*>(helo + 0x288);
    uint32_t heloId = *reinterpret_cast<const uint32_t*>(helo + 0x00);
    int32_t  targetId = *reinterpret_cast<const int32_t*>(helo + 0x88);
    uint32_t dmgFlags = ValidPtr(hData) ? *reinterpret_cast<const uint32_t*>(hData + 0xB4) : 0xFFu;

    int& shots = g_heloShotsSinceRetreat[heloId];
    // Stay on station for a 2-shot burst when healthy and tracking a live target,
    // then pop flares and relocate like stock v1.2 so helos stay active without becoming v1.1 hover-turrets.
    if (shots < 1 && targetId != 0 && (dmgFlags & 0x7Fu) == 0u) {
        shots++;
        return 0;
    }
    shots = 0;
    return reinterpret_cast<RetreatFn>(kHeloFindRetreat)(heloVeh, x, z);
}

static int32_t __cdecl Hook_CanSpotTarget(void* targetObj, void* observerObj, int32_t forceSpot) {
    using SpotFn   = int32_t(__cdecl*)(void*, void*, int32_t);
    using Dist3DFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t);

    float lowVis = CombatAIActive() ? CurrentOpforLowVis() : 0.0f;
    if (lowVis > 0.01f && ValidPtr(targetObj) && ValidPtr(observerObj)) {
        const uint8_t* tgt = static_cast<const uint8_t*>(targetObj);
        const uint8_t* obs = static_cast<const uint8_t*>(observerObj);
        const uint8_t* obsData = *reinterpret_cast<const uint8_t* const*>(obs + 0x288);
        if (ValidPtr(obsData)) {
            uint32_t obsSide = *reinterpret_cast<const uint32_t*>(obsData + 0x30) & 0xC000u;
            if (obsSide == 0x4000u) {
                int32_t dx = *reinterpret_cast<const int32_t*>(tgt + 0x40) - *reinterpret_cast<const int32_t*>(obs + 0x40);
                int32_t dy = *reinterpret_cast<const int32_t*>(tgt + 0x44) - *reinterpret_cast<const int32_t*>(obs + 0x44);
                int32_t dz = *reinterpret_cast<const int32_t*>(tgt + 0x48) - *reinterpret_cast<const int32_t*>(obs + 0x48);
                int32_t distU = reinterpret_cast<Dist3DFn>(kDist3D)(dx, dy, dz);

                int32_t tgtType   = *reinterpret_cast<const int32_t*>(tgt + 0x38);
                int32_t tgtSpd    = *reinterpret_cast<const int32_t*>(tgt + 0x70);
                int32_t reloadEnd = *reinterpret_cast<const int32_t*>(tgt + 0x144);
                int32_t nowTick   = mem<int32_t>(addr::g_GameTicks);

                combat_ai::NightSpotContext ctx{};
                ctx.lowVisFactor    = lowVis;
                ctx.observerIsOpfor = true;
                ctx.targetIsAir     = (tgtType == 9 || tgtType == 0xE);
                ctx.targetMoving    = (tgtSpd >= 512 || tgtSpd <= -512);
                ctx.targetJustFired = (reloadEnd > nowTick && (reloadEnd - nowTick) < 1200);
                ctx.forceSpot       = (forceSpot != 0);
                ctx.distM           = static_cast<float>(distU) / 256.0f;

                float chance = combat_ai::OpforNightSpotChance(ctx);
                if (chance <= 0.0f) return 0;
                if (chance < 1.0f && NightRandUnit() > chance) return 0;
            }
        }
    }
    return reinterpret_cast<SpotFn>(kCanSpotTarget)(targetObj, observerObj, forceSpot);
}

} // namespace

int32_t CombatAIWrapAiFireWeapon(void* shooterObj, int32_t(__cdecl* fireFn)(void*)) {
    using GetTgtFn = void*(__cdecl*)(void*);
    using Dist3DFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t);

    float lowVis = CombatAIActive() ? CurrentOpforLowVis() : 0.0f;
    if (lowVis <= 0.01f || !ValidPtr(shooterObj)) {
        return fireFn(shooterObj);
    }

    uint8_t* shooter = static_cast<uint8_t*>(shooterObj);
    uint8_t* sData   = *reinterpret_cast<uint8_t**>(shooter + 0x288);
    if (!ValidPtr(sData)) {
        return fireFn(shooterObj);
    }

    uint32_t shooterId = *reinterpret_cast<const uint32_t*>(shooter + 0x00);
    if (static_cast<int32_t>(shooterId) == mem<int32_t>(addr::g_PlayerVehicleId)) {
        return fireFn(shooterObj);
    }

    uint32_t side = *reinterpret_cast<const uint32_t*>(sData + 0x30) & 0xC000u;
    if (side != 0x4000u) {
        return fireFn(shooterObj);
    }

    void* tgtPtr = reinterpret_cast<GetTgtFn>(kGetTargetObj)(shooterObj);
    if (!ValidPtr(tgtPtr)) {
        return fireFn(shooterObj);
    }

    const uint8_t* tgt = static_cast<const uint8_t*>(tgtPtr);
    int32_t dx = *reinterpret_cast<const int32_t*>(tgt + 0x40) - *reinterpret_cast<const int32_t*>(shooter + 0x40);
    int32_t dy = *reinterpret_cast<const int32_t*>(tgt + 0x44) - *reinterpret_cast<const int32_t*>(shooter + 0x44);
    int32_t dz = *reinterpret_cast<const int32_t*>(tgt + 0x48) - *reinterpret_cast<const int32_t*>(shooter + 0x48);
    float distM = static_cast<float>(reinterpret_cast<Dist3DFn>(kDist3D)(dx, dy, dz)) / 256.0f;

    int32_t wid = *reinterpret_cast<const int32_t*>(sData + 0x80);
    bool isMissile = false;
    if (wid >= 0 && wid < kWeaponCount) {
        uint32_t wRow = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
        isMissile = (mem<int32_t>(wRow + 40u) != 0);
    }

    combat_ai::NightAimJitter j = combat_ai::OpforNightAimJitter(lowVis, true, isMissile, distM);
    if (j.yawHalfDeg <= 0.0f && j.pitchHalfDeg <= 0.0f && j.rangeFracErr <= 0.0f) {
        return fireFn(shooterObj);
    }

    // Temporarily perturb aim angles & lased range only for this shot, then restore cleanly.
    constexpr double kBamPerDeg = 4294967296.0 / 360.0;
    int32_t origYaw   = *reinterpret_cast<int32_t*>(shooter + 0x78);
    int32_t origPitch = *reinterpret_cast<int32_t*>(shooter + 0x7C);
    int32_t origRange = *reinterpret_cast<int32_t*>(sData + 0x70);

    int32_t dYaw   = static_cast<int32_t>(NightRandSignedTri() * j.yawHalfDeg * kBamPerDeg);
    int32_t dPitch = static_cast<int32_t>(NightRandSignedTri() * j.pitchHalfDeg * kBamPerDeg);
    *reinterpret_cast<int32_t*>(shooter + 0x78) = origYaw + dYaw;
    *reinterpret_cast<int32_t*>(shooter + 0x7C) = origPitch + dPitch;
    if (j.rangeFracErr > 0.0f && origRange > 0) {
        float scale = 1.0f + NightRandSignedTri() * j.rangeFracErr;
        *reinterpret_cast<int32_t*>(sData + 0x70) = std::max(256 * 100, static_cast<int32_t>(origRange * scale));
    }

    int32_t res = fireFn(shooterObj);

    *reinterpret_cast<int32_t*>(shooter + 0x78) = origYaw;
    *reinterpret_cast<int32_t*>(shooter + 0x7C) = origPitch;
    *reinterpret_cast<int32_t*>(sData + 0x70)   = origRange;
    return res;
}

namespace {

} // namespace

void CombatAIApplyTables() {
    bool want = CombatAIActive();
    if (g_origW38.captured && want == g_tablesEnhanced) return;
    // T-80U / T-90E 125mm APFSDS: realistic 3BM42/46 velocity retention (2400m, 880->580mm KE)
    PatchWeaponKe(38, g_origW38, want, 2400, 880, 580);
    // T-72B1 / T-72M1 125mm APDS: realistic 3BM22/26 retention (2200m, 620->380mm KE)
    PatchWeaponKe(39, g_origW39, want, 2200, 620, 380);
    g_tablesEnhanced = want;
    LogPrintf("[COMBAT-AI] Ballistics tables %s (T-80/90 APFSDS=%d->%d@%dm, T-72 APDS=%d->%d@%dm)\n",
              want ? "ENHANCED" : "STOCK",
              want ? 880 : g_origW38.keClose, want ? 580 : g_origW38.keFar, want ? 2400 : g_origW38.maxRange / 256,
              want ? 620 : g_origW39.keClose, want ? 380 : g_origW39.keFar, want ? 2200 : g_origW39.maxRange / 256);
}

void CombatAIOnMissionStart() {
    g_heloShotsSinceRetreat.clear();
    CombatAIApplyTables();
    int32_t skyPreset = mem<int32_t>(addr::g_SkyPreset);
    bool isNight      = (mem<int32_t>(addr::g_WorldNight) != 0);
    float fogStart    = mem<float>(addr::g_SkyFogStart);
    float lv          = combat_ai::OpforLowVisFactor(skyPreset, isNight, fogStart);
    LogPrintf("[COMBAT-AI] Mission visibility: skyPreset=%d night=%d fogStart=%.0fm -> OPFOR low-vis=%.2f\n",
              skyPreset, isNight ? 1 : 0, fogStart, lv);
}

void CombatAIInstallHooks() {
    int selOk = InstallCallVerified(kHeloAcquireSelectSite, kSelectBestWeapon,
                                    reinterpret_cast<void*>(&Hook_SelectBestWeaponHeloAcquire)) ? 1 : 0;
    for (uint32_t site : kSelectWeaponSites) {
        selOk += InstallCallVerified(site, kSelectBestWeapon, reinterpret_cast<void*>(&Hook_SelectBestWeapon)) ? 1 : 0;
    }
    bool heloOk = InstallCallVerified(kHeloRetreatSite, kHeloFindRetreat,
                                      reinterpret_cast<void*>(&Hook_HeloPostShotRetreat));
    int spotOk = 0;
    for (uint32_t site : kCanSpotSites) {
        spotOk += InstallCallVerified(site, kCanSpotTarget, reinterpret_cast<void*>(&Hook_CanSpotTarget)) ? 1 : 0;
    }
    CombatAIApplyTables();
    // Armor-deflection feedback moved to hit_feedback.cpp; AI FireWeapon night dispersion is chained
    // through gunnery.cpp's Hook_AiFireWeapon (which owns all 6 AI FireWeapon call sites).
    LogPrintf("[COMBAT-AI] Hooks installed: SelectBestWeapon=%d/5, HeloBurst=%s, NightOptics(spot=%d/3, fire=chained)\n",
              selOk, heloOk ? "OK" : "SKIP", spotOk);
}

} // namespace m1
