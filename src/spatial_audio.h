#pragma once

#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1 {

enum class SpatialCategory : uint8_t {
    HeavyBlast  = 0, // explosions, tank cannon, artillery, cluster, mortar
    Missile     = 1, // ATGM, rocket, incoming whistle
    Autocannon  = 2, // 20-30mm autocannon, chaingun, HMG
    SmallArms   = 3, // MG, rifle, shell dirt
    HullImpact  = 4, // direct hits & collisions on tank
    EngineLoop  = 5, // turbine, diesel, treads, turret, truck
    AirLoop     = 6, // A-10 flyby, helicopter rotor
};

struct SpatialListener {
    float x = 0.f, y = 0.f, z = 0.f;          // meters
    float rx = 1.f, ry = 0.f, rz = 0.f;       // right unit vector
    float ux = 0.f, uy = 1.f, uz = 0.f;       // up unit vector
    float fx = 0.f, fy = 0.f, fz = 1.f;       // forward unit vector
    bool  buttonedUp = true;                  // views 0..5 inside armor vs 6..8 open hatch/external
    bool  mapView = false;                    // view == 2 (F3 tactical map): calm engine/tread hum
    float sfxGain = 1.f;
    float engineGain = 1.f;
};

struct SpatialParams {
    float gainL = 0.f;
    float gainR = 0.f;
    float itdSamplesL = 0.f;    // extra fractional delay on left ear (samples @ 48 kHz)
    float itdSamplesR = 0.f;    // extra fractional delay on right ear (samples @ 48 kHz)
    float airCutoffHz = 18000.f;// distance air absorption + rear pinna + interior hull LPF
    float farEarCutoffHz = 18000.f; // head-shadow LPF applied to the far ear
    bool  farIsLeft = false;    // which ear gets the head-shadow LPF
    float interiorSend = 0.f;   // short metallic hull compartment resonance send
    float exteriorEchoSend = 0.f; // outdoor terrain slap-back echo send
    float distMeters = 0.f;
    float rightDot = 0.f;
    float forwardDot = 1.f;
};

constexpr int32_t kSoundHeavyRound = 30; // one .50 cal round, cut from the three in hmg41.wav (sound 7)
constexpr int32_t kSoundCoaxRound = 31;  // one 7.62 mm round, cut from the six in mg61.wav (sound 8)
// The stock recording a sound comes from.
constexpr int32_t SpatialStockSound(int32_t i) { return i == kSoundHeavyRound ? 7 : i == kSoundCoaxRound ? 8 : i; }
inline SpatialCategory SpatialClassifySound(int32_t soundIdx) {
    switch (soundIdx) {
        case 0: case 1: case 2: case 5: case 11: case 12: case 15: case 27:
            return SpatialCategory::HeavyBlast;
        case 3: case 10: case 28:
            return SpatialCategory::Missile;
        case 4: case 6: case 7: case kSoundHeavyRound:
            return SpatialCategory::Autocannon;
        case 8: case 9: case 25: case kSoundCoaxRound:
            return SpatialCategory::SmallArms;
        case 13: case 14: case 23: case 24: case 29:
            return SpatialCategory::HullImpact;
        case 21: case 22:
            return SpatialCategory::AirLoop;
        case 16: case 17: case 18: case 19: case 20: case 26:
        default:
            return SpatialCategory::EngineLoop;
    }
}

inline void SpatialCategoryRange(SpatialCategory cat, float& refDistM, float& maxDistM) {
    switch (cat) {
        case SpatialCategory::HeavyBlast: refDistM = 62.f; maxDistM = 5800.f; break;
        case SpatialCategory::Missile:    refDistM = 40.f; maxDistM = 3600.f; break;
        case SpatialCategory::Autocannon: refDistM = 70.f; maxDistM = 3800.f; break;
        case SpatialCategory::SmallArms:  refDistM = 60.f; maxDistM = 2600.f; break;
        case SpatialCategory::HullImpact: refDistM = 22.f; maxDistM = 900.f;  break;
        case SpatialCategory::AirLoop:    refDistM = 55.f; maxDistM = 2600.f; break;
        case SpatialCategory::EngineLoop: refDistM = 28.f; maxDistM = 950.f;  break;
    }
}

