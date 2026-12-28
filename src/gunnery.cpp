#include "proving_grounds.h"
#include "gunnery.h"
#include "crew_loss.h"
#include "combat_ai.h"
#include "common.h"
#include "patch.h"
#include "realistic_sight.h"
#include "spatial_audio.h"
#include "strongpoint.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace m1 {

namespace {

constexpr double kAngleUnitsPerDeg = 4294967296.0 / 360.0; // 2^32 = 360 deg
constexpr double kMaxM1SlewDegS    = 42.0;                 // Real M1A2 max turret traverse (~40-42 deg/s)
constexpr double kMaxM1PitchDegS   = 22.0;                 // Real M1A2 max gun elevation (~20-25 deg/s)
constexpr int32_t kMaxFcsLeadFp    = 35 * 256;             // 35 m/s (~126 km/h) max cross-speed clamp
constexpr int32_t kMaxAirLeadFp    = 130 * 256;            // with an aircraft in the sight: a Su-25 crosses at 75 to 100 m/s

using MouseToStickFn = void(__cdecl*)(const int32_t* vpRect, int32_t scaleX, int32_t scaleY);
using MulDivFnType   = int32_t(__cdecl*)(int32_t a, int32_t b, int32_t c);
using SinMulFnType   = int32_t(__cdecl*)(int32_t val, int32_t angle32);

// Sub-pixel mouse state updated from SDL3 events
float  g_mouseGameX   = 320.0f;
float  g_mouseGameY   = 240.0f;
double g_rawAccumDx   = 0.0;
double g_rawAccumDy   = 0.0;
double g_lookDx       = 0.0; // the same for the views that only look around
double g_lookDy       = 0.0;
bool   g_relModeOn    = false;
bool   g_lockOn       = false;

// Active player gunner state (identified from 0x43594F GPS/GAS sight handler)
void*  g_playerTankData   = nullptr;
void*  g_playerTankObj    = nullptr;
bool   g_gunnerInputReady = false;
bool   g_zoom10x          = false;
double g_preciseYawRate   = 0.0; // angle units / sec (Precision Stick)
double g_precisePitchRate = 0.0; // angle units / sec (Precision Stick)
double g_yawFracAccum     = 0.0;
double g_pitchFracAccum   = 0.0;
double g_pendingRawYaw    = 0.0; // angle units (Direct Raw Mouse)
double g_pendingRawPitch  = 0.0; // angle units (Direct Raw Mouse)

// Smooth FCS exponential moving average of player turret angular rate (angle units / sec)
double g_fcsOmegaEma      = 0.0;
uint64_t g_lastSightMs    = 0;

GunneryTelemetry g_tel{};

static double SmoothStickCurve(double n, double deadzone) {
    double a = std::fabs(n);
    if (a <= deadzone) return 0.0;
    double t = (a - deadzone) / (1.0 - deadzone);
    t = std::clamp(t, 0.0, 1.0);
    // Gentle linear base for ultra-fine long-range micro-tracking + smooth cubic ramp toward edges
    double mag = 0.12 * t + 0.88 * t * t * t;
    return (n < 0.0) ? -mag : mag;
}

} // namespace

static bool LookingView() {
    const int view = mem<int32_t>(addr::g_CurrentView);
    return g_stats.inGlide3D && (view == 5 || view == 7);
}

