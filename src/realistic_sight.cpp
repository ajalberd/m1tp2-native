#include "realistic_sight.h"
#include "forest_cover.h"
#include "spatial_audio.h"
#include "tc_spotter.h"
#include "tc_gun.h"
#include "crew.h"
#include "combat_ai.h"
#include "common.h"
#include "patch.h"
#include "glide_gl.h"
#include "hit_feedback.h"
#include "radio_chatter.h"
#include "vehicle_damage.h"
#include "video_sdl.h"
#include <windows.h>
#include <initializer_list>
#include <imgui.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace m1 {
namespace {

using FindObjFn   = uint8_t*(__cdecl*)(int32_t);
using SetCameraFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);

constexpr uint32_t kGpsSetCameraSite = 0x435B72; // GPS view: SetCamera(..., zoom = 10x ? 0x2800 : 0xC00)
constexpr uint32_t kSetCamera        = 0x43F6F0; // zoom clamped to [0x100, 0x4000], 0x200 = 1x

// Projection: screen offset (640x480 units) = 512 * zoom * tan(angle). True field across the
// realistic eyepiece radius: zoom = R / (512 * tan(field / 2)), stored as zoom * 512.
constexpr float kWideFieldDeg   = 18.0f; // GPS 3x
constexpr float kNarrowFieldDeg = 6.0f;  // GPS 10x
constexpr float kGasFieldDeg    = 8.0f;  // GAS (F5) backup telescope 8x

int32_t ZoomForField(float fieldDeg) {
    float halfRad = fieldDeg * .5f * 3.14159265f / 180.f;
    return static_cast<int32_t>(std::lround(kSightRadius / std::tan(halfRad)));
}

bool ValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000u && v < 0x80000000u;
}

const uint8_t* PlayerObject() {
    int32_t id = mem<int32_t>(addr::g_PlayerVehicleId);
    if (!id) return nullptr;
    const uint8_t* o = reinterpret_cast<FindObjFn>(addr::FindObjectById)(id);
    return ValidPtr(o) ? o : nullptr;
}

int32_t __cdecl Hook_GpsSetCamera(int32_t a0, int32_t a1, int32_t a2, int32_t a3, int32_t a4, int32_t a5,
                                  int32_t zoom) {
    int32_t view = mem<int32_t>(addr::g_CurrentView);
    if (g_cfg.realisticSight && view == 3)
        zoom = ZoomForField(zoom >= 0x2000 ? kNarrowFieldDeg : kWideFieldDeg);
    else if (g_cfg.realisticSight && view == 4)
        zoom = ZoomForField(kGasFieldDeg);
    return reinterpret_cast<SetCameraFn>(kSetCamera)(a0, a1, a2, a3, a4, a5, zoom);
}

constexpr uint32_t kBinocularCameraSite = 0x4373B2, kBinocularSkySite = 0x4373D1, kDrawSky = 0x446EC0;
SteadyView g_steady;
float g_steadyTurn = 0;
uint64_t g_steadyMs = 0;

float AngleDeg(int32_t a) { return static_cast<float>(a) * (360.f / 4294967296.f); }
int32_t DegAngle(float d) { return static_cast<int32_t>(static_cast<double>(d) * (4294967296. / 360.)); }

int32_t __cdecl Hook_BinocularSetCamera(int32_t x, int32_t y, int32_t z, int32_t yaw, int32_t pitch, int32_t roll, int32_t zoom) {
    const uint8_t* player = PlayerObject();
    const uint8_t* td = player ? *reinterpret_cast<const uint8_t* const*>(player + 0x288) : nullptr;
    if (!BinocularsActive() || !ValidPtr(td)) {
        g_steady.on = false;
    } else {
        const uint64_t now = SDL_GetTicks();
        const float dt = static_cast<float>(now - g_steadyMs) * .001f;
        if (dt > .5f && !mem<uint32_t>(addr::g_GamePaused)) g_steady.on = false; // he just took them up
        g_steadyMs = now;
        // The game has set pitch = slope + 3/8 (look - slope).
        const float stock = AngleDeg(pitch), look = AngleDeg(*reinterpret_cast<const int32_t*>(td + 0x12C));
        g_steady.step(stock, (8 * stock - 3 * look) / 5, AngleDeg(roll), std::exchange(g_steadyTurn, 0.f), std::fmin(dt, .1f));
        static const bool measure = GetEnvironmentVariableA("M1TP2_RANGE_SWAY", nullptr, 0) != 0;
        if (measure) LogPrintf("[STEADY] %llu %.4f %.4f %.4f %.4f %.4f\n", static_cast<unsigned long long>(now), stock, g_steady.pitch,
                               g_steady.ground, AngleDeg(roll), g_steady.lean);
        pitch = DegAngle(g_steady.pitch);
        roll = DegAngle(g_steady.lean);
    }
    return reinterpret_cast<SetCameraFn>(kSetCamera)(x, y, z, yaw, pitch, roll, zoom);
}
void __cdecl Hook_BinocularSky(int32_t surface, int32_t a1, int32_t yaw, int32_t pitch, int32_t roll) {
    if (g_steady.on) pitch = DegAngle(g_steady.pitch), roll = DegAngle(g_steady.lean);
    reinterpret_cast<void(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t)>(kDrawSky)(surface, a1, yaw, pitch, roll);
}

// Eye vs exit pupil: a damped spring (the gunner's brow on the pad) driven by hull pitch/roll rates,
// main-gun recoil and hit jolts.
struct EyeState {
    float x = 0, y = 0, vx = 0, vy = 0;
    float lastPitch = 0, lastRoll = 0, ratePitch = 0, rateRoll = 0;
    uint64_t lastMs = 0;
    int32_t lastShot = -1;
    bool init = false;
};
EyeState g_eye;
SightEye g_sightEye;
SightGeometry g_geom;

} // namespace

void BinocularsTurn(float degrees) { g_steadyTurn += degrees; }

