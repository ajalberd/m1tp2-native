#pragma once
#include "damage_model.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1 {

void CombatAIInstallHooks();
void CombatAIApplyTables();
void CombatAIOnMissionStart();
void CombatAIOnFrame();
// Weapon table display name ("AT round" when unknown), e.g. for hit/deflection callouts.
void CombatAIWeaponName(int32_t wid, char* out, unsigned cap);
// Wraps AI FireWeapon(vehicle) calls from gunnery.cpp to apply OPFOR night/low-vis gunnery dispersion.
int32_t CombatAIWrapAiFireWeapon(void* shooterObj, int32_t(__cdecl* fireFn)(void*));

// The weapon a helicopter would use against this vehicle, at any range, or -1. It does not select it.
int CombatAIHeloWeapon(uint32_t helo, uint32_t targetId);
float CombatAIWeaponReach(int weapon); // metres
bool CombatAIGuided(int weapon);
float CombatAILowVis();                               // 0 by day, .55 in deep twilight, 1 at full night
bool CombatAIDark();                                  // night or deep twilight
bool CombatAISees(uint32_t observer, uint32_t target); // two vehicles, not ids
bool CombatAICanAnswer(uint32_t vehicle, uint32_t shooter);  // sees it and has a weapon that reaches it
void CombatAITrailSmoke(uint32_t vehicle);                   // one puff of engine smoke behind it
void CombatAISmoke(uint32_t vehicle);                        // pops a bank, if it has one left and did not just do so

namespace combat_ai {

// Vehicles built to shoot at aircraft: M5 ADV, Avenger, LAV-ADV, SA-3, ZPU-23, 2S6, ZSU-23/4, SA-13, SA-15.
inline constexpr bool IsAirDefense(int unit) {
    return unit == 3 || unit == 8 || unit == 11 || unit == 24 || unit == 26 || unit == 40 || unit == 41 || unit == 49 || unit == 50;
}
inline constexpr bool HasAirRadar(int unit) { return unit == 24 || unit == 40 || unit == 41 || unit == 50; }
// Ticks between two looks at an aircraft. The crew fires on the third, where the stock one took 11 s or more.
inline constexpr int AirDefenseScan(int unit, bool opfor = false) {
    return HasAirRadar(unit) ? (opfor ? 210 : 130) : (opfor ? 310 : 170);
}
// Percent of missiles that go home. The others pass wide, and flares still draw off the heat seekers.
inline constexpr int SamHitPercent(int weapon) {
    switch (weapon) {
        case 20: return 75;          // SA-15
        case 54: return 70;          // SA-19
        case 8: case 19: return 60;  // Stinger, SA-13
        case 21: return 50;          // SA-16
        default: return 0;           // not an anti-aircraft missile
    }
}
// Percent of the flares it notices that draw it off. A command-guided SA-19 has no seeker to fool.
inline constexpr bool RadarSam(int weapon) { return weapon == 20 || weapon == 54; }
inline constexpr int FlarePercent(int weapon) { return RadarSam(weapon) ? 0 : weapon == 8 ? 20 : weapon == 19 ? 30 : 50; }
// A low target crossing the seeker's line of sight is harder to follow. A hovering
// helicopter and a jet running straight at the launcher get no such benefit.
inline constexpr int BreakPenalty(bool jet, float height, float crossing, bool chaff) {
    if (crossing < (jet ? 25.f : 4.f)) return 0;
    return (height <= (jet ? 65.f : 16.f) ? 38 : 18) + (chaff ? 10 : 0);
}
inline constexpr bool SamGoesHome(uint32_t missileId, int weapon, int penalty = 0) {
    uint32_t h = missileId * 2654435761u;
    h = (h ^ (h >> 15)) * 2246822519u;
    return int((h ^ (h >> 13)) % 100) < SamHitPercent(weapon) - penalty;
}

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
    bool apache = false;
};