// The vision blocks (0x436660) and the binoculars (0x43723D). The stock game turned them with a stick, like the turret:
// the further the cursor from the middle, the faster. The handlers limit the height themselves right after this.
static void __cdecl Hook_LookMouse(const int32_t* vpRect, int32_t scaleX, int32_t scaleY) {
    static uint64_t last = 0;
    const uint64_t now = SDL_GetTicks();
    if (now - last > 250 || !last) { // he just took them up: no click needed. The right button still frees the mouse
        mem<uint32_t>(addr::g_GunnerMouseActive) = 1;
        g_lookDx = g_lookDy = 0;
    }
    last = now;
    reinterpret_cast<MouseToStickFn>(addr::MouseToStick)(vpRect, scaleX, scaleY);
    if (!mem<uint32_t>(addr::g_GunnerMouseActive)) { g_lookDx = g_lookDy = 0; return; }
    mem<int32_t>(0x750E50) = mem<int32_t>(0x750E54) = 0;
    const auto me = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(addr::g_PlayerVehicleId));
    const auto td = me >= 0x10000 ? mem<uint32_t>(me + 0x288) : 0;
    if (td < 0x10000) return;
    const double step = lookStep(mem<int32_t>(addr::g_CurrentView) == 7, std::clamp(g_cfg.gunnerMouseSens, .25f, 3.f)) * kAngleUnitsPerDeg;
    mem<uint32_t>(td + 0x128) -= uint32_t(int64_t(g_lookDx * step));
    const double up = -std::clamp(g_lookDy * step, -40 * kAngleUnitsPerDeg, 40 * kAngleUnitsPerDeg);
    if (BinocularsActive()) BinocularsTurn(float(up / kAngleUnitsPerDeg * 3 / 8)); // the share the game passes on, held steady there
    else mem<uint32_t>(td + 0x12c) += uint32_t(int64_t(up));
    g_lookDx = g_lookDy = 0;
}

// Called from naked thunk at 0x43594F (replaces call 0x434980 inside Gunner Primary/Aux Sight)
extern "C" void __cdecl Impl_GunnerMouseUpdate(
    const int32_t* vpRect, int32_t scaleX, int32_t scaleY, void* tankObj, void* tankData) {

    // Always run stock MouseToStick so click-to-capture (0x493558), right-click release,
    // fire/lase buttons (0x750E70), and viewport bounds stay 100% authentic.
    reinterpret_cast<MouseToStickFn>(addr::MouseToStick)(vpRect, scaleX, scaleY);
    if (mem<int>(0x750E50) || mem<int>(0x750E54) || (mem<int>(0x750E70) & 3)) crew_loss::turretTried();

    g_playerTankObj  = tankObj;
    g_playerTankData = tankData;
    g_lastSightMs    = SDL_GetTicks();

    bool active = (mem<uint32_t>(addr::g_GunnerMouseActive) != 0);
    bool is10x  = false;
    if (tankData) {
        is10x = (*reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(tankData) + 0x100) == 1);
    }
    g_zoom10x          = is10x;
    g_tel.sightActive  = active;
    g_tel.zoom10x      = is10x;

    if (!active || g_cfg.gunnerMouseMode == GUNNER_STOCK_1998 || !vpRect) {
        g_gunnerInputReady = false;
        g_preciseYawRate   = 0.0;
        g_precisePitchRate = 0.0;
        g_pendingRawYaw    = 0.0;
        g_pendingRawPitch  = 0.0;
        g_rawAccumDx       = 0.0;
        g_rawAccumDy       = 0.0;
        g_tel.stickNormX   = 0.0f;
        g_tel.stickNormY   = 0.0f;
        return;
    }

    float sens = std::clamp(g_cfg.gunnerMouseSens, 0.25f, 3.0f);
    g_gunnerInputReady = true;

    if (g_cfg.gunnerMouseMode == GUNNER_PRECISION_STICK) {
        // Sub-pixel floating-point distance from viewport center (eliminates 640x480 quantization
        // and the stock integer /8 truncation deadzone in 10x zoom!)
        double left = static_cast<double>(vpRect[5]); // +0x14
        double top  = static_cast<double>(vpRect[6]); // +0x18
        double w    = std::max(1.0, static_cast<double>(vpRect[7])); // +0x1C
        double h    = std::max(1.0, static_cast<double>(vpRect[8])); // +0x20
        double cx   = left + w * 0.5;
        double cy   = top  + h * 0.5;

        double nx = std::clamp((static_cast<double>(g_mouseGameX) - cx) / (w * 0.5), -1.0, 1.0);
        double ny = std::clamp((static_cast<double>(g_mouseGameY) - cy) / (h * 0.5), -1.0, 1.0);
        g_tel.stickNormX = static_cast<float>(nx);
        g_tel.stickNormY = static_cast<float>(ny);

        // Tiny 0.8% deadzone (~2-3 physical pixels at 1080p) vs stock ~80px deadzone
        double sx = SmoothStickCurve(nx, 0.008);
        double sy = SmoothStickCurve(ny, 0.008);

        // Positive mouse X (right) -> negative yaw (matches stock 0x435A37 neg eax)
        // Positive mouse Y (down)  -> negative pitch (matches stock 0x434AD0 neg eax)
        double maxYawDegS   = (is10x ? 12.0 : 34.0) * sens;
        double maxPitchDegS = (is10x ?  6.0 : 16.0) * sens;
        maxYawDegS   = std::min(maxYawDegS,   kMaxM1SlewDegS);
        maxPitchDegS = std::min(maxPitchDegS, kMaxM1PitchDegS);

        g_preciseYawRate   = -sx * maxYawDegS   * kAngleUnitsPerDeg;
        g_precisePitchRate = -sy * maxPitchDegS * kAngleUnitsPerDeg;
    } else if (g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW) {
        // Direct 1:1 raw SDL relative mouse delta aiming (auto-scaled for 3x vs 10x zoom)
        double degPerPx = (is10x ? 0.015 : 0.048) * sens;
        g_pendingRawYaw   += -g_rawAccumDx * degPerPx * kAngleUnitsPerDeg;
        g_pendingRawPitch += -g_rawAccumDy * degPerPx * kAngleUnitsPerDeg;
        g_rawAccumDx = 0.0;
        g_rawAccumDy = 0.0;
        g_tel.stickNormX = 0.0f;
        g_tel.stickNormY = 0.0f;
    }
}

