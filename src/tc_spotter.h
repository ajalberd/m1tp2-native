#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace m1::tc_spotter {

// Commander (TC) spotter lines. PHRASE.txt documents the game's own crew clips: V2 loader, V3 gunner, V4 TC.
// Whatever the TC really recorded is spliced from Game\speech at load time ("V4017+V4019"); only words he
// never said ("Steady", "On", "Over", "Short") are drop-in files under <gameRoot>\Sound\tc_spotter\.
// Missing files are silent: the state machine and the log carry on.
enum class Cue : uint8_t {
    None = 0,
    Target,        // fire command: "Gunner, sabot, tank!"
    TraverseLeft,
    TraverseRight,
    Steady,
    On,
    Identified,    // gunner: "Identified tank!"
    Over,
    Short,
    Kill,          // gunner "Target!", commander "Cease fire"
    Burning,       // gunner: the target is on fire but not finished
    Remind,        // native M1TP2 crew clock-direction reminder ("Tank, right front!")
};

inline const char* cueLabel(Cue c) {
    switch (c) {
        case Cue::Target:        return "FIRE COMMAND";
        case Cue::TraverseLeft:  return "TRAVERSE LEFT";
        case Cue::TraverseRight: return "TRAVERSE RIGHT";
        case Cue::Steady:        return "STEADY";
        case Cue::On:            return "ON!";
        case Cue::Identified:    return "IDENTIFIED!";
        case Cue::Over:          return "OVER";
        case Cue::Short:         return "SHORT";
        case Cue::Kill:          return "TARGET, CEASE FIRE";
        case Cue::Burning:       return "BURNING";
        case Cue::Remind:        return "REMIND";
        default:                 return "";
    }
}

// Main-gun natures the TC can name, in the order of his clips V4002..V4005.
enum class Round : int8_t { None = -1, Sabot = 0, Heat, Mpat, Staff };

inline Round roundOf(int32_t weapon) { // rows of the weapon table at 0x46AE38
    switch (weapon) {
        case 22: case 26: return Round::Sabot;
        case 23: case 27: return Round::Heat;
        case 24:          return Round::Mpat;
        case 25:          return Round::Staff;
        default:          return Round::None;
    }
}

// The round to call for a target: what is selected when it suits, else the best one still carried.
// type is TGTTYPE from 0x416A60: 0 troops, 1 tank, 2 BMP, 3 vehicle, 4 aircraft, 5 helo.
inline Round pickRound(int32_t type, Round selected, uint32_t carriedMask) {
    static constexpr Round kTank[4]  = { Round::Sabot, Round::Staff, Round::Heat, Round::Mpat };
    static constexpr Round kLight[4] = { Round::Heat, Round::Mpat, Round::Sabot, Round::Staff };
    static constexpr Round kAir[4]   = { Round::Mpat, Round::Heat, Round::Sabot, Round::Staff };
    const Round* order = type == 1 ? kTank : type >= 4 ? kAir : kLight;
    int suitable = type >= 4 ? 1 : 2;
    for (int i = 0; i < suitable; ++i)
        if (selected != Round::None && order[i] == selected) return selected;
    for (int i = 0; i < 4; ++i)
        if (carriedMask & (1u << static_cast<int>(order[i]))) return order[i];
    return Round::None;
}

// Clip spec for SpatialAudioPlayVoiceFile: "a+b+c" names stock Game\speech clips, "x.wav" a drop-in file.
inline std::string cueClip(Cue c, int32_t type = -1, Round round = Round::None) {
    static constexpr const char* kTcRound[4]    = { "V4002", "V4003", "V4004", "V4005" };
    static constexpr const char* kTcType[6]     = { "V4010", "V4007", "V4008", "V4009", "V4011B", "V4011" };
    static constexpr const char* kGunnerType[6] = { "V3002", "V3003", "V3004", "V3005A", "V3005B", "V3005C" };
    int t = type >= 0 && type < 6 ? type : 3;
    switch (c) {
        case Cue::Target: {
            std::string s = "V4001"; // "Gunner"
            if (round != Round::None) s += std::string("+") + kTcRound[static_cast<int>(round)];
            return s + "+" + kTcType[t];
        }
        case Cue::TraverseLeft:  return "V4017+V4019";
        case Cue::TraverseRight: return "V4017+V4018";
        case Cue::Steady:        return "steady.wav";
        case Cue::On:            return "on.wav";
        case Cue::Identified:    return std::string("V3001+") + kGunnerType[t];
        case Cue::Over:          return "over.wav";
        case Cue::Short:         return "short.wav";
        case Cue::Kill:          return "target_cease.wav";
        case Cue::Burning:       return "burning.wav";
        default:                 return {};
    }
}