// Deterministic 30/70 OPFOR MBT doctrine roll:
//  - ~30% Overwatch MBTs prefer standoff barrel ATGMs (AT-8/AT-11) at 1200-4000m when stationary
//  - ~70% Assault MBTs push & fight with 125mm APFSDS/APDS out to max main-gun range
inline bool IsOverwatchMbt(uint32_t shooterId) {
    uint32_t h = shooterId * 2654435761u;
    return ((h >> 16) % 100u) < 30u;
}

// Pure weapon selection logic (shared by runtime hook and unit tests).
inline constexpr float kStaffRangeM = 2000;
// Fixes M1TP2's 1998 SelectBestWeapon (0x415AE0) fallback bug where non-penetrating slots
// fell through to the LAST in-range weapon (causing OPFOR MBTs and BMP-3s to shoot 12.7mm MG
// inside 1200m and spam barrel ATGMs beyond 1200m, and causing helos to skip ATGMs vs M1A2).
inline int32_t ChooseBestWeapon(const ShooterContext& sc,
                                const TargetArmorInfo& tgt,
                                const WeaponCandidate* slots,
                                int slotCount, int32_t* scores = nullptr) {
    const bool overwatchMbt = sc.isOpforMbt && IsOverwatchMbt(sc.shooterId);
    const bool heavyArmor = (tgt.ke >= 220) || ((tgt.flags & 0x1000u) != 0 && tgt.ke >= 120);
    const float distM = static_cast<float>(sc.dist) / 256.0f;

    int32_t bestId = -1;
    int32_t bestScore = -1000000;

    for (int i = 0; i < slotCount; ++i) {
        const auto& w = slots[i];
        if (w.id < 0 || w.ammo <= 0) continue;
        if ((w.targetMask & tgt.flags) == 0) continue;
        // The Apache can keep the laser on a target as it slows to a hover.
        if (w.guidance == 3 && sc.isMoving && !(sc.apache && w.id == 3)) continue;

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

        // Work down the racks from standoff range before closing for rockets or the chain gun.
        if (sc.apache && (w.id == 3 || w.id == 4)) score += 5000;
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
                // At long range it is the round of choice: it strikes the roof, whichever way the tank faces.
                if (distM>=kStaffRangeM && tgt.front>=220) score+=3000;
                else if (w.ammo==1) score-=550;
                if (distM<1800) score-=700;
            }
            if (type==damage::Effect::Multipurpose) score+=180;
        }
        if (scores) scores[i] = score;
        if (score > bestScore) {
            bestScore = score;
            bestId = w.id;
        }
    }

    return bestId;
}