extern "C" int32_t __cdecl Impl_TurretYawMulDiv(
    int32_t rate, int32_t dt, int32_t denom, void* tankObj, void* tankData) {

    int32_t stockDelta = reinterpret_cast<MulDivFnType>(addr::MulDivFn)(rate, dt, denom);

    // Never touch AI tanks or non-player vehicles
    if (!tankData || tankData != g_playerTankData) {
        return stockDelta;
    }
    g_playerTankObj = tankObj;

    // Track player tank speed for telemetry
    if (tankObj) {
        const uint8_t* t = static_cast<const uint8_t*>(tankObj);
        float vx = *reinterpret_cast<const int32_t*>(t + 0x58) / 256.0f;
        float vz = *reinterpret_cast<const int32_t*>(t + 0x60) / 256.0f;
        g_tel.tankSpeedMps = std::sqrt(vx * vx + vz * vz);
    }

    int32_t delta = stockDelta;
    uint64_t nowMs = SDL_GetTicks();
    bool sightRecent = (nowMs - g_lastSightMs < 120);
    bool useOverride = g_gunnerInputReady && sightRecent &&
                       (mem<uint32_t>(addr::g_GunnerMouseActive) != 0) &&
                       (g_cfg.gunnerMouseMode != GUNNER_STOCK_1998);

    double dtSec = std::clamp(static_cast<double>(dt) / std::max(1.0, static_cast<double>(denom)), 0.001, 0.25);

    if (useOverride) {
        if (g_cfg.gunnerMouseMode == GUNNER_PRECISION_STICK) {
            g_yawFracAccum += g_preciseYawRate * dtSec;
            double whole = std::trunc(g_yawFracAccum);
            g_yawFracAccum -= whole;
            delta = static_cast<int32_t>(whole);
        } else if (g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW) {
            double maxStep = kMaxM1SlewDegS * kAngleUnitsPerDeg * dtSec;
            double step = std::clamp(g_pendingRawYaw, -maxStep, maxStep);
            g_pendingRawYaw -= step;
            g_yawFracAccum += step;
            double whole = std::trunc(g_yawFracAccum);
            g_yawFracAccum -= whole;
            delta = static_cast<int32_t>(whole);
        }
    } else {
        g_yawFracAccum = 0.0;
    }

    // Update Smooth FCS exponential moving average (0.45s time constant)
    double instOmega = static_cast<double>(delta) / dtSec;
    double alpha = 1.0 - std::exp(-dtSec / 0.45);
    g_fcsOmegaEma += alpha * (instOmega - g_fcsOmegaEma);

    g_tel.instOmegaDegS   = static_cast<float>(instOmega / kAngleUnitsPerDeg);
    g_tel.smoothOmegaDegS = static_cast<float>(g_fcsOmegaEma / kAngleUnitsPerDeg);
    return delta;
}