// Where a missed main-gun round landed, seen from the tank: x/z metres relative to the player.
// Only line misses are called; one that went wide to either side is not an elevation error.
inline Cue observeMiss(float impactX, float impactZ, float targetX, float targetZ) {
    float reach = std::sqrt(impactX * impactX + impactZ * impactZ);
    float range = std::sqrt(targetX * targetX + targetZ * targetZ);
    if (reach < 1.f || range < 50.f) return Cue::None;
    float along   = (impactX * targetX + impactZ * targetZ) / range - range;
    float lateral = std::fabs(impactX * targetZ - impactZ * targetX) / reach; // target to line of fire
    if (lateral > std::max(8.f, range * 0.01f)) return Cue::None;
    if (along > 8.f)  return Cue::Over;
    if (along < -8.f) return Cue::Short;
    return Cue::None;
}

inline float wrapDeg180(float deg) {
    while (deg > 180.f)  deg -= 360.f;
    while (deg < -180.f) deg += 360.f;
    return deg;
}

// Target classification based on verified M1TP2 UnitTypeTable IDs (0x479A08).
enum class TargetClass : uint8_t {
    Soft = 0,
    LightApc,
    Artillery,
    AirDefense,
    Ifv,
    AirThreat,
    Atgm,
    Mbt,
};

inline const char* classLabel(TargetClass c) {
    switch (c) {
        case TargetClass::Mbt:        return "TANK";
        case TargetClass::Atgm:       return "ATGM";
        case TargetClass::AirThreat:  return "AIR";
        case TargetClass::Ifv:        return "IFV";
        case TargetClass::AirDefense: return "AD";
        case TargetClass::Artillery:  return "ARTY";
        case TargetClass::LightApc:   return "APC";
        default:                      return "VEHICLE";
    }
}

inline TargetClass classifyUnit(int32_t unitType, int32_t objType) {
    if (objType == 9) {
        // Attack helos (AH-64A/D, RAH-66, AH-1W, Mi-24F, Mi-28, Ka-36) vs scouts/transports.
        switch (unitType) {
            case 55: case 56: case 57: case 58:
            case 66: case 67: case 68:
                return TargetClass::AirThreat;
            default:
                return TargetClass::Soft;
        }
    }
    if (objType == 14) {
        // Attack jets (A-10, AV-8B, SU-25) vs UAV (65).
        return (unitType == 62 || unitType == 63 || unitType == 70)
            ? TargetClass::AirThreat : TargetClass::Soft;
    }
    switch (unitType) {
        // Main battle tanks (both sides)
        case 0: case 27: case 28: case 29: case 30: case 51: case 53:
            return TargetClass::Mbt;
        // Dedicated ATGM carriers / tank destroyers
        case 7: case 10: case 16: case 38:
            return TargetClass::Atgm;
        // IFVs (autocannon / ATGM-armed infantry fighting vehicles)
        case 1: case 2: case 9: case 31: case 32: case 33: case 34:
        case 52: case 54:
        case 80: case 81: case 82: case 83: case 86: case 87: case 89: case 91:
            return TargetClass::Ifv;
        // Air defense (SPAAG / SAM launchers)
        case 3: case 8: case 11: case 24: case 26: case 40: case 41: case 49: case 50:
            return TargetClass::AirDefense;
        // Artillery / MLRS / SRBM
        case 12: case 18: case 19: case 20: case 44: case 45: case 46: case 47: case 48:
            return TargetClass::Artillery;
        // Light APCs & gun-armed recon
        case 5: case 6: case 14: case 15: case 35: case 36: case 39:
        case 84: case 85: case 90: case 92: case 93:
            return TargetClass::LightApc;
        // Unarmed trucks, fuelers, TOCs, radars, practice hull (88)
        default:
            return TargetClass::Soft;
    }
}