// Speed-of-sound propagation delay (343 m/s) for distant battlefield events.
// Close sources (<= 25m), direct hull impacts, loops, and incoming whistles stay immediate.
inline float SpatialPropagationDelaySec(int32_t soundIdx, float distM, bool isLoop) {
    if (isLoop || soundIdx == 28) return 0.f;
    SpatialCategory cat = SpatialClassifySound(soundIdx);
    if (cat == SpatialCategory::HullImpact || cat == SpatialCategory::EngineLoop || cat == SpatialCategory::AirLoop)
        return 0.f;
    if (distM <= 25.f) return 0.f;
    return std::clamp((distM - 25.f) / 343.f, 0.f, 6.0f);
}

// Stock M1TP2 passes volPct (0..100) into MPSSNDR's logarithmic DirectSound scale (400 = 0 dB, 0 = -40 dB),
// where every 10% drop is -4 dB: gain = 10^((volPct - 100) / 50).
// (E.g. TurbineIdle volPct=38 -> -24.8 dB = 0.058 linear; TurretLoop volPct=50 -> -20 dB = 0.10; Gun volPct=100 -> 1.0.)
// Values above 100 (explicit custom SFX boosts) scale linearly above 1.0.
inline float SpatialVolPctToGain(int32_t volPct) {
    if (volPct <= 0) return 0.f;
    if (volPct >= 100) return std::min(volPct / 100.f, 2.0f);
    float g = std::pow(10.0f, (static_cast<float>(volPct) - 100.0f) / 50.0f);
    // Smooth fade to 0 over 0..10% so low loop volumes never step abruptly from -40 dB.
    if (volPct < 10) g *= static_cast<float>(volPct) * 0.1f;
    return g;
}

// Engine pitch of a passing aircraft. closingMps > 0 means it is coming closer.
inline float SpatialDoppler(float closingMps) {
    return std::clamp(343.f / (343.f - std::clamp(closingMps, -250.f, 150.f)), 0.6f, 1.7f);
}