extern "C" int32_t __cdecl Impl_GunPitchMulDiv(
    int32_t rate, int32_t dt, int32_t denom, void* tankObj, void* tankData) {

    int32_t stockDelta = reinterpret_cast<MulDivFnType>(addr::MulDivFn)(rate, dt, denom);

    if (!tankData || tankData != g_playerTankData) {
        return stockDelta;
    }

    uint64_t nowMs = SDL_GetTicks();
    bool sightRecent = (nowMs - g_lastSightMs < 120);
    bool useOverride = g_gunnerInputReady && sightRecent &&
                       (mem<uint32_t>(addr::g_GunnerMouseActive) != 0) &&
                       (g_cfg.gunnerMouseMode != GUNNER_STOCK_1998);

    if (!useOverride) {
        g_pitchFracAccum = 0.0;
        return stockDelta;
    }

    double dtSec = std::clamp(static_cast<double>(dt) / std::max(1.0, static_cast<double>(denom)), 0.001, 0.25);

    if (g_cfg.gunnerMouseMode == GUNNER_PRECISION_STICK) {
        g_pitchFracAccum += g_precisePitchRate * dtSec;
        double whole = std::trunc(g_pitchFracAccum);
        g_pitchFracAccum -= whole;
        return static_cast<int32_t>(whole);
    } else if (g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW) {
        double maxStep = kMaxM1PitchDegS * kAngleUnitsPerDeg * dtSec;
        double step = std::clamp(g_pendingRawPitch, -maxStep, maxStep);
        g_pendingRawPitch -= step;
        g_pitchFracAccum += step;
        double whole = std::trunc(g_pitchFracAccum);
        g_pitchFracAccum -= whole;
        return static_cast<int32_t>(whole);
    }
    return stockDelta;
}

// A living aircraft within 3 degrees of the gun.
static bool AircraftInSight(const uint8_t* tank) {
    const auto p = uint32_t(reinterpret_cast<uintptr_t>(tank));
    const int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (o < 0x10000 || (mem<int>(o + 0x38) != 9 && mem<int>(o + 0x38) != 14)) continue;
        const auto data = mem<uint32_t>(o + 0x288);
        if (data < 0x10000 || !mem<uint8_t>(data + 0x30)) continue;
        int yaw = 0, pitch = 0, range = 0;
        reinterpret_cast<void(__cdecl*)(int, int, int, int, int, int, int*, int*, int*)>(0x4064F0)(
            mem<int>(o + 0x40), mem<int>(o + 0x44), mem<int>(o + 0x48), mem<int>(p + 0x40), mem<int>(p + 0x44), mem<int>(p + 0x48), &yaw, &pitch, &range);
        if (std::abs(int(uint32_t(yaw) - mem<uint32_t>(p + 0x78)) / 11930465) < 3) return true;
    }
    return false;
}

extern "C" int32_t __cdecl Impl_ShellLeadSinMul(
    int32_t lasedRange, int32_t stockOmega, void* shooterTank) {

    auto origSinMul = reinterpret_cast<SinMulFnType>(addr::SinMulFn);
    int32_t stockLead = origSinMul(lasedRange, stockOmega);

    // Only apply FCS lead fix to the player's tank (AI tanks already use lockedTarget velocity)
    if (!shooterTank || shooterTank != g_playerTankObj) {
        return stockLead;
    }

    g_tel.lastLasedRangeM  = static_cast<float>(lasedRange) / 256.0f;
    g_tel.lastStockLeadMps = static_cast<float>(stockLead) / 256.0f;

    int32_t outLead = stockLead;
    if (g_cfg.ballisticLeadMode == LEAD_MANUAL) {
        outLead = 0;
    } else if (g_cfg.ballisticLeadMode == LEAD_SMOOTH_FCS) {
        // Use 0.45s EMA-smoothed angular tracking rate + physical cross-speed clamp (35 m/s)
        double clampedOmega = std::clamp(g_fcsOmegaEma, -600000000.0, 600000000.0);
        int32_t smoothLead  = origSinMul(lasedRange, static_cast<int32_t>(clampedOmega));
        const int32_t most = AircraftInSight(static_cast<const uint8_t*>(shooterTank)) ? kMaxAirLeadFp : kMaxFcsLeadFp;
        outLead = std::clamp(smoothLead, -most, most);
    }

    g_tel.lastLeadMps = static_cast<float>(outLead) / 256.0f;
    return outLead;
}