inline float baseThreatScore(int32_t unitType, int32_t objType) {
    TargetClass cls = classifyUnit(unitType, objType);
    switch (cls) {
        case TargetClass::Mbt:
            // Modern/heavy MBTs slightly outrank older hulls.
            if (unitType == 27 || unitType == 0 || unitType == 51 || unitType == 53) return 118.f; // T-90E / M1A2 / Ch.II / Leo 2A5
            if (unitType == 28) return 112.f; // T-80U
            if (unitType == 29) return 106.f; // T-72B1
            return 100.f;                     // T-72M1
        case TargetClass::Atgm:       return 96.f;
        case TargetClass::AirThreat:  return (objType == 9) ? 94.f : 86.f;
        case TargetClass::Ifv:
            if (unitType == 31 || unitType == 80 || unitType == 1 || unitType == 2 ||
                unitType == 52 || unitType == 54 || unitType == 89) return 82.f; // BMP-3 / Bradley / Warrior / Marder
            if (unitType == 32 || unitType == 81 || unitType == 86 ||
                unitType == 34 || unitType == 83 || unitType == 9 || unitType == 91) return 76.f; // BMP-2 / BTR-90 / LAV-25
            return 68.f; // BMP-1
        case TargetClass::AirDefense: return (unitType == 40 || unitType == 41) ? 54.f : 44.f;
        case TargetClass::Artillery:  return 44.f;
        case TargetClass::LightApc:   return (unitType == 39) ? 36.f : 32.f;
        default:                      return 14.f;
    }
}

struct Candidate {
    uint32_t id                = 0;
    int32_t  unitType          = -1;
    int32_t  objType           = 0;
    float    distM             = 0.f;
    float    yawErrDeg         = 0.f;
    float    pitchErrDeg       = 0.f;
    uint32_t dmgFlags          = 0;     // TankData+0xB4
    bool     targetingPlayer   = false;
    bool     targetingFriendly = false;
};

// Higher score = higher priority target for the TC to call out.
inline float threatScore(const Candidate& c, uint32_t currentTargetId) {
    float s = baseThreatScore(c.unitType, c.objType);
    // Most hostile first: actively targeting you > targeting a wingman.
    if (c.targetingPlayer)        s += 45.f;
    else if (c.targetingFriendly) s += 15.f;
    // Closer targets are more urgent; very far targets gently taper down.
    float rangeFactor = std::clamp((2600.f - c.distM) / 2600.f, -0.35f, 1.0f);
    s += rangeFactor * 35.f;
    // Slightly favor targets nearer the turret's current line of sight.
    float absYaw = std::fabs(c.yawErrDeg);
    if (absYaw < 90.f) s += (1.f - absYaw / 90.f) * 8.f;
    // Crippled optics/FCS reduce immediate lethality more than mobility damage.
    if (c.dmgFlags & 0x7Cu)      s -= 15.f;
    else if (c.dmgFlags & 0x03u) s -= 6.f;
    // Sticky hysteresis prevents rapid flip-flopping between similar threats.
    if (currentTargetId != 0 && c.id == currentTargetId) s += 24.f;
    return s;
}

inline constexpr float kEngagingDeg = 8.0f;

// True when the gunner's sight is already laid on a meaningful combat threat.
inline bool isSightOnThreat(const Candidate& c) {
    if (std::fabs(c.yawErrDeg) > kEngagingDeg || std::fabs(c.pitchErrDeg) > 10.0f) return false;
    TargetClass cls = classifyUnit(c.unitType, c.objType);
    return (cls >= TargetClass::AirDefense) || c.targetingPlayer || c.targetingFriendly;
}

// Picks the TC's priority target. If the gunner already has their sight on a visible combat threat,
// keep focus on THAT target (never yank them off onto an equal-value tank).
inline int chooseTargetIndex(const Candidate* cands, int count, uint32_t currentTargetId, float& outScore) {
    int bestEng = -1;
    float bestEngYaw = 1e9f, bestEngScore = -1e9f;
    int bestIdx = -1;
    float bestScore = -1e9f;

    for (int i = 0; i < count; ++i) {
        float sc = threatScore(cands[i], currentTargetId);
        if (sc > bestScore) { bestScore = sc; bestIdx = i; }
        if (isSightOnThreat(cands[i])) {
            float ay = std::fabs(cands[i].yawErrDeg);
            if (ay + 0.5f < bestEngYaw || (std::fabs(ay - bestEngYaw) <= 0.5f && sc > bestEngScore)) {
                bestEngYaw = ay;
                bestEngScore = sc;
                bestEng = i;
            }
        }
    }
    if (bestEng >= 0) {
        outScore = bestEngScore;
        return bestEng;
    }
    outScore = bestScore;
    return bestIdx;
}