// Crews look for the best round anew every second or two. Against a weaving tank the answer changes with its
// facing, and every change starts the loading again, so the gun was never ready. A round in the gun stays there
// for the same target, and shortly after any change, unless it is nearly useless against what they aim at.
inline constexpr int32_t kUselessRound = 4500, kBetterRound = 1200;
// Loading STAFF for a tank far away is worth the wait, and it then stays in the gun.
inline bool KeepsRound(int32_t loadedScore, int32_t bestScore, bool sameTarget, int32_t sinceChange, int loaded = 22, int best = 22) {
    const int32_t gap = bestScore - loadedScore;
    if (gap <= kBetterRound || (loaded == 25 && gap < kUselessRound)) return true;
    if (best == 25 && (sameTarget || sinceChange >= 1500)) return false;
    return gap < kUselessRound && sinceChange < (sameTarget ? 3000 : 1500);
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

// How far off a friendly vehicle may be and still put an enemy on the IVIS map. The stock game reported anything
// in clear view out to 8 km, so one tank on a rise or a helicopter marked targets far behind the front.
// Crews still see and engage at their own ranges.
inline constexpr float kGroundReportM = 3500.0f;
inline constexpr float kAirReportM    = 4000.0f;
inline constexpr float kScoutReportM  = 5500.0f;
inline bool ReportsToMap(bool observerIsAir, bool targetIsAir, float distM, int unit = -1) {
    const bool scout = unit == 55 || unit == 56 || unit == 59;
    return targetIsAir || distM <= (!observerIsAir ? kGroundReportM : scout ? kScoutReportM : kAirReportM);
}

// A gun lights up the night for kilometres. T-80U crews look for it and mark the place.
inline constexpr float kFlashRangeM = 2500.0f;

struct NightSpotContext {
    float lowVisFactor    = 0.f;   // 0=day, 0.25=dawn/overcast, 0.55=twilight/sandstorm, 1.0=full night
    bool  observerIsOpfor = false;
    bool  targetIsAir     = false;
    bool  targetMoving    = false;
    bool  targetJustFired = false; // recent muzzle flash extends night visibility
    bool  flashHunter     = false; // a T-80U crew marks a muzzle flash and keeps watching the place
    bool  forceSpot       = false; // existing lock maintenance (+250m hysteresis)
    float thermalM        = 0.f;   // reach of its thermal sight, 0 without one (ThermalReachM)
    float distM           = 0.f;
};

// The Mi-28 and Ka-36 look down from a clear height. The T-90's sight sees a parked tank about twice as far as the
// night sight of a T-72 does.
inline float ThermalReachM(int unit) { return unit == 67 || unit == 68 ? 3000.f : unit == 27 ? 1800.f : 0.f; }

inline constexpr int kFlashSeen = 1500; // ticks a crew remembers where a flash was. It looks about every four seconds, and laying the gun takes a few more.

inline float OpforNightSpotChance(const NightSpotContext& ctx) {
    float lv = std::clamp(ctx.lowVisFactor, 0.0f, 1.0f);
    if (lv <= 0.01f || !ctx.observerIsOpfor || ctx.targetIsAir) return 1.0f;

    // Interpolate optical ceilings smoothly between daylight (3400-4200m) and full night (950-1800m):
    //   Full night (1.00): 950m stationary, 1350m moving, 2300m muzzle flash; falloff starts @ 400m
    //   Twilight   (0.55): ~1800m stationary, ~2200m moving, ~2950m flash;   falloff starts @ 740m
    //   Dawn/Haze  (0.25): ~2500m stationary, ~2900m moving, ~3500m flash;   falloff starts @ 960m
    // A flash in the dark is hard to miss, so most crews notice it at their next look, and shoot at the place.
    float baseStat = 3400.0f - (3400.0f -  950.0f) * std::pow(lv, 0.72f);
    float baseMov  = 3800.0f - (3800.0f - 1350.0f) * std::pow(lv, 0.72f);
    float baseFire = 4200.0f - (4200.0f - 2300.0f) * std::pow(lv, 0.72f);

    float maxRangeM = baseStat;
    if (ctx.targetMoving)    maxRangeM = baseMov;
    if (ctx.targetJustFired) maxRangeM = baseFire;
    const bool flash = ctx.flashHunter && ctx.targetJustFired;
    if (flash) maxRangeM = std::max(maxRangeM, kFlashRangeM);
    if (ctx.thermalM > 0) {
        // Heat shows a tank whether it moves or not. Close to the limit it takes a few looks.
        const float reach = std::max(maxRangeM, ctx.thermalM + (ctx.targetJustFired ? 400.0f : 0.0f)) + (ctx.forceSpot ? 250.0f : 0.0f);
        return ctx.distM > reach ? 0.0f : ctx.distM <= reach * .75f ? 1.0f : .25f;
    }
    if (ctx.forceSpot)       maxRangeM += 250.0f; // hysteresis so existing lock doesn't flicker

    if (ctx.distM > maxRangeM) return 0.0f;

    float nearRangeM = 400.0f + (1.0f - lv) * 750.0f;
    if (ctx.distM <= nearRangeM) return 1.0f;

    float t = (ctx.distM - nearRangeM) / std::max(100.0f, maxRangeM - nearRangeM);
    float inv = 1.0f - t;
    if (ctx.forceSpot) {
        return flash ? 1.0f : std::max(ctx.targetJustFired ? 0.9f : 0.0f, 0.45f + 0.55f * inv);
    }
    return std::max(flash ? 0.25f + 0.75f * inv : 0.0f, std::max(ctx.targetJustFired ? 0.6f : 0.0f, 0.05f + 0.95f * inv * inv * inv));
}

// How far off a gunner aims in the dark, against one who has only the T-72's active infrared sight. The T-80U's sight
// is better, and the T-90 has a thermal one.
inline float NightSightError(int unit) { return unit == 27 ? .6f : unit == 28 ? .75f : 1.f; }

struct NightAimJitter {
    float yawHalfDeg   = 0.f; // +/- half-angle yaw scatter (degrees)
    float pitchHalfDeg = 0.f; // +/- half-angle pitch scatter (degrees)
    float rangeFracErr = 0.f; // +/- fractional range-estimation error
};

inline NightAimJitter OpforNightAimJitter(float lowVisFactor, bool shooterIsOpfor, bool isMissile, float distM) {
    NightAimJitter j{};
    float lv = std::clamp(lowVisFactor, 0.0f, 1.0f);
    float nearM = 200.0f + (1.0f - lv) * 700.0f; // 200m at full night, ~515m at twilight
    if (lv <= 0.01f || !shooterIsOpfor || distM <= nearM) return j;

    float t = std::clamp((distM - nearM) / 1450.0f, 0.0f, 1.5f); // 0 @ 200m, 1.0 @ 1650m (full night)
    float curve = 1.25f * t * (0.60f + 0.40f * t) * lv;
    if (isMissile) {
        j.yawHalfDeg   = 0.48f * curve;
        j.pitchHalfDeg = 0.34f * curve;
        j.rangeFracErr = 0.0f;
    } else {
        // Full night ballistic scatter:
        //   @ 600m: ~+-0.23 deg yaw (~2.4m), +-0.12 deg pitch, +-5% range error
        //   @1000m: ~+-0.52 deg yaw (~9m),   +-0.28 deg pitch, +-12% range error
        //   @1500m: ~+-0.99 deg yaw (~26m),  +-0.54 deg pitch, +-24% range error
        // A parked T-72 hits the side of a parked Abrams about 60% of the time at 800m
        // and 25% at 1000m, against 95% and 80% by day.
        j.yawHalfDeg   = 0.92f * curve;
        j.pitchHalfDeg = 0.50f * curve;
        j.rangeFracErr = 0.22f * curve;
    }
    return j;
}

// ============================================================================
// Historical FCS, Stabilization & Lead-Computer Aim Dispersion (Daytime + All)
// ============================================================================
// Stock 1998 M1TP2 AI gives every vehicle near-perfect laser lead and stabilization
// even while moving, crossing, or jinking. This models real FCS/stabilizer tiers
// across all 94 verified UnitTypeTable IDs (0x479A08).
enum class FcsTier : uint8_t {
    ModernFcs = 0, // M1A2, Challenger II, Leopard 2A5 (2-plane + full digital lead/cant/wind)
    Good2Plane,    // T-90E, T-80U, M2A3/M3A3, LAV-25, Warrior, Marder, 2S6
    Older2Plane,   // T-72B1, T-72M1, BMP-3, BMP-2, BTR-90 (older FCS / weaker move stab)
    RadarSpaag,    // ZSU-23/4 Shilka (RPK-2 analog lead, bouncy vs ground on the move)
    Indirect,      // SPG / mortar carriers firing direct-fire backup
    UnstabManual,  // BRDM-2, BTR-80, MT-LB, BMP-1, ZPU-23, HMMWV, M113, AAV-7 (no stab/lead!)
};

inline FcsTier ClassifyVehicleFcs(int32_t unitType) {
    switch (unitType) {
        case 0: case 51: case 53:
            return FcsTier::ModernFcs;
        case 1: case 2: case 9: case 27: case 28: case 40: case 52: case 54:
        case 80: case 81: case 89: case 91: // note: BMP-3/2 dismount variants below override where listed
            return (unitType == 80 || unitType == 81) ? FcsTier::Older2Plane : FcsTier::Good2Plane;
        case 29: case 30: case 31: case 32: case 34: case 83: case 86:
            return FcsTier::Older2Plane;
        case 41:
            return FcsTier::RadarSpaag;
        case 12: case 18: case 19: case 44: case 45:
            return FcsTier::Indirect;
        default:
            // BRDM-2 (39), BTR-80 (35,84), MT-LB (36,37,85), BMP-1 (33,82,87),
            // ZPU-23 (26), HMMWV (5,6,90), M113 (15,93), AAV-7 (14,92), etc.
            return FcsTier::UnstabManual;
    }
}

// The same class of fire control in a newer or older tank: T-90 against T-80U, T-72B1 against T-72M1.
inline float FcsGrade(int unit) { return unit == 27 ? .92f : unit == 29 ? .86f : unit == 30 ? .93f : 1.f; }
// Error of the lay by range, 1 at 1200 m. It used to grow in proportion out to 2200 m. As the target also looks smaller
// with range, a halted T-72 hit 88% at 1 km and 13% at 2 km.
inline float RangeErrorScale(float distM) {
    const float r = distM / 1200.f;
    return std::clamp(r > 1 ? 1 + (r - 1) * .5f : r, .35f, 1.85f);
}

// Error of the lead. Far away the sight turns more slowly to follow the same tank, and the gunner tracks it better.
inline float LeadErrorScale(float distM) {
    const float r = distM / 1200.f;
    return r > 1 ? 1 / (1 + (std::min(r, 2.5f) - 1) * .7f) : .55f + .45f * std::max(r, .35f);
}

struct FcsAimContext {
    int32_t unitType     = -1;
    int32_t objType      = 1;     // 1=ground vehicle, 9=helo, 14=aircraft
    int32_t guidance     = 0;     // 0=ballistic, 1=wire ATGM, 2=SAM, 3=laser/gun ATGM, 4=radar, 5=F&F
    float   distM        = 0.f;
    float   shooterMps   = 0.f;   // shooter ground speed (m/s)
    float   tgtCrossMps  = 0.f;   // target lateral velocity perpendicular to LOS (m/s)
    float   tgtAccelMps2 = 0.f;   // target velocity change rate (jinking/braking/turning)
    bool    atAircraft   = false;
};

// Pure daytime FCS / stabilization / lead dispersion (1-sigma Gaussian angular spread in degrees).
inline NightAimJitter VehicleFcsAimJitter(const FcsAimContext& ctx) {
    NightAimJitter j{};
    if (ctx.objType != 1 || ctx.distM < 25.f) return j;
    // Leave SAMs, radar missiles, and F&F missiles untouched.
    if (ctx.guidance == 2 || ctx.guidance == 4 || ctx.guidance == 5) return j;

    FcsTier tier = ClassifyVehicleFcs(ctx.unitType);
    // Wire/SALOS ATGMs guide in flight; only penalize unstabilized/older platforms firing on the move.
    if (ctx.guidance == 1 || ctx.guidance == 3) {
        if (ctx.shooterMps > 1.5f && (tier == FcsTier::UnstabManual || tier == FcsTier::Older2Plane)) {
            float m = std::clamp(ctx.shooterMps / 8.0f, 0.25f, 1.8f);
            float base = (tier == FcsTier::UnstabManual) ? 0.35f : 0.20f;
            j.yawHalfDeg   = base * m;
            j.pitchHalfDeg = base * 0.65f * m;
        }
        return j;
    }

    float statYaw = 0.f, statPitch = 0.f, statRng = 0.f;
    float moveYaw = 0.f, movePitch = 0.f, moveRng = 0.f;
    float crossYaw = 0.f, crossPitch = 0.f, crossRng = 0.f;
    float jinkYaw = 0.f, jinkPitch = 0.f;

    switch (tier) {
        case FcsTier::ModernFcs:
            statYaw = 0.025f; statPitch = 0.018f; statRng = 0.012f;
            moveYaw = 0.055f; movePitch = 0.040f; moveRng = 0.015f;
            crossYaw = 0.035f; crossPitch = 0.018f; crossRng = 0.012f;
            jinkYaw = 0.085f; jinkPitch = 0.035f;
            break;
        case FcsTier::Good2Plane:
            statYaw = 0.050f; statPitch = 0.035f; statRng = 0.025f;
            moveYaw = 0.140f; movePitch = 0.100f; moveRng = 0.035f;
            crossYaw = 0.095f; crossPitch = 0.045f; crossRng = 0.025f;
            jinkYaw = 0.150f; jinkPitch = 0.060f;
            break;
        case FcsTier::Older2Plane:
            // T-72B1/T-72M1 (1A40/2E28M): calibrated 1-sigma spread.
            // @1200m vs M1A2 (front ~1.8m half-w, side ~4.0m half-w, height ~1.2m half-h):
            //   static vs static:  ~0.08/0.06 deg (~1.7m/1.3m) -> ~45-55% hit rate
            //   static vs cross:   ~0.30/0.16 deg (~6.3m/3.3m) -> ~22-28% hit rate
            //   static vs jink:    ~0.58/0.27 deg (~12m/5.6m)  -> ~8-14% hit rate
            statYaw = 0.080f; statPitch = 0.060f; statRng = 0.045f;
            moveYaw = 0.300f; movePitch = 0.220f; moveRng = 0.070f;
            crossYaw = 0.220f; crossPitch = 0.095f; crossRng = 0.055f;
            jinkYaw = 0.280f; jinkPitch = 0.110f;
            break;
        case FcsTier::RadarSpaag:
            statYaw = 0.110f; statPitch = 0.080f; statRng = 0.045f;
            moveYaw = 0.260f; movePitch = 0.180f; moveRng = 0.055f;
            crossYaw = 0.130f; crossPitch = 0.065f; crossRng = 0.035f;
            jinkYaw = 0.200f; jinkPitch = 0.080f;
            break;
        case FcsTier::Indirect:
            statYaw = 0.180f; statPitch = 0.120f; statRng = 0.065f;
            moveYaw = 0.500f; movePitch = 0.320f; moveRng = 0.085f;
            crossYaw = 0.250f; crossPitch = 0.100f; crossRng = 0.060f;
            jinkYaw = 0.300f; jinkPitch = 0.110f;
            break;
        case FcsTier::UnstabManual:
        default:
            // BRDM-2, BTR-80, BMP-1, ZPU-23, HMMWV, M113: NO stabilizer, NO lead computer!
            statYaw = 0.160f; statPitch = 0.110f; statRng = 0.070f;
            moveYaw = 0.700f; movePitch = 0.450f; moveRng = 0.110f;
            crossYaw = 0.380f; crossPitch = 0.160f; crossRng = 0.080f;
            jinkYaw = 0.380f; jinkPitch = 0.140f;
            break;
    }

    // The T-72's stabilizer holds the gun better than that of a BMP or BTR.
    if (ctx.unitType == 29 || ctx.unitType == 30) moveYaw = .22f, movePitch = .16f;

    // Distance factor scales range-estimation / manual lead errors without erasing close-range stabilizer bounce.
    float distScale = RangeErrorScale(ctx.distM);
    const float leadScale = LeadErrorScale(ctx.distM);
    // Shooter moving factor (smooth ramp above 1 m/s; normalized at ~8 m/s = ~29 km/h).
    float moveF = (ctx.shooterMps > 1.0f) ? std::clamp((ctx.shooterMps - 0.5f) / 7.5f, 0.15f, 1.9f) : 0.0f;
    // Target lateral crossing factor (normalized at ~8 m/s).
    float crossF = (ctx.tgtCrossMps > 1.0f) ? std::clamp((ctx.tgtCrossMps - 0.5f) / 7.5f, 0.15f, 1.9f) : 0.0f;
    // Target maneuvering/acceleration factor (turning, braking, accelerating; normalized at ~2.5 m/s^2).
    float jinkF = (ctx.tgtAccelMps2 > 0.5f) ? std::clamp((ctx.tgtAccelMps2 - 0.3f) / 2.2f, 0.10f, 1.8f) : 0.0f;

    j.yawHalfDeg   = statYaw * distScale + moveYaw * moveF + crossYaw * crossF * leadScale
                   + jinkYaw * jinkF * (0.55f + 0.45f * distScale);
    j.pitchHalfDeg = statPitch * distScale + movePitch * moveF + crossPitch * crossF * leadScale
                   + jinkPitch * jinkF * (0.55f + 0.45f * distScale);
    j.rangeFracErr = statRng * distScale + moveRng * moveF + crossRng * crossF * std::min(distScale, leadScale);

    const float grade = FcsGrade(ctx.unitType);
    j.yawHalfDeg *= grade;
    j.pitchHalfDeg *= grade;
    j.rangeFracErr *= grade;

    j.yawHalfDeg   = std::min(j.yawHalfDeg, 2.5f);
    j.pitchHalfDeg = std::min(j.pitchHalfDeg, 1.5f);
    j.rangeFracErr = std::min(j.rangeFracErr, 0.30f);
    // The radar on a 2S6 or a ZSU-23/4 tracks aircraft, not tanks.
    if (ctx.atAircraft && HasAirRadar(ctx.unitType)) {
        j.yawHalfDeg *= .4f;
        j.pitchHalfDeg *= .4f;
        j.rangeFracErr *= .3f;
    }
    return j;
}

// A tank gunner watches where his round goes and corrects the next one. What he has learned fades
// while either tank moves sideways, and is gone with a new target or after a minute.
struct Ranging {
    uint32_t target = 0;
    int last = 0, rounds = 0;
    float learned = 0, x = 0, z = 0; // x and z: target relative to the gun at the last shot
    static constexpr int forgets = 6000;
    static constexpr float perShot = .35f;
    void lay(uint32_t id, int now, float dx, float dz) { // before each shot
        if (id != target || now < last || now - last > forgets) *this = {id, now};
        else { // closing in along the line of fire spoils nothing
            const float aside = std::abs(x * dz - z * dx) / std::max(std::hypot(dx, dz), 1.f);
            learned *= std::clamp(1.f - aside / 200.f, .3f, 1.f);
        }
        x = dx; z = dz;
    }
    void fired(int now) { last = now; ++rounds; learned += (1 - learned) * perShot; }
    // Share of the usual error that is left. In the dark he sees less of the splash.
    // On the move most of the error is the ride, five times that of a halted tank, so there is more to correct.
    // A modern stabilizer leaves less of that.
    float error(float lowVis, float shooterMps = 0, bool modern = false) const {
        const float driving = std::clamp((shooterMps - 1.f) / 4.f, 0.f, 1.f);
        return 1 - (.5f + (modern ? 0.f : .15f) * driving - .25f * lowVis) * learned;
    }
};
// At night our crews notice a warm spot out to 2.8 km for certain. Past 4 km there is nothing to see in the thermal picture.
// A shot gives it away 400 m further. Whether they fire is another matter (WorthFiring).
inline float AllyNightSpotChance(float distM, bool justFired, bool tracks) {
    const float t = std::clamp((distM - (justFired ? 400.f : 0.f) - (tracks ? 200.f : 0.f) - 2800.f) / 1200.f, 0.f, 1.f);
    return (1 - t) * (1 - t);
}
// Chance that a round laid with these errors (degrees, one sigma) meets a tank seen from the front.
inline float HitChance(float distM, float yawDeg, float pitchDeg) {
    const auto within = [&](float half, float deg) {
        const float s = deg * .0174532925f * distM;
        return s <= 0 ? 1.f : std::erf(half / (s * 1.41421356f));
    };
    return within(1.8f, yawDeg) * within(1.1f, pitchDeg);
}
// Our tanks save their rounds for shots that are likely to hit. Under fire they take poorer ones.
inline constexpr float kWorthFiring = .35f, kWorthFiringBack = .15f;
inline bool WorthFiring(float chance, bool underFire) { return chance >= (underFire ? kWorthFiringBack : kWorthFiring); }
// Whether the line from a to b passes through a circle.
inline bool LineMeets(float ax, float az, float bx, float bz, float x, float z, float radius) {
    const float dx = bx - ax, dz = bz - az, n = dx * dx + dz * dz;
    const float t = n > 0 ? std::clamp(((x - ax) * dx + (z - az) * dz) / n, 0.f, 1.f) : 0.f;
    return std::hypot(ax + dx * t - x, az + dz * t - z) < radius;
}
// Our crews aim through the same coarse thermal picture as the player. Out to 1.2 km a tank fills enough of it, at
// 2 km they lay about 0.7 m off its middle and at 3 km 2 m, half as much again in the dark. Degrees, one sigma.
inline float ThermalAimError(float distM, bool dark) {
    return .025f * std::clamp((distM - 1200.f) / 1000.f, 0.f, 2.f) * (dark ? 1.5f : 1.f);
}
inline bool TankGun(int weapon) { return (weapon >= 38 && weapon <= 40) || (weapon >= 22 && weapon <= 27); } // 125 and 120 mm

// One in ten missiles from a tank gun (AT-8, AT-11) loses the beam and passes beside its target. By the missile's
// number, so that both PCs of a LAN battle agree. Returns meters to the side, 0 for a good one.
inline float StrayMissileM(int weapon, uint32_t id) {
    if (weapon != 15 && weapon != 18) return 0;
    id ^= id >> 16; id *= 0x85EBCA6Bu; id ^= id >> 13; id *= 0xC2B2AE35u; id ^= id >> 16;
    return id % 10 ? 0.f : (id >> 8) & 1 ? 7.f : -7.f;
}

// In-flight SACLOS wire / beam-riding ATGM steering drift (degrees).
// Stationary targets stay deadly (0 drift); fast-crossing or jinking targets pull
// the missile smoothly off-center so moving & changing direction actually dodges ATGMs.
inline float AtgmSteerDriftDeg(float crossMps, float accelMps2, float distM, float phaseRad) {
    if (distM < 30.f) return 0.f;
    if (crossMps < 2.5f && accelMps2 < 0.6f) return 0.f;
    float crossAmp = (crossMps >= 2.5f)
        ? std::clamp((crossMps - 2.0f) / 10.0f, 0.0f, 1.8f) * 0.45f : 0.0f;
    float jinkAmp  = (accelMps2 >= 0.6f)
        ? std::clamp((accelMps2 - 0.5f) / 2.5f, 0.0f, 2.0f) * 0.65f : 0.0f;
    float distF = std::clamp(distM / 1200.0f, 0.35f, 1.35f);
    float amp = std::min((crossAmp + jinkAmp) * distF, 2.5f);
    // Smooth weave + constant bias term so jinking actually breaks terminal hit locks.
    return amp * (0.55f * std::sin(phaseRad) + 0.45f * std::cos(phaseRad * 0.57f));
}

} // namespace combat_ai
} // namespace m1