// ==================== Keep Ammo Selected After the AI Gunner Fires ====================
//
// Outside views 0/3/4/5 (TC pit, GPS, GAS, vision blocks) the 1998 AI gunner (0x416B50) fires the
// player's main gun. FireWeapon (0x416290) clears TankData+0x80 (selected ammo) to -1 after every
// completed shot; the player's sight handler (0x435900) restores it, but the AI path never does.
// Returning to the sight then shows grayed-out ammo, and re-selecting starts a fresh 4-6 s load.
// Here the AI fire path gets the same restore as the player's: the gun keeps a round selected and
// is ready once the normal post-shot reload timer (set by FireWeapon itself) has run out.

namespace {

using FireWeaponFn = int32_t(__cdecl*)(void* vehicle);

constexpr uint32_t kTdAmmoType   = 0x34; // int32 ammoType[6] (-1 terminated); slot 0 = coax, 1..4 = main gun
constexpr uint32_t kTdAmmoCount  = 0x4C; // int32 rounds[6], parallel to ammoType
constexpr uint32_t kTdSelAmmo    = 0x80; // currently selected ammo type, -1 = none (grayed out)
constexpr uint32_t kTdMainSlot   = 0xF4; // last main-gun slot (1..4)
constexpr uint32_t kTdCoaxMode   = 0xFC; // 1 = coax selected

inline int32_t& TdI32(uint8_t* td, uint32_t off) { return *reinterpret_cast<int32_t*>(td + off); }

// Returns slot index of an ammo type in the tank's rack, or -1.
int FindAmmoSlot(uint8_t* td, int32_t ammoType) {
    for (int i = 0; i < 6; ++i) {
        int32_t t = TdI32(td, kTdAmmoType + i * 4);
        if (t == -1) break;
        if (t == ammoType) return i;
    }
    return -1;
}

bool SlotHasRounds(uint8_t* td, int slot) {
    if (slot < 0 || slot >= 6) return false;
    if (TdI32(td, kTdAmmoType + slot * 4) == -1) return false;
    return TdI32(td, kTdAmmoCount + slot * 4) > 0;
}

// Picks the round to keep selected: the one just fired if any remain, else the last main-gun
// choice, else the first main-gun slot that still has rounds. Coax mode keeps coax.
int32_t PickAmmoToKeep(uint8_t* td, int32_t firedType) {
    if (TdI32(td, kTdCoaxMode) != 0) {
        return SlotHasRounds(td, 0) ? TdI32(td, kTdAmmoType) : -1;
    }
    int firedSlot = FindAmmoSlot(td, firedType);
    if (firedSlot >= 1 && firedSlot <= 4 && SlotHasRounds(td, firedSlot)) {
        return firedType;
    }
    int lastSlot = TdI32(td, kTdMainSlot);
    if (lastSlot >= 1 && lastSlot <= 4 && SlotHasRounds(td, lastSlot)) {
        return TdI32(td, kTdAmmoType + lastSlot * 4);
    }
    for (int s = 1; s <= 4; ++s) {
        if (SlotHasRounds(td, s)) return TdI32(td, kTdAmmoType + s * 4);
    }
    return -1;
}

} // namespace