// Where the commander keeps watch. Shelter: the lid held low over his head, as crews do under artillery.
// Blind: buttoned up under shellfire with his thermal viewer stowed.
enum class Watch : uint8_t { Up, Shelter, Down, Blind };
inline const char* watchLabel(Watch w) {
    return w == Watch::Up ? "up" : w == Watch::Shelter ? "sheltering" : w == Watch::Down ? "down" : "down, viewer stowed";
}
// How much longer than usual he needs to notice a vehicle. offGun: degrees from where the gun points.
// lowVis: 0 = clear day, 1 = night. From the hatch he looks all around with his own eyes, which in the dark are good
// only close in. Inside he has a thermal viewer that sees as well at night but shows a small part of the ground at a
// time, and he spends most of it near the line of the gun. A vehicle that has just fired gives itself away.
inline float noticing(Watch w, float offGun, float distM, float lowVis, bool fired) {
    const float off = std::min(std::fabs(offGun), 180.f), dark = std::clamp(lowVis, 0.f, 1.f);
    float need;
    if (w == Watch::Up || w == Watch::Shelter) {
        const float day = w == Watch::Up ? .6f : 1.f;
        float night = day + 2.4f * std::clamp((distM - 300.f) / 900.f, 0.f, 1.f);
        if (off <= 30.f) night = std::min(night, 1.2f); // he can look through the gunner's sight
        need = day + (night - day) * dark;
    } else if (w == Watch::Down) {
        need = off <= 30.f ? 1.f : off <= 90.f ? 1.f + (off - 30.f) / 80.f : 1.75f + (off - 90.f) / 72.f;
    } else {
        need = (off <= 30.f ? 1.f : off <= 90.f ? 1.f + (off - 30.f) / 40.f : 2.5f + (off - 90.f) / 36.f) * (1.f + .5f * dark);
    }
    return fired ? std::min(need, 1.5f) : need;
}
// What others report he finds at once from the hatch while there is light, or when it is near the line of the gun.
inline bool findsReported(Watch w, float offGun, float distM, float lowVis) {
    return std::fabs(offGun) <= 45.f || ((w == Watch::Up || w == Watch::Shelter) && (lowVis < .5f || distM < 600.f));
}
// How fast he passes on what he sees, in ticks: before he speaks up, between calls, before he repeats a direction
// and between two fire commands.
struct Pace { uint32_t delay = 0, gap = 60, repeat = 450, command = 500; };
inline constexpr Pace pace(Watch w) {
    return w == Watch::Up ? Pace{0, 40, 300, 300} : w == Watch::Shelter ? Pace{} : Pace{70, 60, 600, 700};
}

// The doctrine's most dangerous threat: it can kill a tank, has seen this one and is about to fire.
inline bool mostDangerous(const Candidate& c) {
    return c.targetingPlayer && !(c.dmgFlags & 0x7Cu) && classifyUnit(c.unitType, c.objType) >= TargetClass::Ifv;
}
// Which vehicle he wants engaged, and whether he interrupts for it. With his head out he breaks off an engagement when
// something aims at the tank and the present target does not. Inside he shares the gunner's view of one target and
// looks for the next when that one is dead or gone.
struct Focus {
    uint32_t locked = 0, seenTick = 0, laidTick = 0; // inside: the engagement he stays with
    uint32_t alarm = 0, alarmTick = 0;           // outside: what he broke off for
    uint32_t waitId = 0, waitTick = 0, lastTick = 0, refused = 0, refusedTick = 0;
    bool broke = false;                          // set in the frame in which he interrupts

    static constexpr uint32_t kLostTicks = 300, kShotTicks = 300, kGapTicks = 1000, kRefusedTicks = 3000;
    static constexpr uint32_t kChoiceTicks = 400, kAlarmTicks = 1500;
    static constexpr uint32_t kLeftTicks = 800;  // the gunner has turned to something else for good
    static constexpr float kSameViewDeg = 15.f;

