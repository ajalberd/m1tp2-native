#pragma once
#include "damage_model.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1 {

void CombatAIInstallHooks();
void CombatAIApplyTables();
void CombatAIOnMissionStart();
// Weapon table display name ("AT round" when unknown), e.g. for hit/deflection callouts.
void CombatAIWeaponName(int32_t wid, char* out, unsigned cap);
// Wraps AI FireWeapon(vehicle) calls from gunnery.cpp to apply OPFOR night/low-vis gunnery dispersion.
int32_t CombatAIWrapAiFireWeapon(void* shooterObj, int32_t(__cdecl* fireFn)(void*));

namespace combat_ai {

struct WeaponCandidate {
    int32_t id = -1;
    int32_t minRange = 0;   // world units (256 = 1m)
    int32_t maxRange = 0;
    int32_t keClose = 0;
    int32_t keFar = 0;
    int32_t cePen = 0;
    int32_t blast = 0;
    int32_t guidance = 0;   // 0=ballistic, 1=wire ATGM, 2=SAM, 3=laser/gun-launched ATGM, 4=radar, 5=F&F
    uint32_t targetMask = 0;
    int32_t ammo = 0;
    bool roof = false, tandem = false;
};

struct TargetArmorInfo {
    uint32_t flags = 0;     // target +0x30 (0x1000=heavy armor, 0x2000=soft/light, 0x0800=helo, 0x0400=jet)
    int32_t ke = 0;         // aspect armor KE
    int32_t ce = 0;         // aspect armor CE
    int32_t he = 0;         // aspect armor HE
    int32_t topKe = 0;      // top armor KE (used by elevated helos)
    int32_t topCe = 0;      // top armor CE (used by elevated helos)
    bool enhanced=false;
    int front=0, hullKeBlock=0, hullCeBlock=0, hullTandemBlock=0, roofCeBlock=0, kill=0;
    float oblique=1.f;
};

struct ShooterContext {
    uint32_t shooterId = 0;
    bool isOpforMbt = false;  // RED side + role == 1 (T-90E, T-80U, T-72B1, T-72M1)
    bool isHelo = false;      // objType == 9 (AH-64, AH-1W, Mi-24, Mi-28)
    bool isMoving = false;    // (vehData + 0xB4) & 4 (prevents guidance == 3 firing)
    int32_t dist = 0;         // 3D distance in world units (256 = 1m)
    bool allowOutOfRange = false; // helo target-acquire (0x405B01): pick effective weapon beyond maxRange so helo enters State 2 (close in)
};

// Deterministic 30/70 OPFOR MBT doctrine roll:
//  - ~30% Overwatch MBTs prefer standoff barrel ATGMs (AT-8/AT-11) at 1200-4000m when stationary
//  - ~70% Assault MBTs push & fight with 125mm APFSDS/APDS out to max main-gun range
inline bool IsOverwatchMbt(uint32_t shooterId) {
    uint32_t h = shooterId * 2654435761u;
    return ((h >> 16) % 100u) < 30u;
}

// Pure weapon selection logic (shared by runtime hook and unit tests).
// Fixes M1TP2's 1998 SelectBestWeapon (0x415AE0) fallback bug where non-penetrating slots
// fell through to the LAST in-range weapon (causing OPFOR MBTs and BMP-3s to shoot 12.7mm MG
// inside 1200m and spam barrel ATGMs beyond 1200m, and causing helos to skip ATGMs vs M1A2).
inline int32_t ChooseBestWeapon(const ShooterContext& sc,
                                const TargetArmorInfo& tgt,
                                const WeaponCandidate* slots,
                                int slotCount) {
    const bool overwatchMbt = sc.isOpforMbt && IsOverwatchMbt(sc.shooterId);
    const bool heavyArmor = (tgt.ke >= 220) || ((tgt.flags & 0x1000u) != 0 && tgt.ke >= 120);
    const float distM = static_cast<float>(sc.dist) / 256.0f;

    int32_t bestId = -1;
    int32_t bestScore = -1000000;

    for (int i = 0; i < slotCount; ++i) {
        const auto& w = slots[i];
        if (w.id < 0 || w.ammo <= 0) continue;
        if ((w.targetMask & tgt.flags) == 0) continue;
        if (w.guidance == 3 && sc.isMoving) continue;

        // Match stock range gating: missiles strict [minRange, maxRange], ballistic allows 1.25x fallback.
        // At helo acquire (0x405B01), allow out-of-range effective weapons so 0x405B62 puts the helo into
        // State 2 (push up toward target) instead of retreating in an infinite State 1 loop (fixes AH-1W TOW stall).
        if (sc.dist <= w.minRange) continue;
        bool strictlyInRange = (sc.dist < w.maxRange);
        bool extendedBallistic = (!strictlyInRange && w.guidance == 0 && sc.dist < (w.maxRange + (w.maxRange >> 2)));
        bool approachCandidate = (!strictlyInRange && !extendedBallistic && sc.allowOutOfRange);
        if (!strictlyInRange && !extendedBallistic && !approachCandidate) continue;

        // Compute effective KE at current distance
        int32_t keAtDist = 0;
        if (w.keClose > 0) {
            int32_t span = w.maxRange - w.minRange;
            if (span > 0) {
                int64_t drop = static_cast<int64_t>(w.keClose - w.keFar) * static_cast<int64_t>(sc.dist - w.minRange) / span;
                keAtDist = static_cast<int32_t>(w.keClose - drop);
                if (keAtDist < w.keFar) keAtDist = w.keFar;
            } else {
                keAtDist = w.keClose;
            }
        }

        // Helo ATGMs strike top/upper surfaces rather than vertical front glacis
        const bool isAtgm = (w.guidance == 1 || w.guidance == 3 || w.guidance == 5) && w.cePen >= 200;
        const bool isMainSabot = (w.guidance == 0 && w.keClose >= 300);
        const bool isMainHeat  = (w.guidance == 0 && w.cePen >= 250);
        const bool isAutoAp    = (w.guidance == 0 && w.keClose >= 70 && w.keClose < 300);
        const bool isLightMg   = (w.guidance == 0 && w.keClose < 70 && w.cePen < 80 && w.blast < 60);

        int32_t effArmKe = (sc.isHelo && isAtgm && tgt.topKe > 0) ? tgt.topKe : (tgt.ke > 0 ? tgt.ke : 1);
        int32_t effArmCe = (sc.isHelo && isAtgm && tgt.topCe > 0) ? tgt.topCe : (tgt.ce > 0 ? tgt.ce : 1);
        int32_t effArmHe = (tgt.he > 0 ? tgt.he : 1);

        bool model=tgt.enhanced && !sc.isHelo;
        if (model && w.roof) effArmCe=tgt.topCe;
        int32_t kePct = (keAtDist * 100) / (effArmKe + 1);
        int32_t cePct = (w.cePen * 100) / (effArmCe + 1);
        int32_t hePct = (w.blast * 100) / (effArmHe + 1);
        if (model) {
            float power=damage::kinetic(w.keClose,w.keFar,w.minRange,w.maxRange,sc.dist);
            kePct=int(power*100/(effArmKe+1)*tgt.oblique+.5f);
            cePct=int(w.cePen*100.f/(effArmCe+1)*(w.roof?1.f:tgt.oblique)+.5f);
        }
        int32_t penPct = kePct;
        if (cePct > penPct) penPct = cePct;
        if (hePct > penPct) penPct = hePct;

        // Don't make an out-of-ATGM helo push up toward heavy armor with ineffective cannon/MG.
        if (approachCandidate && penPct < 60 && !(sc.isHelo && isAtgm)) continue;

        int32_t score = 0;
        if (strictlyInRange) score += 2000;
        else if (extendedBallistic) score += 400; // extended 1.25x ballistic fallback only if nothing strictly in range
        else score -= 400; // out-of-range approach weapon (only when nothing is already in range)

        // Base lethality score (clamped so 1200% overkill doesn't drown out doctrine preferences)
        int32_t cappedPen = penPct > 180 ? 180 : penPct;
        score += cappedPen * 12;
        if (penPct > 100) score += 700;      // full penetration
        else if (penPct > 80) score += 320;  // subsystem damage / partial pen

        if (heavyArmor) {
            if (sc.isHelo) {
                // Helos strongly prefer ATGMs (Hellfire / AT-5 / AT-9) against armored targets
                if (isAtgm) score += 1600;
                else if (isAutoAp) score += 350;
                else if (isLightMg) score -= 1800;
            } else if (sc.isOpforMbt) {
                if (overwatchMbt) {
                    // 30% Overwatch MBTs: lob barrel ATGMs at 1200-4000m when stationary;
                    // switch to 125mm APFSDS inside 1200m or while moving
                    if (isAtgm && distM >= 1200.0f) score += 1500;
                    else if (isMainSabot) score += (distM < 1200.0f ? 1600 : 1050);
                    else if (isMainHeat) score += 650;
                } else {
                    // 70% Assault MBTs: push & fight with 125mm APFSDS inside main-gun range;
                    // only use barrel ATGM at long standoff (>2100m) or if sabot is empty
                    if (isMainSabot && strictlyInRange) score += 1700;
                    else if (isAtgm) score += (distM > 2100.0f ? 1400 : 750);
                    else if (isMainHeat && strictlyInRange) score += 800;
                }
                if (isLightMg) score -= 2500; // NEVER downgrade to 12.7mm DShK / COAX vs MBT!
            } else {
                // Blue MBTs, IFVs (BMP-1/2/3, M2A3), TDs (BRDM-3, M-901, LAV-AT)
                if (isMainSabot) score += 1500;
                else if (isAtgm) score += 1450;
                else if (isMainHeat) score += 900;
                else if (isAutoAp) score += 650;
                else if (isLightMg) score -= 2200;
            }
        } else {
            // Soft / light targets (trucks, SAMs, APCs, infantry, helos): save ATGMs, use cannon/MG/HEAT/HE
            if (isAtgm) score -= 600;
            if (isLightMg && tgt.ke <= 30) score += 450;
            if (w.blast >= 40 && tgt.ke <= 60) score += 400;
            if (isAutoAp || isMainHeat) score += 300;
        }

        if (model && (w.keClose || w.cePen)) {
            // Replace the stock step bonuses with an estimate using the visible
            // face and factory armor. AI cannot see the target's hidden wear.
            int block=w.roof ? tgt.roofCeBlock : kePct>=cePct ? tgt.hullKeBlock :
                      w.tandem ? tgt.hullTandemBlock : tgt.hullCeBlock;
            int pen=std::max(kePct,cePct);
            auto type=damage::effect(w.id,tgt.front,tgt.ke);
            int lethality=damage::postPenetration(damage::lethalChance(tgt.kill,pen),type);
            int chance=damage::chance(pen,88,112)*(100-block)/100;
            score-=cappedPen*12+(penPct>100?700:penPct>80?320:0);
            score+=chance*(22+lethality/2)+damage::chance(penPct,70,90)*5;
            if (w.id==25) {
                // Four STAFF rounds on an Abrams. Save the last one for a
                // difficult shot, while still permitting it as a fallback.
                score+=tgt.front>=220 ? 850 : -2400;
                if (distM<1800) score-=700;
                if (w.ammo==1) score-=550;
            }
            if (type==damage::Effect::Multipurpose) score+=180;
        }
        if (score > bestScore) {
            bestScore = score;
            bestId = w.id;
        }
    }

    return bestId;
}

// ============================================================================
// Night / Low-Visibility Optics & Long-Range Gunnery Degradation for OPFOR AI
// ============================================================================
// Blue forces (M1A2, M2A3, AH-64, AH-1W) carry Gen-2 FLIR thermal sights.
// 1990s OPFOR ground vehicles (T-72/T-80/T-90, BMP, BTR, BRDM, infantry) rely on
// passive image-intensifiers / optical sights, severely degrading spotting and gunnery
// at night, deep twilight, and sandstorms (while radar ADA still tracks aircraft normally).
//
// M1TP2 encodes mission lighting via g_SkyPreset (0x46E954):
//   0..3 = clear daylight, 4..5 = overcast (fogStart < 4096),
//   6..7 = light dawn/dusk, 8..9 = deep twilight, 10 = full night (g_WorldNight=1),
//   11 = sandstorm / heavy dust.

inline float OpforLowVisFactor(int32_t skyPreset, bool isNightFlag, float fogStartM = 8192.0f) {
    if (isNightFlag || skyPreset == 10) return 1.0f;          // Full night
    if (skyPreset == 8 || skyPreset == 9) return 0.55f;       // Deep twilight (dusk / pre-dawn)
    if (skyPreset == 11) return 0.55f;                        // Heavy sandstorm / dust
    if (skyPreset == 6 || skyPreset == 7) return 0.25f;       // Bright dawn / dusk
    if (skyPreset == 5 && fogStartM < 4096.0f) return 0.25f;  // Heavy overcast / haze
    return 0.0f;                                              // Clear daylight
}

struct NightSpotContext {
    float lowVisFactor    = 0.f;   // 0=day, 0.25=dawn/overcast, 0.55=twilight/sandstorm, 1.0=full night
    bool  observerIsOpfor = false;
    bool  targetIsAir     = false;
    bool  targetMoving    = false;
    bool  targetJustFired = false; // recent muzzle flash extends night visibility
    bool  forceSpot       = false; // existing lock maintenance (+250m hysteresis)
    float distM           = 0.f;
};

inline float OpforNightSpotChance(const NightSpotContext& ctx) {
    float lv = std::clamp(ctx.lowVisFactor, 0.0f, 1.0f);
    if (lv <= 0.01f || !ctx.observerIsOpfor || ctx.targetIsAir) return 1.0f;

    // Interpolate optical ceilings smoothly between daylight (3400-4200m) and full night (950-1800m):
    //   Full night (1.00): 950m stationary, 1350m moving, 1800m muzzle flash; falloff starts @ 400m
    //   Twilight   (0.55): ~1680m stationary, ~2180m moving, ~2650m flash;   falloff starts @ 690m
    //   Dawn/Haze  (0.25): ~2550m stationary, ~3050m moving, ~3500m flash;   falloff starts @ 1050m
    float baseStat = 3400.0f - (3400.0f -  950.0f) * std::pow(lv, 0.72f);
    float baseMov  = 3800.0f - (3800.0f - 1350.0f) * std::pow(lv, 0.72f);
    float baseFire = 4200.0f - (4200.0f - 1800.0f) * std::pow(lv, 0.72f);

    float maxRangeM = baseStat;
    if (ctx.targetMoving)    maxRangeM = baseMov;
    if (ctx.targetJustFired) maxRangeM = baseFire;
    if (ctx.forceSpot)       maxRangeM += 250.0f; // hysteresis so existing lock doesn't flicker

    if (ctx.distM > maxRangeM) return 0.0f;

    float nearRangeM = 400.0f + (1.0f - lv) * 750.0f;
    if (ctx.distM <= nearRangeM) return 1.0f;

    float t = (ctx.distM - nearRangeM) / std::max(100.0f, maxRangeM - nearRangeM);
    float inv = 1.0f - t;
    if (ctx.forceSpot) {
        return 0.45f + 0.55f * inv;
    }
    return 0.05f + 0.95f * inv * inv * inv;
}

struct NightAimJitter {
    float yawHalfDeg   = 0.f; // +/- half-angle yaw scatter (degrees)
    float pitchHalfDeg = 0.f; // +/- half-angle pitch scatter (degrees)
    float rangeFracErr = 0.f; // +/- fractional range-estimation error
};

inline NightAimJitter OpforNightAimJitter(float lowVisFactor, bool shooterIsOpfor, bool isMissile, float distM) {
    NightAimJitter j{};
    float lv = std::clamp(lowVisFactor, 0.0f, 1.0f);
    float nearM = 350.0f + (1.0f - lv) * 550.0f; // 350m at full night, ~600m at twilight
    if (lv <= 0.01f || !shooterIsOpfor || distM <= nearM) return j;

    float t = std::clamp((distM - nearM) / 1450.0f, 0.0f, 1.5f); // 0 @ 350m, 1.0 @ 1800m (full night)
    float curve = t * (0.40f + 0.60f * t) * lv;
    if (isMissile) {
        j.yawHalfDeg   = 0.48f * curve;
        j.pitchHalfDeg = 0.34f * curve;
        j.rangeFracErr = 0.0f;
    } else {
        // Full night ballistic scatter:
        //   @1000m: ~+-0.26 deg yaw (~4.5m), +-0.14 deg pitch, +-7% range error
        //   @1500m: ~+-0.64 deg yaw (~17m),  +-0.35 deg pitch, +-16% range error
        //   @2000m: ~+-1.15 deg yaw (~40m),  +-0.63 deg pitch, +-26% range error
        j.yawHalfDeg   = 0.92f * curve;
        j.pitchHalfDeg = 0.50f * curve;
        j.rangeFracErr = 0.22f * curve;
    }
    return j;
}

} // namespace combat_ai
} // namespace m1