// Pure binaural + distance + interior/exterior acoustic solver (48 kHz sample rate).
inline SpatialParams SpatialComputeParams(const SpatialListener& L,
                                          float srcXm, float srcYm, float srcZm,
                                          int32_t soundIdx, float volScale, bool isLoop) {
    SpatialParams p;
    const SpatialCategory cat = SpatialClassifySound(soundIdx);
    const float dx = srcXm - L.x;
    const float dy = srcYm - L.y;
    const float dz = srcZm - L.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    p.distMeters = dist;

    float refDist = 30.f, maxDist = 2000.f;
    SpatialCategoryRange(cat, refDist, maxDist);

    // Smooth inverse-distance rolloff with cosine tail fade near maxDist.
    float att = 0.f;
    if (dist < maxDist) {
        float inv = refDist / (refDist + dist);
        // Gentle edge fade over the last 20% of maxDist so nothing pops out.
        float tEdge = std::clamp((dist - maxDist * 0.80f) / (maxDist * 0.20f), 0.f, 1.f);
        float fade = 0.5f * (1.f + std::cos(tEdge * 3.14159265f));
        att = inv * fade;
    }

    // Channel gain from mixer sliders.
    float chGain = (cat == SpatialCategory::EngineLoop || cat == SpatialCategory::AirLoop)
                       ? L.engineGain
                       : L.sfxGain;
    float baseGain = att * std::clamp(volScale, 0.f, 2.f) * chGain;
    if (baseGain <= 1e-4f) return p;

    // Direction in listener camera space.
    float rDot = 0.f, fDot = 1.f;
    if (dist > 0.1f) {
        float invD = 1.f / dist;
        float ux = dx * invD, uy = dy * invD, uz = dz * invD;
        rDot = std::clamp(ux * L.rx + uy * L.ry + uz * L.rz, -1.f, 1.f);
        fDot = std::clamp(ux * L.fx + uy * L.fy + uz * L.fz, -1.f, 1.f);
    }
    p.rightDot = rDot;
    p.forwardDot = fDot;

    // Very close own-vehicle sounds (own engine/turret/gun at 0..2m) smoothly center instead of hard-panning,
    // whereas direct hull impacts (placed ~4m toward threat direction) retain full directional clarity.
    float spatialMix = (cat == SpatialCategory::HullImpact)
                           ? 1.0f
                           : std::clamp((dist - 1.2f) / 3.5f, 0.f, 1.f);
    float effRight = rDot * spatialMix;
    float absR = std::fabs(effRight);

    // Interaural Level Difference (ILD): natural headphone stereo image with a 0.26 far-ear floor
    // so hard-90-deg sounds never feel artificially disconnected in one ear.
    float angle = (effRight + 1.f) * (3.14159265f * 0.25f); // 0..pi/2
    float panL = std::cos(angle);
    float panR = std::sin(angle);
    // Keep slight cross-feed floor (blend toward equal-power with subtle acoustic crosstalk)
    panL = 0.22f + 0.78f * panL;
    panR = 0.22f + 0.78f * panR;
    // Normalize so center pan = ~0.90 per ear (matching DirectSound/MPSSNDR loudness vs crew voices & ricochet SFX).
    float norm = 1.28f / std::sqrt(panL * panL + panR * panR);
    panL *= norm;
    panR *= norm;

    // Interaural Time Difference (ITD): ~0.625 ms (30 samples @ 48 kHz) on the far ear.
    constexpr float kMaxItdSamples = 30.0f;
    if (effRight >= 0.f) {
        p.itdSamplesL = effRight * kMaxItdSamples;
        p.itdSamplesR = 0.f;
        p.farIsLeft = true;
    } else {
        p.itdSamplesL = 0.f;
        p.itdSamplesR = (-effRight) * kMaxItdSamples;
        p.farIsLeft = false;
    }

    // Far-ear head-shadow low-pass: drops from 18 kHz (center) down to ~3.6 kHz at 90 deg
    // so lateral autocannon/vehicle sounds stay crisp instead of muddy.
    p.farEarCutoffHz = 18000.f * std::pow(3600.f / 18000.f, absR);

    // Rear-hemisphere pinna cue: sounds behind the listener lose upper treble (>4.2 kHz) and ~1.6 dB presence.
    float backAmt = std::clamp(-fDot, 0.f, 1.f) * spatialMix;
    float rearGain = 1.f - 0.16f * backAmt;

    // Distance air absorption: high frequencies attenuate exponentially with range.
    float airHz = std::clamp(16000.f * std::exp(-dist / 1800.f), 900.f, 16000.f);
    // Apply rear pinna darkening into air/tonal cutoff.
    float pinnaHz = 16000.f * std::pow(4200.f / 16000.f, backAmt);
    float cutoffHz = std::min(airHz, pinnaHz);

    // Interior (buttoned-up armor, views 0..5) vs exterior (open hatch/chase/ext, views 6..8).
    bool isDirectHullHit = (soundIdx == 13 || soundIdx == 14) && dist < 15.f;
    bool isOwnInteriorMachinery = isLoop && dist < 8.f && cat == SpatialCategory::EngineLoop;
    bool isOwnGunfire = !isLoop && dist < 12.f &&
                        (cat == SpatialCategory::HeavyBlast || cat == SpatialCategory::Autocannon ||
                         cat == SpatialCategory::SmallArms || cat == SpatialCategory::Missile);
    if (L.buttonedUp) {
        if (isDirectHullHit) {
            // Direct hit on our armor: visceral, loud metallic punch + short steel-box cabin resonance!
            cutoffHz = std::min(cutoffHz, 6500.f);
            p.interiorSend = 0.24f;
        } else if (isOwnGunfire) {
            // Firing our own 120mm gun / coax MG from inside the turret: the breech is right beside the gunner,
            // so NEVER muffle it like an exterior sound—keep visceral breech/muzzle punch + steel compartment thump!
            bool isMainCannon = (soundIdx == 27 || soundIdx == 5 || cat == SpatialCategory::HeavyBlast);
            cutoffHz = std::min(cutoffHz, isMainCannon ? 6400.f : 5200.f);
            baseGain *= isMainCannon ? 1.28f : 1.12f;
            p.interiorSend = isMainCannon ? 0.24f : 0.12f;
        } else if (isOwnInteriorMachinery) {
            // Own turbine/treads/turret inside hull: warm damped cabin tone; calm slightly in F3 tactical map.
            cutoffHz = std::min(cutoffHz, L.mapView ? 2400.f : 3200.f);
            if (L.mapView) baseGain *= 0.55f;
            p.interiorSend = 0.04f;
        } else {
            // Outside battlefield sounds heard through armor: damped high-end without crushing 25mm autocannon snap.
            float hullCutoff = (cat == SpatialCategory::HeavyBlast) ? 2400.f
                             : (cat == SpatialCategory::Autocannon) ? 4200.f
                             : (cat == SpatialCategory::SmallArms)  ? 3800.f
                                                                    : 3000.f;
            cutoffHz = std::min(cutoffHz, hullCutoff);
            baseGain *= (dist < 15.f) ? 0.94f : 0.85f;
            p.interiorSend = (cat == SpatialCategory::HeavyBlast && dist < 120.f) ? 0.16f : 0.06f;
        }
    } else {
        // Open hatch / Chase / External: full crisp air + terrain slap-back echo for loud shots/explosions!
        if (isOwnGunfire && (soundIdx == 27 || soundIdx == 5)) {
            baseGain *= 1.15f;
        } else if (!isLoop && cat == SpatialCategory::Autocannon) {
            baseGain *= 1.08f;
        }
        if (!isLoop && (cat == SpatialCategory::HeavyBlast || cat == SpatialCategory::Autocannon)) {
            p.exteriorEchoSend = (cat == SpatialCategory::HeavyBlast) ? 0.24f : 0.16f;
        }
    }

    p.airCutoffHz = cutoffHz;
    p.gainL = baseGain * rearGain * panL;
    p.gainR = baseGain * rearGain * panR;
    return p;
}