    // Whether he can notice something there at all.
    bool looksAt(Watch w, uint32_t id, float offGun) const {
        return w == Watch::Up || w == Watch::Shelter || !locked || id == locked || std::fabs(offGun) <= kSameViewDeg;
    }
    // aboutToFire: loaded and laid on the present target. lockedAlive: the target he stays with still fights.
    int choose(uint32_t now, Watch w, const Candidate* c, int count, uint32_t current, bool aboutToFire, bool lockedAlive, float& score) {
        broke = false;
        const int base = chooseTargetIndex(c, count, current, score);
        const int engaged = base >= 0 && isSightOnThreat(c[base]) ? base : -1;
        auto find = [&](uint32_t id) { for (int i = 0; id && i < count; ++i) if (c[i].id == id) return i; return -1; };

        if (w == Watch::Down || w == Watch::Blind) {
            alarm = waitId = 0;
            if (engaged >= 0) { locked = c[engaged].id; seenTick = laidTick = now; return engaged; }
            if (locked && now - laidTick > kLeftTicks) locked = 0;
            if (!locked) return base;
            if (const int i = find(locked); i >= 0) { seenTick = now; return i; }
            if (lockedAlive && now - seenTick < kLostTicks) return -1; // it may come out again
            locked = 0;
            return base;
        }
        locked = 0;
        if (alarm) {
            const int i = find(alarm);
            const bool settled = i < 0 || engaged == i || now - alarmTick > kAlarmTicks;
            const bool declined = !settled && engaged >= 0 && now - alarmTick > kChoiceTicks;
            if (!settled && !declined) return i;
            if (declined) { refused = alarm; refusedTick = now; } // the gunner finishes what he has
            alarm = 0;
            return engaged >= 0 ? engaged : base;
        }
        if (engaged < 0 || mostDangerous(c[engaged]) || (lastTick && now - lastTick < kGapTicks)) { waitId = 0; return base; }
        int worst = -1;
        float most = -1e9f;
        for (int i = 0; i < count; ++i) {
            if (i == engaged || !mostDangerous(c[i]) || (c[i].id == refused && now - refusedTick < kRefusedTicks)) continue;
            if (const float s = threatScore(c[i], waitId); s > most) { most = s; worst = i; }
        }
        if (worst < 0) { waitId = 0; return base; }
        if (c[worst].id != waitId) { waitId = c[worst].id; waitTick = now; }
        if (aboutToFire && now - waitTick < kShotTicks) return base;
        alarm = waitId; alarmTick = lastTick = now; waitId = 0;
        broke = true;
        score = most;
        return worst;
    }
};

// Who is on the intercom right now.
enum class Voice : uint8_t { Idle, Own, Crew }; // nobody / one of the spotter lines / the game's crew or radio

// Pure commander/spotter state machine (ticks at 100 Hz).
// Positive yawErrDeg = target is clockwise (RIGHT) of gun; negative = LEFT.
// "Steady" and "On" are timed from how fast the sight is closing on the target, and may cut "Traverse" short.
struct Tracker {
    uint32_t targetId       = 0;
    uint32_t lastCallTick   = 0;
    uint32_t lastTargetTick = 0;
    uint32_t switchTick     = 0;
    uint32_t onSinceTick    = 0;
    uint32_t offSinceTick   = 0;
    uint32_t lostSinceTick  = 0;
    uint32_t prevTick       = 0;
    float    prevYaw        = 0.f;
    float    closingDps     = 0.f;       // smoothed, + = sight is moving toward the target
    Cue      lastSpoken     = Cue::None;
    Cue      traverseDir    = Cue::None; // sticky direction across rear +-180 deg seam
    bool     announcePending = false;
    bool     saidSteady     = false;
    bool     saidOn         = false;
    bool     everOn         = false;     // true once gunner has settled on targetId
    bool     saidIdentified = false;
    bool     remindedOff    = false;
    // "Identified" answers the commander: only for a vehicle he called, once each, and not back to back.
    struct Heard { uint32_t id = 0; bool answered = false; };
    Heard    heard[16]{};
    uint32_t heardNext      = 0;
    uint32_t lastIdentified = 0;
    Pace     pace{};