bool RealisticSightActive() {
    int32_t view = mem<int32_t>(addr::g_CurrentView);
    return g_cfg.realisticSight && g_stats.inGlide3D && (view == 3 || view == 4);
}

bool BinocularsActive() {
    return g_cfg.realisticSight && g_stats.inGlide3D && mem<int32_t>(addr::g_CurrentView) == 7;
}

int RealisticSightBlankState() {
    const uint8_t* player = PlayerObject();
    const uint8_t* td = player ? *reinterpret_cast<const uint8_t* const*>(player + 0x288) : nullptr;
    if (!ValidPtr(td)) return 0;
    if (*reinterpret_cast<const uint8_t*>(td + 0x30) == 0) return 1; // destroyed (0x435B7A)
    uint32_t dmg = *reinterpret_cast<const uint32_t*>(td + 0xB4);
    uint32_t tis = *reinterpret_cast<const uint32_t*>(td + 0x104);
    if ((dmg & 8u) != 0 && (tis & 1u) != 0) return 2; // thermal out in thermal mode (0x435B9C)
    return 0;
}

SightEye RealisticSightEye() { return g_sightEye; }
void RealisticSightSetGeometry(const SightGeometry& g) { g_geom = g; }
SightGeometry RealisticSightGetGeometry() { return g_geom; }

void RealisticSightKickEye(float vx, float vy) {
    if (!RealisticSightActive() && !BinocularsActive()) return;
    const float held = BinocularsActive() ? .3f : 1.f; // his hands move the binoculars with his head
    g_eye.vx = std::clamp(g_eye.vx + vx * held, -7.f, 7.f);
    g_eye.vy = std::clamp(g_eye.vy + vy * held, -7.f, 7.f);
}

void RealisticSightOnFrame(int32_t lastPlayerShotTick) {
    uint64_t now = SDL_GetTicks();
    const uint8_t* player = PlayerObject();
    const bool binoculars = BinocularsActive();
    static bool s_binoculars = false;
    if (std::exchange(s_binoculars, binoculars) != binoculars) g_eye = EyeState{};
    if ((!RealisticSightActive() && !binoculars) || !player) {
        g_eye = EyeState{};
        g_sightEye = SightEye{};
        return;
    }
    if (mem<uint32_t>(addr::g_GamePaused) != 0) {
        g_eye.lastMs = now;
        return;
    }
    float pitch = AngleDeg(*reinterpret_cast<const int32_t*>(player + 0x50));
    float roll  = AngleDeg(*reinterpret_cast<const int32_t*>(player + 0x54));
    if (!g_eye.init) {
        g_eye.init = true;
        g_eye.lastMs = now;
        g_eye.lastPitch = pitch;
        g_eye.lastRoll = roll;
        g_eye.lastShot = lastPlayerShotTick;
        if (binoculars) g_eye.y = .4f; // coming up to his eyes
        return;
    }
    float dt = std::clamp(static_cast<float>(now - g_eye.lastMs) * .001f, 0.f, .05f);
    g_eye.lastMs = now;
    if (dt <= 0.f) return;

    auto wrap = [](float d) { return d - 360.f * std::floor((d + 180.f) / 360.f); };
    float rp = wrap(pitch - g_eye.lastPitch) / dt, rr = wrap(roll - g_eye.lastRoll) / dt;
    g_eye.lastPitch = pitch;
    g_eye.lastRoll = roll;
    // Smooth the rates a little (the stock sim steps at 100 Hz, frames may be faster).
    float k = 1.f - std::exp(-dt / .05f);
    g_eye.ratePitch += k * (std::clamp(rp, -60.f, 60.f) - g_eye.ratePitch);
    g_eye.rateRoll  += k * (std::clamp(rr, -60.f, 60.f) - g_eye.rateRoll);

    // Main-gun recoil: the head is thrown off the brow pad, then comes back.
    if (lastPlayerShotTick != g_eye.lastShot) {
        g_eye.lastShot = lastPlayerShotTick;
        g_eye.vy += binoculars ? .8f : 2.6f;
        if (!binoculars) g_eye.vx += (static_cast<float>(SDL_GetTicks() % 7) - 3.f) * .12f;
    }

    // Hull rates push the eye; hit jolts too (the picture already moves, the eye lags behind it).
    float jx = 0.f, jy = 0.f;
    HitFeedbackGetViewShake(jx, jy);
    float targetX = std::clamp(-.010f * g_eye.rateRoll - jx / kSightRadius * 2.5f, -.45f, .45f);
    float targetY = std::clamp(.012f * g_eye.ratePitch + jy / kSightRadius * 2.5f, -.45f, .45f);

    if (binoculars) targetX *= .2f, targetY *= .2f;

    // Damped spring toward the target offset (~2.2 Hz, slightly underdamped). Hand-held binoculars settle without a bounce.
    const float w = 2.f * 3.14159265f * 2.2f, zeta = binoculars ? 1.f : .55f;
    g_eye.vx += (w * w * (targetX - g_eye.x) - 2.f * zeta * w * g_eye.vx) * dt;
    g_eye.vy += (w * w * (targetY - g_eye.y) - 2.f * zeta * w * g_eye.vy) * dt;
    g_eye.x = std::clamp(g_eye.x + g_eye.vx * dt, -.6f, .6f);
    g_eye.y = std::clamp(g_eye.y + g_eye.vy * dt, -.6f, .6f);

    float off = std::sqrt(g_eye.x * g_eye.x + g_eye.y * g_eye.y);
    g_sightEye = SightEye{ g_eye.x, g_eye.y, std::clamp((off - .03f) / .32f, 0.f, 1.f) };
}

