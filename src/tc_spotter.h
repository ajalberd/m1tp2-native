#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1::tc_spotter {

// Drop-in WAV filenames under <gameRoot>\Sound\tc_spotter\ (or <gameRoot>\tc_spotter\).
// When a file is absent, the hook still runs cleanly (sight cue + log line, no crash/silence hitch).
enum class Cue : uint8_t {
    None = 0,
    Target,
    TraverseLeft,
    TraverseRight,
    Steady,
    On,
    Identified,
    Up,
    Down,
    Over,
    Remind, // native M1TP2 crew clock-direction reminder ("Tank, 2 o'clock!")
};

inline const char* cueFile(Cue c) {
    switch (c) {
        case Cue::Target:        return "target.wav";
        case Cue::TraverseLeft:  return "traverse_left.wav";
        case Cue::TraverseRight: return "traverse_right.wav";
        case Cue::Steady:        return "steady.wav";
        case Cue::On:            return "on.wav";
        case Cue::Identified:    return "identified.wav";
        case Cue::Up:            return "elevate_up.wav";
        case Cue::Down:          return "depress_down.wav";
        case Cue::Over:          return "over.wav";
        default:                 return nullptr;
    }
}

inline const char* cueLabel(Cue c) {
    switch (c) {
        case Cue::Target:        return "TARGET";
        case Cue::TraverseLeft:  return "TRAVERSE LEFT";
        case Cue::TraverseRight: return "TRAVERSE RIGHT";
        case Cue::Steady:        return "STEADY";
        case Cue::On:            return "ON!";
        case Cue::Identified:    return "IDENTIFIED!";
        case Cue::Up:            return "UP";
        case Cue::Down:          return "DOWN";
        case Cue::Over:          return "OVER";
        case Cue::Remind:        return "REMIND";
        default:                 return "";
    }
}

inline float wrapDeg180(float deg) {
    while (deg > 180.f)  deg -= 360.f;
    while (deg < -180.f) deg += 360.f;
    return deg;
}

// GHPC-style target classification based on verified M1TP2 UnitTypeTable IDs (0x479A08).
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

// Pure GHPC-style commander/spotter state machine (ticks at 100 Hz).
// Positive yawErrDeg = target is clockwise (RIGHT) of gun; negative = LEFT.
// Positive pitchErrDeg = target is ABOVE gun elevation; negative = BELOW.
struct Tracker {
    uint32_t targetId       = 0;
    uint32_t lastCallTick   = 0;
    uint32_t lastTargetTick = 0;
    uint32_t onSinceTick    = 0;
    uint32_t offSinceTick   = 0;
    Cue      lastSpoken     = Cue::None;
    Cue      traverseDir    = Cue::None; // sticky direction across rear ±180° seam
    bool     saidSteady     = false;
    bool     saidOn         = false;
    bool     everOn         = false;     // true once gunner laid onto targetId
    bool     saidIdentified = false;
    bool     remindedOff    = false;

    static constexpr float    kMaxCalloutRangeM         = 2500.0f; // visual TC identification range
    static constexpr float    kSteadyDeg                = 12.0f;
    static constexpr float    kSteadyExitDeg            = 16.0f;   // deadband against knife-edge jitter
    static constexpr float    kOnDeg                    = 3.5f;
    static constexpr float    kOnExitDeg                = 6.0f;    // deadband against knife-edge jitter
    static constexpr float    kRearLockDeg              = 150.0f;  // keep same traverse direction past ±150°
    static constexpr float    kFarOffDeg                = 45.0f;   // past ±45° shortens off-target grace
    static constexpr float    kPitchCallDeg             = 6.0f;
    static constexpr uint32_t kMinCallGapTicks          = 250u;    // 2.5 s min gap between ANY two calls
    static constexpr uint32_t kTargetToTraverseGapTicks = 95u;     // 0.95 s breath after "Target!" -> "Traverse!"
    static constexpr uint32_t kIdentifiedDelayTicks     = 90u;     // 0.90 s after "On!" -> gunner "Identified!"
    static constexpr uint32_t kOffTargetGraceTicks      = 600u;    // 6.0 s quiet grace when briefly slewing off
    static constexpr uint32_t kFarOffGraceTicks         = 300u;    // 3.0 s grace when looking > 45 deg away
    static constexpr uint32_t kRepeatTicks              = 450u;    // 4.5 s between repeated traverse calls
    static constexpr uint32_t kTargetGapTicks           = 500u;    // 5.0 s min between new "Target!" calls

    void reset() { *this = {}; }