extern "C" int32_t __cdecl Hook_AiFireWeapon(void* vehicle) {
    auto fire = reinterpret_cast<FireWeaponFn>(addr::FireWeapon);
    if (!vehicle) {
        return fire(vehicle);
    }
    uint8_t* veh = static_cast<uint8_t*>(vehicle);
    if (*reinterpret_cast<int32_t*>(veh) != mem<int32_t>(addr::g_PlayerVehicleId)) {
        if (range::holdFire(vehicle) || strongpoint::holdsFire(uint32_t(reinterpret_cast<uintptr_t>(vehicle)))) return 0;
        // Non-player AI vehicles: apply OPFOR night/low-visibility gunnery degradation when active.
        return CombatAIWrapAiFireWeapon(vehicle, fire);
    }
    if (!range::prepareBunkerDrill(vehicle)) return 0;
    if (!g_cfg.keepAmmoAfterAiFire) {
        return CombatAIWrapAiFireWeapon(vehicle,fire);
    }
    uint8_t* td = *reinterpret_cast<uint8_t**>(veh + 0x288);
    if (!td) {
        return fire(vehicle);
    }

    int32_t ammoBefore = TdI32(td, kTdSelAmmo);
    int32_t fired = CombatAIWrapAiFireWeapon(vehicle,fire);

    if (ammoBefore < 0 || TdI32(td, kTdSelAmmo) != -1) {
        return fired; // nothing was selected, or the selection survived (burst still in progress)
    }
    int32_t keep = PickAmmoToKeep(td, ammoBefore);
    if (keep < 0) {
        return fired; // genuinely out of main-gun ammo
    }
    TdI32(td, kTdSelAmmo) = keep;
    int keepSlot = FindAmmoSlot(td, keep);
    if (keepSlot >= 1 && keepSlot <= 4) {
        TdI32(td, kTdMainSlot) = keepSlot;
    }
    g_tel.ammoKeptCount++;
    g_tel.lastKeptAmmo = keep;
    if (g_tel.ammoKeptCount <= 8) {
        LogPrintf("[GUNNERY] AI gunner fired ammo %d; kept ammo %d selected (no reload penalty on return)\n",
                  ammoBefore, keep);
    }
    return fired;
}

// ==================== The Player's Trigger ====================
//
// The coax fires six rounds 0.16 s apart and then rests a second (weapon row 49), for the player and the AI alike.
// These two calls are the player's own trigger, so the AI crews are not affected.
extern "C" int32_t __cdecl Hook_PlayerFireWeapon(void* vehicle) {
    auto fire = reinterpret_cast<FireWeaponFn>(addr::FireWeapon);
    auto* veh = static_cast<uint8_t*>(vehicle);
    uint8_t* td = veh ? *reinterpret_cast<uint8_t**>(veh + 0x288) : nullptr;
    constexpr int kCoax = 49;
    if (!td || !TdI32(td, kTdCoaxMode) || TdI32(td, kTdAmmoType) != kCoax) return fire(vehicle);

    const uint32_t now = mem<uint32_t>(addr::g_GameTicks);
    static FullAuto gun;
    if (!gun.fires(now, kCoaxRate)) return 0;
    auto& ready = *reinterpret_cast<uint32_t*>(veh + 0x7E0);
    ready = now;
    // The stock recording is a whole burst. Here every round has its own sound.
    int* sounds = &mem<int>(0x46AE38 + kCoax * 0x70 + 26 * 4);
    const int first = std::exchange(sounds[0], -1), later = std::exchange(sounds[1], -1);
    const int32_t before = TdI32(td, kTdAmmoCount);
    const int32_t fired = fire(vehicle);
    sounds[0] = first;
    sounds[1] = later;
    if (TdI32(td, kTdAmmoCount) >= before) return fired;
    ready = now + int(6000 / kCoaxRate);
    ++g_tel.coaxRounds;
    const int at[] = {*reinterpret_cast<int*>(veh + 0x40), *reinterpret_cast<int*>(veh + 0x44) + 468, *reinterpret_cast<int*>(veh + 0x48)};
    if (g_cfg.spatialAudio3D) SpatialAudioPlayOneShot(kSoundCoaxRound, at[0], at[1], at[2]);
    // The other PCs, and the stock sound engine here, get the recording as often as it lasts.
    static uint32_t recording = 0;
    if (now - recording >= 74) {
        recording = now;
        if (!g_cfg.spatialAudio3D) SpatialAudioPlayOneShot(first, at[0], at[1], at[2]);
        reinterpret_cast<void(__cdecl*)(int, int, int, int)>(0x458900)(first, at[0], at[1], at[2]);
    }
    return fired;
}