void RealisticSightInstallHooks() {
    bool ok = InstallCallVerified(kGpsSetCameraSite, kSetCamera, reinterpret_cast<void*>(&Hook_GpsSetCamera));
    LogPrintf("[SIGHT] Realistic GPS/GAS hook %s (GPS %.0f/%.0f deg, GAS %.0f deg -> zoom %d/%d/%d, stock 3072/10240)\n",
              ok ? "OK" : "FAILED", kWideFieldDeg, kNarrowFieldDeg, kGasFieldDeg,
              ZoomForField(kWideFieldDeg), ZoomForField(kNarrowFieldDeg), ZoomForField(kGasFieldDeg));
    if (!InstallCallVerified(kBinocularCameraSite, kSetCamera, reinterpret_cast<void*>(&Hook_BinocularSetCamera)) ||
        !InstallCallVerified(kBinocularSkySite, kDrawSky, reinterpret_cast<void*>(&Hook_BinocularSky)))
        LogPrintf("[SIGHT] Unknown binocular code, the view is not steadied\n");
}

// GPS data line along the bottom of the field, red LED style: ammo, 4-digit range, ready.
// GAS (view 4, F5) is a pure mechanical optical backup telescope and has no electronic LED line.
namespace {
tc_spotter::Tracker s_spotter{};
tc_spotter::Focus s_focus{};
uint32_t s_layTargetId = 0, s_layTick = 0;  // enemy last under the reticle
struct WatchedShot { int32_t shell = 0; uint32_t target = 0; };
WatchedShot s_shots[8]{};
int s_shotNext = 0;
tc_spotter::Cue s_missCue = tc_spotter::Cue::None;
uint32_t s_missTick = 0;
// Vehicles hit by our main gun, watched until they are finished.
struct HitTarget { uint32_t id = 0, hitTick = 0, deadTick = 0, fireTick = 0; };
HitTarget s_hits[4]{};
int s_hitNext = 0;
constexpr uint32_t kHitWatchTicks = 2000;  // the longest fire burns 13.5 s
constexpr uint32_t kKillSightTicks = 60;   // the crew needs a moment to see the effect
constexpr uint32_t kFireSightTicks = 120;
constexpr uint32_t kStaleCallTicks = 500;

// "Target, cease fire" once the vehicle is finished, "burning" while its fire is still undecided.
tc_spotter::Cue NextHitCue(uint32_t now, bool idle, uint32_t mySide) {
    using tc_spotter::Cue;
    Cue cue = Cue::None;
    for (auto& h : s_hits) {
        if (!h.id) continue;
        const uint8_t* o = reinterpret_cast<const uint8_t*>(reinterpret_cast<FindObjFn>(addr::FindObjectById)(static_cast<int32_t>(h.id)));
        const uint8_t* t = ValidPtr(o) ? *reinterpret_cast<const uint8_t* const*>(o + 0x288) : nullptr;
        if (!ValidPtr(t)) { h = {}; continue; }
        if (t[0x30]) {
            if (now - h.hitTick > kHitWatchTicks || (*reinterpret_cast<const uint32_t*>(t + 0x30) & 0xC000u) == mySide) { h = {}; continue; }
            if (h.fireTick == 1) continue; // said already
            if (damage::fireIntensity(o) <= 0.f) h.fireTick = 0;
            else if (!h.fireTick) h.fireTick = now;
            else if (idle && cue == Cue::None && now - h.fireTick >= kFireSightTicks) { h.fireTick = 1; cue = Cue::Burning; }
            continue;
        }
        if (!h.deadTick) h.deadTick = now;
        if (now - h.deadTick > kStaleCallTicks) h = {};
        else if (idle && cue != Cue::Kill && now - h.deadTick >= kKillSightTicks) { h = {}; cue = Cue::Kill; }
    }
    return cue;
}
} // namespace

void TcSpotterOnShot(int32_t shellId, int32_t shooterId, int32_t weapon) {
    if (!shellId || shooterId != mem<int32_t>(addr::g_PlayerVehicleId)) return;
    if (tc_spotter::roundOf(weapon) == tc_spotter::Round::None) return;
    uint32_t now = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    if (!s_layTargetId || now - s_layTick > 50u) return; // not firing at anything the TC sees
    s_shots[s_shotNext] = { shellId, s_layTargetId };
    s_shotNext = (s_shotNext + 1) & 7;
}

void TcSpotterWatch(int32_t vehicleId) {
    const uint8_t* o = reinterpret_cast<const uint8_t*>(reinterpret_cast<FindObjFn>(addr::FindObjectById)(vehicleId));
    const uint8_t* t = ValidPtr(o) ? *reinterpret_cast<const uint8_t* const*>(o + 0x288) : nullptr;
    const int32_t type = ValidPtr(t) ? *reinterpret_cast<const int32_t*>(o + 0x38) : 0;
    if ((type != 1 && type != 9 && type != 14) || !t[0x30]) return; // a round into a wreck is no kill
    const uint32_t id = static_cast<uint32_t>(vehicleId), at = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    for (auto& h : s_hits) if (h.id == id) { h.hitTick = at; return; }
    s_hits[s_hitNext] = { id, at };
    s_hitNext = (s_hitNext + 1) & 3;
}

void TcSpotterOnImpact(const uint8_t* round, int32_t hitVehicleId) {
    int32_t shell = *reinterpret_cast<const int32_t*>(round);
    for (auto& w : s_shots) {
        if (!shell || w.shell != shell) continue;
        uint32_t targetId = w.target;
        w = {};
        if (hitVehicleId > 0) {
            TcSpotterWatch(hitVehicleId);
            return;
        }
        const uint8_t* player = PlayerObject();
        const uint8_t* target = reinterpret_cast<FindObjFn>(addr::FindObjectById)(static_cast<int32_t>(targetId));
        if (!player || !ValidPtr(target)) return;
        const uint8_t* ttd = *reinterpret_cast<const uint8_t* const*>(target + 0x288);
        if (!ValidPtr(ttd) || !ttd[0x30]) return;
        auto rel = [&](const uint8_t* o, uint32_t off) {
            return (*reinterpret_cast<const int32_t*>(o + off) - *reinterpret_cast<const int32_t*>(player + off)) / 256.f;
        };
        float ix = rel(round, 0x40), iz = rel(round, 0x48), tx = rel(target, 0x40), tz = rel(target, 0x48);
        s_missCue  = tc_spotter::observeMiss(ix, iz, tx, tz);
        s_missTick = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
        LogPrintf("[SPOTTER] round landed at %.0fm, target at %.0fm: %s\n", std::sqrt(ix * ix + iz * iz),
                  std::sqrt(tx * tx + tz * tz),
                  s_missCue == tc_spotter::Cue::None ? "no call" : tc_spotter::cueLabel(s_missCue));
        return;
    }
}