    static constexpr float    kMaxCalloutRangeM    = 2500.0f; // visual TC identification range
    static constexpr float    kOnDeg               = 3.5f;
    static constexpr float    kOnMaxDeg            = 7.0f;    // widest "On!" lead at full traverse speed
    static constexpr float    kOnExitDeg           = 6.0f;    // deadband against knife-edge jitter
    static constexpr float    kOnLeadSec           = 0.12f;
    static constexpr float    kSteadyDeg           = 8.0f;
    static constexpr float    kSteadyMaxDeg        = 40.0f;
    static constexpr float    kSteadyLeadSec       = 0.8f;    // word + reaction before reaching the target
    static constexpr float    kMovingDps           = 4.0f;
    static constexpr float    kRearLockDeg         = 150.0f;  // keep same traverse direction past +-150 deg
    static constexpr float    kFarOffDeg           = 45.0f;   // past +-45 deg shortens off-target grace
    static constexpr uint32_t kLostMemoryTicks     = 300u;    // target ducks behind cover: same engagement
    static constexpr uint32_t kSettleTicks         = 50u;     // on target this long = laid, not passing through
    static constexpr uint32_t kCutTraverseTicks    = 25u;
    static constexpr uint32_t kSteadyWordTicks     = 40u;     // let "Steady" finish before "On!"
    static constexpr uint32_t kBreathTicks         = 10u;
    static constexpr uint32_t kCallGapTicks        = 60u;
    static constexpr uint32_t kFlipGapTicks        = 120u;
    static constexpr uint32_t kIdentifiedDelayTicks = 90u;
    static constexpr uint32_t kIdentifiedGapTicks = 2000u;
    static constexpr uint32_t kStaleTicks          = 150u;    // a cue the crew talked over is dropped
    static constexpr uint32_t kOffTargetGraceTicks = 600u;
    static constexpr uint32_t kFarOffGraceTicks    = 300u;

    void reset() { *this = {}; }

    Cue update(uint32_t now, bool hasTarget, uint32_t id, float yawErrDeg, bool& outAligned,
               Voice voice = Voice::Idle) {
        outAligned = false;
        if (!hasTarget || !id) {
            if (!targetId) return Cue::None;
            if (!lostSinceTick) lostSinceTick = now;
            prevTick = 0;
            if (now - lostSinceTick >= kLostMemoryTicks) startTarget(0, now);
            return Cue::None;
        }
        lostSinceTick = 0;
        const float absYaw = std::fabs(yawErrDeg);
        if (id != targetId) {
            startTarget(id, now);
            if (absYaw <= kOnExitDeg) { // already aiming at it: let the gunner engage
                saidOn = everOn = saidSteady = true;
            } else {
                announcePending = lastTargetTick == 0 || now - lastTargetTick >= pace.command;
            }
        }
        trackRate(now, yawErrDeg);

        const float onDeg = saidOn ? std::max(kOnExitDeg, onLead()) : onLead();
        if (absYaw <= onDeg) return onTarget(now, voice, outAligned);
        onSinceTick = 0;
        if (everOn) return strayed(now, absYaw, voice);
        if (saidOn) saidOn = saidSteady = false; // swung straight past it: guide them back

        if (now - switchTick < pace.delay) return Cue::None;
        if (announcePending) {
            if (voice == Voice::Idle && gap(now, pace.gap)) {
                announcePending = false;
                lastTargetTick  = now;
                return speak(now, Cue::Target);
            }
            if (now - switchTick < kStaleTicks) return Cue::None;
            announcePending = false;
        }

        const bool closing = closingDps > kMovingDps;
        if (closing && absYaw <= std::clamp(closingDps * kSteadyLeadSec, kSteadyDeg, kSteadyMaxDeg)) {
            if (!saidSteady && canCutIn(now, voice)) {
                saidSteady = true;
                return speak(now, Cue::Steady);
            }
            return Cue::None;
        }
        if (absYaw < kOnExitDeg) return Cue::None;

        Cue dir = (yawErrDeg > 0.f) ? Cue::TraverseRight : Cue::TraverseLeft;
        if (absYaw >= kRearLockDeg && traverseDir != Cue::None) dir = traverseDir;
        const bool newDir = dir != traverseDir;
        if (!newDir && closing) return Cue::None; // turning the right way already
        const uint32_t need = !newDir ? pace.repeat
                            : lastSpoken == Cue::Target ? kBreathTicks
                            : traverseDir != Cue::None ? kFlipGapTicks : pace.gap;
        if (voice != Voice::Idle || !gap(now, need)) return Cue::None;
        traverseDir = dir;
        saidSteady  = false;
        return speak(now, dir);
    }