// ==================== Register-Preserving Naked x86 Thunks ====================

// 0x43594F: call 0x434980(vpRect, scaleX, scaleY) with ebx=tankObj, edi=tankData
__attribute__((naked)) static void Thunk_GunnerMouseUpdate() {
    asm volatile(
        "pushl %%edi\n\t"          // arg4: tankData
        "pushl %%ebx\n\t"          // arg3: tankObj
        "pushl 20(%%esp)\n\t"      // arg2: scaleY (orig esp+12, +8 pushed = +20)
        "pushl 20(%%esp)\n\t"      // arg1: scaleX (orig esp+8,  +12 pushed = +20)
        "pushl 20(%%esp)\n\t"      // arg0: vpRect (orig esp+4,  +16 pushed = +20)
        "call _Impl_GunnerMouseUpdate\n\t"
        "addl $20, %%esp\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// 0x41705D / 0x41728C: call MulDiv(rate, dt, denom) with esi=tankObj, edi=tankData
__attribute__((naked)) static void Thunk_TurretYawMulDiv() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl %%edi\n\t"          // arg4: tankData
        "pushl %%esi\n\t"          // arg3: tankObj
        "pushl 28(%%esp)\n\t"      // arg2: denom (orig esp+12, +16 pushed = +28)
        "pushl 28(%%esp)\n\t"      // arg1: dt    (orig esp+8,  +20 pushed = +28)
        "pushl 28(%%esp)\n\t"      // arg0: rate  (orig esp+4,  +24 pushed = +28)
        "call _Impl_TurretYawMulDiv\n\t"
        "addl $20, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// 0x4170A1 / 0x4172CA: call MulDiv(rate, dt, denom) with esi=tankObj, edi=tankData
__attribute__((naked)) static void Thunk_GunPitchMulDiv() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl %%edi\n\t"          // arg4: tankData
        "pushl %%esi\n\t"          // arg3: tankObj
        "pushl 28(%%esp)\n\t"      // arg2: denom
        "pushl 28(%%esp)\n\t"      // arg1: dt
        "pushl 28(%%esp)\n\t"      // arg0: rate
        "call _Impl_GunPitchMulDiv\n\t"
        "addl $20, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// 0x406B74: call SinMul(lasedRange, stockOmega); shooterTank* is at [orig_esp + 0x60]
__attribute__((naked)) static void Thunk_ShellLeadSinMul() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl 0x68(%%esp)\n\t"    // arg2: shooterTank* (orig esp+0x60, +8 pushed = +0x68)
        "pushl 20(%%esp)\n\t"      // arg1: stockOmega   (orig esp+8,    +12 pushed = +20)
        "pushl 20(%%esp)\n\t"      // arg0: lasedRange   (orig esp+4,    +16 pushed = +20)
        "call _Impl_ShellLeadSinMul\n\t"
        "addl $12, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

void GunneryInstallHooks() {
    InstallCall(addr::CallGunnerMouseStick,  reinterpret_cast<void*>(&Thunk_GunnerMouseUpdate));
    InstallCall(addr::CallStabYawMulDiv,     reinterpret_cast<void*>(&Thunk_TurretYawMulDiv));
    InstallCall(addr::CallDirectYawMulDiv,   reinterpret_cast<void*>(&Thunk_TurretYawMulDiv));
    InstallCall(addr::CallStabPitchMulDiv,   reinterpret_cast<void*>(&Thunk_GunPitchMulDiv));
    InstallCall(addr::CallDirectPitchMulDiv, reinterpret_cast<void*>(&Thunk_GunPitchMulDiv));
    InstallCall(addr::CallShellLeadSinMul,   reinterpret_cast<void*>(&Thunk_ShellLeadSinMul));

    for (uint32_t site : {0x436660u, 0x43723Du})
        if (!InstallCallVerified(site, addr::MouseToStick, reinterpret_cast<void*>(&Hook_LookMouse)))
            LogPrintf("[GUNNERY] Unknown look code at %08X, it keeps the stock stick\n", site);

    // AI gunner fire paths (cdecl FireWeapon(Vehicle*), caller cleans stack -> direct C hook is safe)
    for (uint32_t site : { addr::CallAiFireVehicleA, addr::CallAiFireVehicleB,
                           addr::CallAiFireOtherA,   addr::CallAiFireOtherB,
                           addr::CallAiFireOtherC,   addr::CallAiFireOtherD }) {
        InstallCallVerified(site, addr::FireWeapon, reinterpret_cast<void*>(&Hook_AiFireWeapon));
    }

    if (!InstallCallVerified(0x43528C, addr::FireWeapon, reinterpret_cast<void*>(&Hook_PlayerFireWeapon)) ||
        !InstallCallVerified(0x435AAB, addr::FireWeapon, reinterpret_cast<void*>(&Hook_PlayerFireWeapon)))
        LogPrintf("[GUNNERY] Unknown trigger code, the coax keeps its stock bursts\n");

    LogPrintf("[GUNNERY] Installed precision mouse, ballistic FCS & AI-gunner ammo hooks (mouseMode=%d sens=%.2f leadMode=%d keepAmmo=%d)\n",
              g_cfg.gunnerMouseMode, g_cfg.gunnerMouseSens, g_cfg.ballisticLeadMode, g_cfg.keepAmmoAfterAiFire ? 1 : 0);
}

void GunneryOnMouseMotion(float gameFloatX, float gameFloatY, float relDx, float relDy) {
    if (LookingView() && !mem<int32_t>(addr::g_GamePaused)) { g_lookDx += relDx; g_lookDy += relDy; }
    g_mouseGameX = gameFloatX;
    g_mouseGameY = gameFloatY;
    if (g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW &&
        mem<uint32_t>(addr::g_GunnerMouseActive) != 0) {
        g_rawAccumDx += static_cast<double>(relDx);
        g_rawAccumDy += static_cast<double>(relDy);
    } else {
        g_rawAccumDx = 0.0;
        g_rawAccumDy = 0.0;
    }
}

void GunnerySyncRelativeMouse(SDL_Window* win, bool overlayOpen) {
    if (!win) return;
    int view = mem<int32_t>(addr::g_CurrentView);
    bool inGunnerSight = (g_stats.inGlide3D && (view == 3 || view == 4));
    bool sightCaptured = (mem<uint32_t>(addr::g_GunnerMouseActive) != 0);
    bool aiming = !overlayOpen && mem<uint32_t>(addr::g_AppActive) != 0 && inGunnerSight && sightCaptured;
    const bool looking = !overlayOpen && mem<uint32_t>(addr::g_AppActive) != 0 && LookingView() && sightCaptured &&
                         !mem<int32_t>(addr::g_GamePaused);
    bool wantRel = looking || (aiming && g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW);
    // The smooth stick needs a cursor that moves, so it is only held inside the window.
    bool wantLock = aiming && g_cfg.lockMouse && !mem<int32_t>(addr::g_GamePaused);
    if (wantLock != g_lockOn) {
        g_lockOn = wantLock;
        if (!SDL_SetWindowMouseGrab(win, wantLock)) LogPrintf("[GUNNERY] Mouse lock failed: %s\n", SDL_GetError());
        else LogPrintf("[GUNNERY] Mouse %s\n", wantLock ? "locked to the window" : "free");
    }
    if (wantRel != g_relModeOn) {
        g_relModeOn = wantRel;
        SDL_SetWindowRelativeMouseMode(win, wantRel);
        // Back at the roof gun the cursor is a stick again. In the middle it leaves the gun still.
        if (!wantRel && g_stats.inGlide3D && view == 6 && !overlayOpen && mem<uint32_t>(addr::g_AppActive)) {
            int w = 0, h = 0;
            if (SDL_GetWindowSize(win, &w, &h)) SDL_WarpMouseInWindow(win, w * .5f, h * .5f);
        }
        g_rawAccumDx = 0.0;
        g_rawAccumDy = 0.0;
        g_pendingRawYaw = 0.0;
        g_pendingRawPitch = 0.0;
    }
}

void GunneryGetTelemetry(GunneryTelemetry& out) {
    out = g_tel;
    if (SDL_GetTicks() - g_lastSightMs > 250) {
        out.sightActive = false;
    }
}

} // namespace m1