// Hands are never quite still, and a moving tank shakes them. Slow waves that do not repeat together.
void BinocularsSway(float& x, float& y) {
    if (!BinocularsActive() || mem<uint32_t>(addr::g_GamePaused)) return;
    const uint8_t* player = PlayerObject();
    if (!player) return;
    const float vx = *reinterpret_cast<const int32_t*>(player + 0x58) / 256.f, vz = *reinterpret_cast<const int32_t*>(player + 0x60) / 256.f;
    static float s_speed = 0;
    static uint64_t s_last = 0;
    const uint64_t now = SDL_GetTicks();
    const float dt = std::min(static_cast<float>(now - s_last) * .001f, .1f);
    s_last = now;
    s_speed += (std::hypot(vx, vz) - s_speed) * (1 - std::exp(-dt / .6f));
    float wx = 0, wy = 0;
    BinocularWander(static_cast<float>(now % 1000000u) * .001f, s_speed, wx, wy);
    x += wx * kBinocularMil;
    y += wy * kBinocularMil;
}

// The mil scales of the M22 reticle: small marks every 5 mils and large ones every 10, on both lines. It is etched
// glass in the left barrel, so it is black, unlit and hard to see at night.
void BinocularsDrawOverlay(int winW, int winH) {
    if (!BinocularsActive()) return;
    int vx = 0, vy = 0, vw = 0, vh = 0;
    if (GlideIsHorPlusView()) VideoGet43Viewport(vx, vy, vw, vh);
    else VideoGetViewport(true, vx, vy, vw, vh);
    if (vw <= 0 || vh <= 0) return;
    const float s = vh / 480.f, cx = vx + vw * .5f, cy = float(winH - (vy + vh)) + vh * .5f, mil = kBinocularMil * s;
    const float line = std::max(1.f, .55f * s);
    const auto ink = IM_COL32(12, 14, 12, int(215 * (1 - .8f * g_sightEye.shade)));
    auto* dl = ImGui::GetBackgroundDrawList();
    // 30 mils to the sides and up, 15 down. A small mark every 5 and a large one every 10.
    constexpr int side = 30, down = 15;
    dl->AddLine({cx - side * mil, cy}, {cx + side * mil, cy}, ink, line);
    dl->AddLine({cx, cy - side * mil}, {cx, cy + down * mil}, ink, line);
    for (int m = -side; m <= side; m += 5) {
        if (!m) continue;
        const float tick = (m % 10 ? .7f : 1.4f) * mil, at = m * mil;
        dl->AddLine({cx + at, cy - tick}, {cx + at, cy + tick}, ink, line);
        if (m <= down) dl->AddLine({cx - tick, cy + at}, {cx + tick, cy + at}, ink, line);
    }
}

bool LookDialActive() {
    const int view = mem<int32_t>(addr::g_CurrentView);
    return g_stats.inGlide3D && view >= 5 && view <= 7 && !mem<uint32_t>(addr::g_GamePaused) && RealisticSightBlankState() != 1;
}
void LookDialDraw(int winW, int winH) {
    if (!LookDialActive()) return;
    const uint8_t* player = PlayerObject();
    const uint8_t* td = player ? *reinterpret_cast<const uint8_t* const*>(player + 0x288) : nullptr;
    if (!ValidPtr(td)) return;
    // The stock dial of the gunner's sights (0x435CB0) in its own shape and colours: north up, the hull, the turret with
    // its gun and four ticks. What the commander sees is added.
    const float s = winH / 480.f;
    const ImVec2 at{std::max(50 * s, winW * .035f), winH - 52 * s};
    const auto angle = [](uint32_t bam) { return int32_t(bam) * float(6.283185307 / 4294967296.); };
    const float hull = angle(*reinterpret_cast<const uint32_t*>(player + 0x4C)), turret = angle(*reinterpret_cast<const uint32_t*>(player + 0x78));
    const float look = angle(*reinterpret_cast<const uint32_t*>(td + 0x128)), half = BinocularsActive() ? .1f : .5f;
    const auto spot = [&](float turned, float ahead, float right) {
        float x = 0, y = 0;
        LookDialPoint(turned, ahead * s, right * s, x, y);
        return ImVec2{at.x + x, at.y + y};
    };
    auto* dl = ImGui::GetBackgroundDrawList();
    const auto dim = IM_COL32(150, 116, 10, 255), gold = IM_COL32(222, 192, 20, 255), seen = IM_COL32(240, 232, 200, 255);
    const float thin = std::max(1.f, .9f * s);
    const auto shape = [&](float turned, std::initializer_list<ImVec2> points, ImU32 colour, bool closed) { // x right, y ahead
        for (const auto& p : points) dl->PathLineTo(spot(turned, p.y, p.x));
        dl->PathStroke(colour, closed ? ImDrawFlags_Closed : 0, thin);
    };
    dl->AddCircleFilled(at, 45 * s, IM_COL32(8, 8, 4, 195), 64);
    dl->PathLineTo(at);
    for (int i = 0; i <= 12; ++i) dl->PathLineTo(spot(look + half * (i / 6.f - 1), 43, 0));
    dl->PathFillConvex(IM_COL32(240, 232, 200, 60));
    dl->AddLine(spot(look - half, 5, 0), spot(look - half, 43, 0), IM_COL32(240, 232, 200, 120), thin);
    dl->AddLine(spot(look + half, 5, 0), spot(look + half, 43, 0), IM_COL32(240, 232, 200, 120), thin);
    shape(hull, {{11, -20}, {11, 21}, {7, 21}, {7, 19}, {-7, 19}, {-7, 21}, {-11, 21}, {-11, -20}}, dim, true);
    shape(hull, {{7, 19}, {7, 12}}, dim, false);
    shape(hull, {{-7, 19}, {-7, 12}}, dim, false);
    shape(turret, {{1, 13}, {9, 10}, {9, -11}, {-9, -11}, {-9, 10}, {-1, 13}}, gold, false);
    shape(turret, {{-3, 12}, {-3, 7}, {3, 7}, {3, 12}}, gold, false);
    dl->AddLine(spot(turret, 12, 0), spot(turret, 36, 0), gold, 2.4f * s);
    dl->AddTriangleFilled(spot(look, 45, 0), spot(look + .075f, 36, 0), spot(look - .075f, 36, 0), seen);
    for (int i = 0; i < 4; ++i) dl->AddLine(spot(i * 1.5707963f, 37, 0), spot(i * 1.5707963f, 42, 0), gold, thin);
}