    Cue update(uint32_t now, bool hasTarget, uint32_t id,
               float yawErrDeg, float pitchErrDeg, bool& outAligned,
               bool voiceBusy = false) {
        outAligned = false;
        if (!hasTarget || !id) {
            targetId    = 0;
            onSinceTick = offSinceTick = 0;
            lastSpoken  = Cue::None;
            traverseDir = Cue::None;
            saidSteady  = saidOn = everOn = saidIdentified = remindedOff = false;
            return Cue::None;
        }
        float absYaw = std::fabs(yawErrDeg);
        bool switched = (id != targetId);
        if (switched) {
            targetId       = id;
            onSinceTick    = offSinceTick = 0;
            traverseDir    = Cue::None;
            saidSteady     = saidOn = everOn = saidIdentified = remindedOff = false;
            lastSpoken     = Cue::None;
            // Already aiming right at the newly prioritized threat: stay quiet and let the gunner engage!
            if (absYaw <= kOnExitDeg) {
                saidOn      = true;
                everOn      = true;
                saidSteady  = true;
                onSinceTick = now;
                outAligned  = true;
                return Cue::None;
            }
            if (!voiceBusy &&
                (lastTargetTick == 0 || now - lastTargetTick >= kTargetGapTicks) &&
                (lastCallTick == 0 || now - lastCallTick >= kMinCallGapTicks)) {
                lastTargetTick = now;
                lastCallTick   = now;
                lastSpoken     = Cue::Target;
                return Cue::Target;
            }
        }

        float onThresh     = saidOn     ? kOnExitDeg     : kOnDeg;
        float steadyThresh = saidSteady ? kSteadyExitDeg : kSteadyDeg;

        if (absYaw <= onThresh) {
            outAligned   = true;
            offSinceTick = 0;
            remindedOff  = false;
            traverseDir  = Cue::None;
            if (!onSinceTick) onSinceTick = now;
            if (voiceBusy) return Cue::None;
            if (!everOn && !saidOn && (lastCallTick == 0 || now - lastCallTick >= kMinCallGapTicks)) {
                saidOn       = true;
                everOn       = true;
                saidSteady   = true;
                onSinceTick  = now;
                lastCallTick = now;
                lastSpoken   = Cue::On;
                return Cue::On;
            }
            // Gunner confirms "Identified!" once per target after briefly holding on-target.
            if (everOn && !saidIdentified &&
                now - onSinceTick >= kIdentifiedDelayTicks &&
                (lastCallTick == 0 || now - lastCallTick >= kTargetToTraverseGapTicks)) {
                saidIdentified = true;
                lastCallTick   = now;
                lastSpoken     = Cue::Identified;
                return Cue::Identified;
            }
            if (saidOn && std::fabs(pitchErrDeg) >= kPitchCallDeg &&
                (lastCallTick == 0 || now - lastCallTick >= kRepeatTicks)) {
                lastCallTick = now;
                lastSpoken   = (pitchErrDeg > 0.f) ? Cue::Up : Cue::Down;
                return lastSpoken;
            }
            return Cue::None;
        }

        onSinceTick = 0;

        // If the gunner ALREADY laid onto this target, stay quiet during a brief slew-off;
        // only give one calm clock-direction reminder if they stay away past the grace period.
        if (everOn) {
            if (!offSinceTick) offSinceTick = now;
            uint32_t grace = (absYaw > kFarOffDeg) ? kFarOffGraceTicks : kOffTargetGraceTicks;
            if (now - offSinceTick < grace) return Cue::None;
            if (voiceBusy || remindedOff)   return Cue::None;
            if (lastCallTick == 0 || now - lastCallTick >= kMinCallGapTicks) {
                remindedOff  = true;
                lastCallTick = now;
                lastSpoken   = Cue::Remind;
                return Cue::Remind;
            }
            return Cue::None;
        }

        if (absYaw <= steadyThresh) {
            saidOn = false;
            traverseDir = Cue::None;
            if (!voiceBusy && !saidSteady &&
                (lastCallTick == 0 || now - lastCallTick >= kMinCallGapTicks)) {
                saidSteady   = true;
                lastCallTick = now;
                lastSpoken   = Cue::Steady;
                return Cue::Steady;
            }
            return Cue::None;
        }

        // Far off-axis: issue traverse left/right cue with rear-seam hysteresis and strict pacing.
        saidSteady = saidOn = false;
        Cue dir = (yawErrDeg > 0.f) ? Cue::TraverseRight : Cue::TraverseLeft;
        if (absYaw >= kRearLockDeg &&
            (traverseDir == Cue::TraverseLeft || traverseDir == Cue::TraverseRight)) {
            dir = traverseDir; // stay committed across ±180° instead of flipping left/right
        }
        traverseDir = dir;

        if (voiceBusy) return Cue::None;
        // Let "Target!" flow cleanly into "Traverse left/right!" after a brief breath;
        // keep full global gap on direction flips and full repeat gap on repeated calls.
        uint32_t neededGap = (lastSpoken == dir) ? kRepeatTicks
                           : (lastSpoken == Cue::Target) ? kTargetToTraverseGapTicks
                           : kMinCallGapTicks;
        if (lastCallTick == 0 || now - lastCallTick >= neededGap) {
            lastCallTick = now;
            lastSpoken   = dir;
            return dir;
        }
        return Cue::None;
    }

    // Hook for post-shot observation callouts (e.g. "Over!").
    Cue onRoundFired(uint32_t now) {
        if (!targetId || (lastCallTick != 0 && now - lastCallTick < 120u)) return Cue::None;
        lastCallTick = now;
        lastSpoken   = Cue::Over;
        return Cue::Over;
    }
};

} // namespace m1::tc_spotter
