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
    Up,
    Down,
    Over,
};

inline const char* cueFile(Cue c) {
    switch (c) {
        case Cue::Target:        return "target.wav";
        case Cue::TraverseLeft:  return "traverse_left.wav";
        case Cue::TraverseRight: return "traverse_right.wav";
        case Cue::Steady:        return "steady.wav";
        case Cue::On:            return "on.wav";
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
        case Cue::Up:            return "UP";
        case Cue::Down:          return "DOWN";
        case Cue::Over:          return "OVER";
        default:                 return "";
    }
}

inline float wrapDeg180(float deg) {
    while (deg > 180.f)  deg -= 360.f;
    while (deg < -180.f) deg += 360.f;
    return deg;
}

// Pure GHPC-style commander/spotter state machine (ticks at 100 Hz).
// Positive yawErrDeg = target is clockwise (RIGHT) of gun; negative = LEFT.
// Positive pitchErrDeg = target is ABOVE gun elevation; negative = BELOW.
struct Tracker {
    uint32_t targetId       = 0;
    uint32_t lastCallTick   = 0;
    uint32_t lastTargetTick = 0;
    Cue      lastSpoken     = Cue::None;
    bool     saidSteady     = false;
    bool     saidOn         = false;

    static constexpr float    kSteadyDeg      = 12.0f;
    static constexpr float    kOnDeg          = 3.5f;
    static constexpr float    kPitchCallDeg   = 6.0f;
    static constexpr uint32_t kRepeatTicks    = 320u; // 3.2 s between repeated traverse calls
    static constexpr uint32_t kTargetGapTicks = 350u; // 3.5 s minimum between new "Target!" calls

    void reset() { *this = {}; }

    Cue update(uint32_t now, bool hasTarget, uint32_t id,
               float yawErrDeg, float pitchErrDeg, bool& outAligned) {
        outAligned = false;
        if (!hasTarget || !id) {
            targetId   = 0;
            lastSpoken = Cue::None;
            saidSteady = saidOn = false;
            return Cue::None;
        }
        bool switched = (id != targetId);
        if (switched) {
            targetId   = id;
            saidSteady = saidOn = false;
            lastSpoken = Cue::None;
            if (lastTargetTick == 0 || now - lastTargetTick >= kTargetGapTicks) {
                lastTargetTick = now;
                lastCallTick   = now;
                lastSpoken     = Cue::Target;
                return Cue::Target;
            }
        }

        float absYaw = std::fabs(yawErrDeg);
        if (absYaw <= kOnDeg) {
            outAligned = true;
            if (!saidOn) {
                saidOn       = true;
                saidSteady   = true;
                lastCallTick = now;
                lastSpoken   = Cue::On;
                return Cue::On;
            }
            if (std::fabs(pitchErrDeg) >= kPitchCallDeg &&
                (lastCallTick == 0 || now - lastCallTick >= kRepeatTicks)) {
                lastCallTick = now;
                lastSpoken   = (pitchErrDeg > 0.f) ? Cue::Up : Cue::Down;
                return lastSpoken;
            }
            return Cue::None;
        }

        if (absYaw <= kSteadyDeg) {
            saidOn = false;
            if (!saidSteady && (lastCallTick == 0 || now - lastCallTick >= 100u)) {
                saidSteady   = true;
                lastCallTick = now;
                lastSpoken   = Cue::Steady;
                return Cue::Steady;
            }
            return Cue::None;
        }

        // Far off-axis: issue traverse left/right cue with natural pacing.
        saidSteady = saidOn = false;
        Cue dir = (yawErrDeg > 0.f) ? Cue::TraverseRight : Cue::TraverseLeft;
        if (lastSpoken != dir || lastCallTick == 0 || now - lastCallTick >= kRepeatTicks) {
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