    // He interrupts: the next fire command does not wait its turn.
    void interrupt() { lastTargetTick = 0; }

    // A line spoken outside update() ("Over", "Short") still counts for pacing.
    void noteSpoken(uint32_t now, Cue c) { speak(now, c); }

private:
    bool gap(uint32_t now, uint32_t ticks) const { return lastCallTick == 0 || now - lastCallTick >= ticks; }
    Cue speak(uint32_t now, Cue c) {
        lastCallTick = now; lastSpoken = c;
        if (targetId && (c == Cue::Target || c == Cue::TraverseLeft || c == Cue::TraverseRight) && !called())
            heard[heardNext++ % 16] = {targetId, false};
        return c;
    }
    Heard* called() {
        for (auto& h : heard) if (h.id == targetId) return &h;
        return nullptr;
    }
    float onLead() const { return std::clamp(closingDps * kOnLeadSec, kOnDeg, kOnMaxDeg); }

    // Short time-critical words talk over our own "Traverse", never over the crew or a fire command.
    bool canCutIn(uint32_t now, Voice voice) const {
        if (voice == Voice::Crew) return false;
        if (lastSpoken == Cue::Steady) return gap(now, kSteadyWordTicks);
        bool traverse = lastSpoken == Cue::TraverseLeft || lastSpoken == Cue::TraverseRight;
        return voice == Voice::Idle ? gap(now, kBreathTicks) : traverse && gap(now, kCutTraverseTicks);
    }

    void startTarget(uint32_t id, uint32_t now) {
        targetId    = id;
        switchTick  = now;
        onSinceTick = offSinceTick = lostSinceTick = prevTick = 0;
        closingDps  = 0.f;
        traverseDir = Cue::None;
        announcePending = saidSteady = saidOn = everOn = saidIdentified = remindedOff = false;
    }

    void trackRate(uint32_t now, float yaw) {
        uint32_t dt = now - prevTick;
        if (prevTick && dt == 0) return;
        if (prevTick && dt <= 50u) {
            float rate = wrapDeg180(yaw - prevYaw) * 100.f / static_cast<float>(dt);
            float toward = prevYaw > 0.f ? -rate : rate;
            closingDps += (toward - closingDps) * (static_cast<float>(dt) / (static_cast<float>(dt) + 6.f));
        } else {
            closingDps = 0.f;
        }
        prevTick = now;
        prevYaw  = yaw;
    }

    Cue onTarget(uint32_t now, Voice voice, bool& outAligned) {
        outAligned      = true;
        offSinceTick    = 0;
        remindedOff     = false;
        announcePending = false;
        if (!onSinceTick) onSinceTick = now;
        const uint32_t held = now - onSinceTick;
        if (!saidOn) {
            if (canCutIn(now, voice)) {
                saidOn = saidSteady = true;
                return speak(now, Cue::On);
            }
            if (held >= kStaleTicks) saidOn = true;
        }
        if (saidOn && held >= kSettleTicks) everOn = true;
        if (everOn && !saidIdentified && held >= kIdentifiedDelayTicks && voice == Voice::Idle &&
            gap(now, kCallGapTicks)) {
            saidIdentified = true;
            auto* h = called();
            if (!h || h->answered || (lastIdentified && now - lastIdentified < kIdentifiedGapTicks)) return Cue::None;
            h->answered = true;
            lastIdentified = now;
            return speak(now, Cue::Identified);
        }
        return Cue::None;
    }

    // Laid once, now looking elsewhere: stay quiet, then one calm clock-direction reminder.
    Cue strayed(uint32_t now, float absYaw, Voice voice) {
        if (!offSinceTick) offSinceTick = now;
        uint32_t grace = (absYaw > kFarOffDeg) ? kFarOffGraceTicks : kOffTargetGraceTicks;
        if (now - offSinceTick < grace || remindedOff || voice != Voice::Idle || !gap(now, kCallGapTicks))
            return Cue::None;
        remindedOff = true;
        return speak(now, Cue::Remind);
    }
};

} // namespace m1::tc_spotter
