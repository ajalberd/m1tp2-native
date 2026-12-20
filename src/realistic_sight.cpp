#include "realistic_sight.h"
#include "forest_cover.h"
#include "spatial_audio.h"
#include "tc_spotter.h"
#include "common.h"
#include "patch.h"
#include "glide_gl.h"
#include "hit_feedback.h"
#include "video_sdl.h"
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

float AngleDeg(int32_t a) { return static_cast<float>(a) * (360.f / 4294967296.f); }

} // namespace

bool RealisticSightActive() {
    int32_t view = mem<int32_t>(addr::g_CurrentView);
    return g_cfg.realisticSight && g_stats.inGlide3D && (view == 3 || view == 4);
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
    if (!RealisticSightActive()) return;
    g_eye.vx = std::clamp(g_eye.vx + vx, -7.f, 7.f);
    g_eye.vy = std::clamp(g_eye.vy + vy, -7.f, 7.f);
}

void RealisticSightOnFrame(int32_t lastPlayerShotTick) {
    uint64_t now = SDL_GetTicks();
    const uint8_t* player = PlayerObject();
    if (!RealisticSightActive() || !player) {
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
        g_eye.vy += 2.6f;
        g_eye.vx += (static_cast<float>(SDL_GetTicks() % 7) - 3.f) * .12f;
    }

    // Hull rates push the eye; hit jolts too (the picture already moves, the eye lags behind it).
    float jx = 0.f, jy = 0.f;
    HitFeedbackGetViewShake(jx, jy);
    float targetX = std::clamp(-.010f * g_eye.rateRoll - jx / kSightRadius * 2.5f, -.45f, .45f);
    float targetY = std::clamp(.012f * g_eye.ratePitch + jy / kSightRadius * 2.5f, -.45f, .45f);

    // Damped spring toward the target offset (~2.2 Hz, slightly underdamped).
    const float w = 2.f * 3.14159265f * 2.2f, zeta = .55f;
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
}

// GPS data line along the bottom of the field, red LED style: ammo, 4-digit range, ready.
// GAS (view 4, F5) is a pure mechanical optical backup telescope and has no electronic LED line.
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

    // GHPC-style TC spotter cue (GPS & GAS): voice/log only — no floating eyepiece text overlay (matches IRL).
    // Requires BOTH M1TP2's 20 s sighting window (obj+0x148) AND real line-of-sight from the player's own tank
    // (terrain, buildings, dense forests, 3D groves, treelines) within visual TC range (2500 m).
    static tc_spotter::Tracker s_spotter{};
    static uint32_t s_lastMissionTick = 0;
    struct LosCacheEntry { uint32_t id = 0; uint32_t tick = 0; bool visible = false; };
    static LosCacheEntry s_losCache[32]{};
    static int s_losNext = 0;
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

    uint32_t nowTick = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    if (nowTick < s_lastMissionTick) {
        s_spotter.reset();
        for (auto& e : s_losCache) e = {};
    }
    s_lastMissionTick = nowTick;
    if (!mem<int32_t>(addr::g_GamePaused)) {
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

            tc_spotter::Candidate cands[64]{};
            int candCount = 0;
            for (int i = 0; i < objCount && candCount < 64; ++i) {
                uint32_t va = mem<uint32_t>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
                const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(va));
                if (!ValidPtr(obj)) continue;
                int32_t otype = *reinterpret_cast<const int32_t*>(obj + 0x38);
                if (otype != 1 && otype != 9 && otype != 14) continue;
                const uint8_t* otd = *reinterpret_cast<const uint8_t* const*>(obj + 0x288);
                if (!ValidPtr(otd) || !otd[0x30]) continue;
                if ((*reinterpret_cast<const uint32_t*>(otd + 0x30) & 0xC000u) == mySide) continue;
                int32_t spottedTick = *reinterpret_cast<const int32_t*>(obj + 0x148);
                if (nowTick <= 2000u || spottedTick <= 0 || static_cast<int32_t>(nowTick) - spottedTick > 2000) continue;

                int32_t itx = *reinterpret_cast<const int32_t*>(obj + 0x40);
                int32_t ity = *reinterpret_cast<const int32_t*>(obj + 0x44);
                int32_t itz = *reinterpret_cast<const int32_t*>(obj + 0x48);
                float dx = (itx - ipx) / 256.f, dy = (ity - ipy) / 256.f, dz = (itz - ipz) / 256.f;
                float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist < 25.f || dist > tc_spotter::Tracker::kMaxCalloutRangeM) continue;

                uint32_t id = *reinterpret_cast<const uint32_t*>(obj + 0x00);
                if (!hasCachedLos(nowTick, id, obj, otype)) continue;

                tc_spotter::Candidate cand{};
                cand.id       = id;
                cand.unitType = *reinterpret_cast<const int32_t*>(obj + 0x74);
                cand.objType  = otype;
                cand.distM    = dist;
                cand.dmgFlags = *reinterpret_cast<const uint32_t*>(otd + 0xB4);
                float dotR = dx * rx + dy * ry + dz * rz;
                float dotU = dx * ux + dy * uy + dz * uz;
                float dotF = dx * fx + dy * fy + dz * fz;
                cand.yawErrDeg   = std::atan2(dotR, dotF) * (180.f / 3.14159265f);
                cand.pitchErrDeg = std::atan2(dotU, std::max(1.f, std::sqrt(dotR * dotR + dotF * dotF))) * (180.f / 3.14159265f);
                uint32_t enemyTgt = *reinterpret_cast<const uint32_t*>(obj + 0x88);
                if (enemyTgt != 0 && enemyTgt != 0xFFFFFFFFu) {
                    if (myId != 0 && enemyTgt == myId) {
                        cand.targetingPlayer = true;
                    } else {
                        for (int f = 0; f < friendlyCount; ++f) {
                            if (friendlyIds[f] == enemyTgt) { cand.targetingFriendly = true; break; }
                        }
                    }
                }
                cands[candCount++] = cand;
            }

            float bestScore = -1e9f;
            int bestIdx = tc_spotter::chooseTargetIndex(cands, candCount, s_spotter.targetId, bestScore);
            tc_spotter::Candidate best = (bestIdx >= 0) ? cands[bestIdx] : tc_spotter::Candidate{};
            bool aligned = false;
            bool busy = SpatialAudioIsVoicePlaying();
            auto cue = s_spotter.update(nowTick, best.id != 0, best.id, best.yawErrDeg, best.pitchErrDeg, aligned, busy);
            if (cue != tc_spotter::Cue::None) {
                auto cls = tc_spotter::classifyUnit(best.unitType, best.objType);
                LogPrintf("[SPOTTER] %s %s id=%u unit=%d dist=%dm yawErr=%.1f pitchErr=%.1f tgtP=%d tgtF=%d score=%.1f\n",
                          tc_spotter::cueLabel(cue), tc_spotter::classLabel(cls),
                          best.id, best.unitType, int(std::lround(best.distM)),
                          best.yawErrDeg, best.pitchErrDeg,
                          best.targetingPlayer ? 1 : 0, best.targetingFriendly ? 1 : 0, bestScore);
                if (const char* wav = tc_spotter::cueFile(cue)) SpatialAudioPlayVoiceFile(wav);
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
    (void)winW;
}

} // namespace m1