// Runtime lifecycle & hooks.
void SpatialAudioInstallHooks();
void SpatialAudioShutdown();
void SpatialAudioOnMissionStart();
void SpatialAudioOnMissionEnd();
void SpatialAudioUpdateListener();
void SpatialAudioSetPaused(bool paused);
void SpatialAudioOnSettingsChanged();

// Explicit one-shot trigger (used by hit_feedback.cpp so custom vol/pitch work in both 3D & stock modes).
void SpatialAudioPlayOneShot(int32_t soundIdx, int32_t x, int32_t y, int32_t z,
                             int32_t volPct = 100, int32_t pitchPct = 0);

// Play a crew intercom line, replacing the one in progress: either a drop-in Sound\tc_spotter\<name>.wav
// (or tc_spotter\<name>.wav), or stock Game\speech clips run together, e.g. "V4017+V4019".
// Centered stereo, scaled by Master * Voice volume. Returns false silently if a file is absent.
bool SpatialAudioPlayVoiceFile(const char* spec);
int32_t SpatialAudioVoiceTicksLeft(); // 1/100 s of that line still to play, 0 when silent

// Live telemetry for F12 Audio Mixer window.
struct SpatialAudioStats {
    bool active = false;
    int  loadedWavs = 0;
    int  activeOneShots = 0;
    int  activeLoops = 0;
    int  queuedDelayed = 0;
    bool buttonedUp = true;
};
SpatialAudioStats SpatialAudioGetStats();

// One of the game's own recordings as 48 kHz mono.
bool SpatialLoadRecording(const char* name, std::vector<float>& pcm);

} // namespace m1