void RealisticSightDrawOverlay(int winW, int winH) {
    int32_t curView = mem<int32_t>(addr::g_CurrentView);
    if (!RealisticSightActive() || (curView != 3 && curView != 4) || RealisticSightBlankState() == 1) return;
    const uint8_t* player = PlayerObject();
    const uint8_t* td = player ? *reinterpret_cast<const uint8_t* const*>(player + 0x288) : nullptr;
    if (!ValidPtr(td)) return;

    int vx = 0, vy = 0, vw = 0, vh = 0;
    if (GlideIsHorPlusView()) VideoGet43Viewport(vx, vy, vw, vh);
    else VideoGetViewport(true, vx, vy, vw, vh);
    if (vw <= 0 || vh <= 0) return;
    float scale = vh / 480.f;
    float cx = vx + g_geom.cx * vw / 640.f, cy = static_cast<float>(winH - (vy + vh)) + g_geom.cy * scale;
    float R = kSightRadius * scale;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();

    // TC spotter cue (GPS & GAS): voice/log only — no floating eyepiece text overlay (matches IRL).
    // Safe from pre-start F3 map spotting because this overlay only executes in GPS (3) / GAS (4) when unpaused.
    // An enemy is eligible if EITHER the game spotted it (obj+0x148 within 20 s) OR the TC's own scan
    // maintains real line-of-sight (terrain, buildings, forests, groves, treelines) for a short dwell window.
    static uint32_t s_lastMissionTick = 0;
    struct LosCacheEntry { uint32_t id = 0; uint32_t tick = 0; bool visible = false; };
    static LosCacheEntry s_losCache[32]{};
    static int s_losNext = 0;
    struct Noticed { uint32_t id = 0; uint32_t lastTick = 0; uint32_t dwellTicks = 0; bool acquired = false; };
    static Noticed s_noticed[32]{};
    static int s_noticedNext = 0;
    auto hasCachedLos = [&](uint32_t now, uint32_t id, const uint8_t* obj, int32_t otype) -> bool {
        for (auto& e : s_losCache) {
            if (e.id == id && now - e.tick < 50u) return e.visible;
        }
        bool vis = CoverHasLineOfSight(player, obj, static_cast<int32_t>(id), otype);
        for (auto& e : s_losCache) {
            if (e.id == id) { e.tick = now; e.visible = vis; return vis; }
        }
        s_losCache[s_losNext] = {id, now, vis};
        s_losNext = (s_losNext + 1) & 31;
        return vis;
    };
    auto notice = [&](uint32_t now, uint32_t id, bool los, float distM, float spdMps, bool tgtUs,
                               int32_t unitType, int32_t objType, float offGun, float slower) -> bool {
        Noticed* slot = nullptr;
        for (auto& e : s_noticed) {
            if (e.id == id) { slot = &e; break; }
        }
        if (!slot) {
            if (!los) return false;
            slot = &s_noticed[s_noticedNext];
            *slot = {id, now, 0u, false};
            s_noticedNext = (s_noticedNext + 1) & 31;
        }
        uint32_t dt = (now > slot->lastTick) ? std::min<uint32_t>(now - slot->lastTick, 50u) : 0u;
        slot->lastTick = now;
        if (!los) {
            slot->dwellTicks = (slot->dwellTicks > dt * 2u) ? (slot->dwellTicks - dt * 2u) : 0u;
            if (slot->dwellTicks == 0u) slot->acquired = false;
            return false;
        }
        slot->dwellTicks = std::min<uint32_t>(slot->dwellTicks + dt, 1000u);
        // Time to notice it: ~2.5s base @1500m, faster when moving, close, or targeting us.
        // slower: what the hatch, the direction and the light make of it.
        float need = 250.f * std::clamp(distM / 1500.f, 0.55f, 1.35f);
        if (spdMps > 2.0f) need *= 0.65f;
        if (tgtUs)         need *= 0.50f;
        uint32_t needTicks = static_cast<uint32_t>(std::min(std::clamp(need, 80.f, 400.f) * slower, 1000.f));
        if (!slot->acquired && slot->dwellTicks >= needTicks) {
            slot->acquired = true;
            auto cls = tc_spotter::classifyUnit(unitType, objType);
            LogPrintf("[SPOTTER] Commander %s noticed %s id=%u unit=%d dist=%.0fm off=%.0f after %.1fs\n",
                      tc_spotter::watchLabel(tc_gun::watch()), tc_spotter::classLabel(cls), id, unitType, distM, offGun, slot->dwellTicks / 100.f);
        }
        return slot->acquired;
    };

    uint32_t nowTick = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    if (nowTick < s_lastMissionTick) {
        s_spotter.reset();
        s_focus = {};
        s_layTargetId = 0;
        s_missCue = tc_spotter::Cue::None;
        for (auto& w : s_shots) w = {};
        for (auto& h : s_hits) h = {};
        for (auto& e : s_losCache) e = {};
        for (auto& e : s_noticed) e = {};
    }
    s_lastMissionTick = nowTick;
    if (g_cfg.commanderVoice && !mem<int32_t>(addr::g_GamePaused) && nowTick > 100u) {
        // Use the live GPS/GAS camera matrix directly (same basis as hit_feedback.cpp ScreenAngle):
        // right=(c[0],c[3],c[6]), up=(c[1],c[4],c[7]), forward=(c[2],c[5],c[8]).
        // Guarantees 0 deg = dead center of reticle, +yaw = RIGHT, -yaw = LEFT, +pitch = UP.
        const int16_t* cm = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
        auto norm3 = [](float& x, float& y, float& z) -> bool {
            float l = std::sqrt(x * x + y * y + z * z);
            if (l < 1.f) return false;
            x /= l; y /= l; z /= l;
            return true;
        };
        float rx = cm[0], ry = cm[3], rz = cm[6];
        float ux = cm[1], uy = cm[4], uz = cm[7];
        float fx = cm[2], fy = cm[5], fz = cm[8];
        if (norm3(rx, ry, rz) && norm3(ux, uy, uz) && norm3(fx, fy, fz)) {
            uint32_t myId   = *reinterpret_cast<const uint32_t*>(player + 0x00);
            uint32_t mySide = *reinterpret_cast<const uint32_t*>(td + 0x30) & 0xC000u;
            int32_t ipx = *reinterpret_cast<const int32_t*>(player + 0x40);
            int32_t ipy = *reinterpret_cast<const int32_t*>(player + 0x44);
            int32_t ipz = *reinterpret_cast<const int32_t*>(player + 0x48);

            int objCount = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
            // Gather live friendly IDs so we can boost enemies actively targeting platoon/allies.
            uint32_t friendlyIds[64]{};
            int friendlyCount = 0;
            for (int i = 0; i < objCount && friendlyCount < 64; ++i) {
                uint32_t va = mem<uint32_t>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
                const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(va));
                if (!ValidPtr(obj)) continue;
                int32_t otype = *reinterpret_cast<const int32_t*>(obj + 0x38);
                if (otype != 1 && otype != 9 && otype != 14) continue;
                const uint8_t* otd = *reinterpret_cast<const uint8_t* const*>(obj + 0x288);
                if (!ValidPtr(otd) || !otd[0x30]) continue;
                if ((*reinterpret_cast<const uint32_t*>(otd + 0x30) & 0xC000u) == mySide)
                    friendlyIds[friendlyCount++] = *reinterpret_cast<const uint32_t*>(obj + 0x00);
            }

            // Nobody calls targets once the commander is out of action.
            const bool commander = *reinterpret_cast<const int32_t*>(td + crew::seat(crew::Commander)) != -1;
            const auto watch = tc_gun::watch();
            const float lowVis = combat_ai::OpforLowVisFactor(mem<int>(addr::g_SkyPreset), mem<int>(addr::g_WorldNight) != 0,
                                                             mem<float>(addr::g_SkyFogStart));
            s_spotter.pace = tc_spotter::pace(watch);
            tc_spotter::Candidate cands[64]{};
            int candCount = 0;
            for (int i = 0; commander && i < objCount && candCount < 64; ++i) {
                uint32_t va = mem<uint32_t>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
                const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(va));
                if (!ValidPtr(obj)) continue;
                int32_t otype = *reinterpret_cast<const int32_t*>(obj + 0x38);
                if (otype != 1 && otype != 9 && otype != 14) continue;
                const uint8_t* otd = *reinterpret_cast<const uint8_t* const*>(obj + 0x288);
                if (!ValidPtr(otd) || !otd[0x30]) continue;
                if ((*reinterpret_cast<const uint32_t*>(otd + 0x30) & 0xC000u) == mySide) continue;
                int32_t itx = *reinterpret_cast<const int32_t*>(obj + 0x40);
                int32_t ity = *reinterpret_cast<const int32_t*>(obj + 0x44);
                int32_t itz = *reinterpret_cast<const int32_t*>(obj + 0x48);
                float dx = (itx - ipx) / 256.f, dy = (ity - ipy) / 256.f, dz = (itz - ipz) / 256.f;
                float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist < 25.f || dist > tc_spotter::Tracker::kMaxCalloutRangeM) continue;

                uint32_t id = *reinterpret_cast<const uint32_t*>(obj + 0x00);
                int32_t spottedTick = *reinterpret_cast<const int32_t*>(obj + 0x148);
                bool gameSpotted = (spottedTick > 0 && static_cast<int32_t>(nowTick) - spottedTick <= 2000);
                bool los = hasCachedLos(nowTick, id, obj, otype);
                float evx = *reinterpret_cast<const int32_t*>(obj + 0x58) / 256.f;
                float evz = *reinterpret_cast<const int32_t*>(obj + 0x60) / 256.f;
                float eSpd = std::sqrt(evx * evx + evz * evz);
                uint32_t enemyTgt = *reinterpret_cast<const uint32_t*>(obj + 0x88);
                bool tgtPlayer = (myId != 0 && enemyTgt == myId);
                int32_t unitType = *reinterpret_cast<const int32_t*>(obj + 0x74);
                const float offGun = std::atan2(dx * rx + dy * ry + dz * rz, dx * fx + dy * fy + dz * fz) * (180.f / 3.14159265f);
                const bool fired = *reinterpret_cast<const int32_t*>(obj + 0x144) > static_cast<int32_t>(nowTick);
                const bool looks = s_focus.looksAt(watch, id, offGun);
                bool ownSpotted = notice(nowTick, id, los && looks, dist, eSpd, tgtPlayer, unitType, otype, offGun,
                                         tc_spotter::noticing(watch, offGun, dist, lowVis, fired));
                if (!los || !looks || (!(gameSpotted && tc_spotter::findsReported(watch, offGun, dist, lowVis)) && !ownSpotted)) continue;

                tc_spotter::Candidate cand{};
                cand.id       = id;
                cand.unitType = unitType;
                cand.objType  = otype;
                cand.distM    = dist;
                cand.dmgFlags = *reinterpret_cast<const uint32_t*>(otd + 0xB4);
                float dotR = dx * rx + dy * ry + dz * rz;
                float dotU = dx * ux + dy * uy + dz * uz;
                float dotF = dx * fx + dy * fy + dz * fz;
                cand.yawErrDeg   = offGun;
                cand.pitchErrDeg = std::atan2(dotU, std::max(1.f, std::sqrt(dotR * dotR + dotF * dotF))) * (180.f / 3.14159265f);
                if (tgtPlayer) {
                    cand.targetingPlayer = true;
                } else if (enemyTgt != 0 && enemyTgt != 0xFFFFFFFFu) {
                    for (int f = 0; f < friendlyCount; ++f) {
                        if (friendlyIds[f] == enemyTgt) { cand.targetingFriendly = true; break; }
                    }
                }
                cands[candCount++] = cand;
            }

            float bestScore = -1e9f;
            const uint8_t* held = s_focus.locked ? reinterpret_cast<const uint8_t*>(reinterpret_cast<FindObjFn>(addr::FindObjectById)(static_cast<int32_t>(s_focus.locked))) : nullptr;
            const uint8_t* heldData = ValidPtr(held) ? *reinterpret_cast<const uint8_t* const*>(held + 0x288) : nullptr;
            const bool loaded = *reinterpret_cast<const int32_t*>(player + 0x144) <= static_cast<int32_t>(nowTick);
            const uint32_t before = s_spotter.targetId;
            int bestIdx = s_focus.choose(nowTick, watch, cands, candCount, s_spotter.targetId, loaded, ValidPtr(heldData) && heldData[0x30], bestScore);
            tc_spotter::Candidate best = (bestIdx >= 0) ? cands[bestIdx] : tc_spotter::Candidate{};
            if (s_focus.broke) {
                s_spotter.interrupt();
                LogPrintf("[SPOTTER] Breaks off id=%u for %s id=%u at %.0fm, off=%.0f\n", before,
                          tc_spotter::classLabel(tc_spotter::classifyUnit(best.unitType, best.objType)), best.id, best.distM, best.yawErrDeg);
            }
            bool aligned = false;
            auto voice = SpeechCrewTalking(30) ? tc_spotter::Voice::Crew
                       : SpatialAudioVoiceTicksLeft() > 0 ? tc_spotter::Voice::Own : tc_spotter::Voice::Idle;
            auto cue = tc_spotter::Cue::None;
            if (nowTick - s_missTick > 250u) s_missCue = tc_spotter::Cue::None;
            if (auto hit = NextHitCue(nowTick, voice == tc_spotter::Voice::Idle, mySide); hit != tc_spotter::Cue::None &&
                (commander || hit == tc_spotter::Cue::Burning)) { // the gunner says that one
                LogPrintf("[SPOTTER] %s\n", tc_spotter::cueLabel(hit));
                SpatialAudioPlayVoiceFile(tc_spotter::cueClip(hit).c_str());
                s_spotter.noteSpoken(nowTick, hit);
            } else if (commander && s_missCue != tc_spotter::Cue::None && voice == tc_spotter::Voice::Idle && nowTick - s_missTick >= 25u) {
                LogPrintf("[SPOTTER] %s\n", tc_spotter::cueLabel(s_missCue));
                SpatialAudioPlayVoiceFile(tc_spotter::cueClip(s_missCue).c_str());
                s_spotter.noteSpoken(nowTick, s_missCue);
                s_missCue = tc_spotter::Cue::None;
            } else {
                cue = s_spotter.update(nowTick, best.id != 0, best.id, best.yawErrDeg, aligned, voice);
            }
            if (best.id && std::fabs(best.yawErrDeg) <= tc_spotter::Tracker::kOnExitDeg) {
                s_layTargetId = best.id;
                s_layTick = nowTick;
            }
            if (cue != tc_spotter::Cue::None) {
                auto cls = tc_spotter::classifyUnit(best.unitType, best.objType);
                LogPrintf("[SPOTTER] %s %s id=%u unit=%d dist=%dm yawErr=%.1f closing=%.0fdeg/s tgtP=%d tgtF=%d score=%.1f\n",
                          tc_spotter::cueLabel(cue), tc_spotter::classLabel(cls),
                          best.id, best.unitType, int(std::lround(best.distM)),
                          best.yawErrDeg, s_spotter.closingDps,
                          best.targetingPlayer ? 1 : 0, best.targetingFriendly ? 1 : 0, bestScore);
                if (cue == tc_spotter::Cue::Remind) {
                    // Use M1TP2's native crew callout (phrase 15: "<type>, <clock dir>") when speech slots are idle.
                    bool speechIdle = true;
                    for (int s = 0; s < 8; ++s) {
                        if (mem<int32_t>(addr::g_SpeechSlots + s * 200) != 0) { speechIdle = false; break; }
                    }
                    if (speechIdle) {
                        using TypeTokFn  = int32_t(__cdecl*)(uint32_t);
                        using DirTokFn   = int32_t(__cdecl*)(const uint8_t*);
                        using PhraseFn   = void(__cdecl*)(uint32_t, int32_t, int32_t, int32_t);
                        uint8_t* pMut = const_cast<uint8_t*>(player);
                        uint32_t savedTgt = *reinterpret_cast<uint32_t*>(pMut + 0x88);
                        *reinterpret_cast<uint32_t*>(pMut + 0x88) = best.id;
                        int32_t typeTok = reinterpret_cast<TypeTokFn>(0x416A60u)(best.id);
                        int32_t dirTok  = reinterpret_cast<DirTokFn>(0x416AF0u)(pMut);
                        *reinterpret_cast<uint32_t*>(pMut + 0x88) = savedTgt;
                        if (typeTok >= 0 && dirTok >= 0) {
                            reinterpret_cast<PhraseFn>(0x456D30u)(myId, 15, typeTok, dirTok);
                        }
                    }
                } else {
                    int32_t type = reinterpret_cast<int32_t(__cdecl*)(uint32_t)>(0x416A60u)(best.id);
                    uint32_t carried = 0;
                    for (int i = 0; i < 6; ++i) { // rack: ammoType[6] at +0x34 (-1 ends it), rounds[6] at +0x4C
                        int32_t weapon = *reinterpret_cast<const int32_t*>(td + 0x34 + i * 4);
                        if (weapon == -1) break;
                        auto r = tc_spotter::roundOf(weapon);
                        if (r != tc_spotter::Round::None && *reinterpret_cast<const int32_t*>(td + 0x4C + i * 4) > 0)
                            carried |= 1u << static_cast<int>(r);
                    }
                    auto selected = tc_spotter::roundOf(*reinterpret_cast<const int32_t*>(td + 0x80));
                    auto round = tc_spotter::pickRound(type, selected, carried);
                    SpatialAudioPlayVoiceFile(tc_spotter::cueClip(cue, type, round).c_str());
                }
            }
        }
    }

    if (curView != 3) { (void)winW; return; } // GAS (view 4) has no electronic lower LED line

    int32_t sel = *reinterpret_cast<const int32_t*>(td + 0x80);
    bool coax = *reinterpret_cast<const int32_t*>(td + 0xFC) == 1;
    int32_t rangeFp = *reinterpret_cast<const int32_t*>(td + 0x70);
    // Native reload timers (verified at 0x41671C / 0x416740): +0x144 = main gun, +0x7E0 = coax MG.
    int32_t readyTick = *reinterpret_cast<const int32_t*>(player + (coax ? 0x7E0 : 0x144));
    bool ready = (coax || sel >= 0) && readyTick <= mem<int32_t>(addr::g_GameTicks);

    char ammo[8] = "----";
    if (coax) {
        std::snprintf(ammo, sizeof ammo, "COAX");
    } else if (sel >= 0 && sel < 69) {
        uint32_t namePtr = mem<uint32_t>(0x46AE38u + static_cast<uint32_t>(sel) * 0x70u + 100u);
        const char* n = (namePtr >= 0x400000u && namePtr < 0x600000u)
                            ? reinterpret_cast<const char*>(static_cast<uintptr_t>(namePtr)) : "";
        if (std::strstr(n, "APFSDS") || std::strstr(n, "APDS")) std::snprintf(ammo, sizeof ammo, "SABOT");
        else if (std::strstr(n, "HEAT")) std::snprintf(ammo, sizeof ammo, "HEAT");
        else if (std::strstr(n, "MPAT")) {
            bool airMode = *reinterpret_cast<const int32_t*>(td + 0xF8) != 0;
            std::snprintf(ammo, sizeof ammo, airMode ? "MPAT-A" : "MPAT");
        }
        else if (std::strstr(n, "STAFF")) std::snprintf(ammo, sizeof ammo, "STAFF");
        else if (std::strstr(n, "COAX")) std::snprintf(ammo, sizeof ammo, "COAX");
        else if (std::strstr(n, "50cal") || std::strstr(n, "SLAP")) std::snprintf(ammo, sizeof ammo, "50CAL");
        else if (std::strstr(n, "AP")) std::snprintf(ammo, sizeof ammo, "AP");
        else if (std::strstr(n, "HE") || std::strstr(n, "FRAG")) std::snprintf(ammo, sizeof ammo, "HE");
        else {
            std::snprintf(ammo, sizeof ammo, "MAIN");
            static int32_t loggedSel = -2;
            if (loggedSel != sel) {
                loggedSel = sel;
                LogPrintf("[SIGHT] ammo id %d not recognised, name '%.30s'\n", sel, n);
            }
        }
    }
    char range[8] = "----";
    if (rangeFp > 0) std::snprintf(range, sizeof range, "%04d", std::clamp((rangeFp / 256 + 2) / 5 * 5, 0, 9995));

    float size = std::max(12.f, R * .085f);
    float baseY = cy + R * .76f;
    const ImU32 lit  = ImGui::GetColorU32(ImVec4(1.f, .16f, .08f, .95f));
    const ImU32 glow = ImGui::GetColorU32(ImVec4(1.f, .10f, .05f, .25f));
    const ImU32 dim  = ImGui::GetColorU32(ImVec4(.35f, .05f, .03f, .70f));
    auto text = [&](const char* s, float centreX, ImU32 col) {
        ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, s);
        ImVec2 p(centreX - ts.x * .5f, baseY - ts.y * .5f);
        dl->AddText(font, size, ImVec2(p.x + 1, p.y + 1), glow, s);
        dl->AddText(font, size, p, col, s);
    };
    text(ammo, cx - R * .36f, sel >= 0 || coax ? lit : dim);
    text(range, cx, rangeFp > 0 ? lit : dim);
    // Ready-to-fire: lit dot + RDY when a round is up and the loader is done.
    float dotX = cx + R * .30f;
    dl->AddCircleFilled(ImVec2(dotX, baseY), size * .22f, ready ? lit : dim, 16);
    text("RDY", dotX + size * 1.25f, ready ? lit : dim);
    // The stock sight shows an F here. Without the lead computer a round drifts with the tank's own movement.
    const uint32_t faults = *reinterpret_cast<const uint32_t*>(td + 0xB4);
    if (const char* fault = (faults & 0x44u) == 0x44u ? "LEAD AND LASER OUT" : faults & 0x40u ? "LEAD OUT"
                          : faults & 4u ? "LASER OUT" : nullptr) {
        baseY -= size * 1.15f;
        text(fault, cx, lit);
    }
    (void)winW;
}

} // namespace m1
