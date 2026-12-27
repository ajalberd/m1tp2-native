#include "hit_feedback.h"
#include "overlay_ui.h"
#include "common.h"
#include "coop_field.h"
#include "diagnostics.h"
#include "impacts.h"
#include "tc_gun.h"
#include "vehicle_damage.h"
#include "patch.h"
#include "net_lan.h"
#include "radio_chatter.h"
#include "combat_ai.h"
#include "video_sdl.h"
#include "ricochet_sfx.h"
#include "realistic_sight.h"
#include "spatial_audio.h"
#include "strongpoint.h"
#include <imgui.h>
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace m1 {
namespace {

using FindObjFn     = uint8_t*(__cdecl*)(int32_t);
using PlaySound3DFn = void(__cdecl*)(int32_t idx, int32_t x, int32_t y, int32_t z, int32_t volPct, int32_t pitchPct);
using RockFn        = void(__cdecl*)(void* obj, int32_t dx, int32_t dy, int32_t dz, int32_t magnitude);
using Bearing3DFn   = int32_t(__cdecl*)(int32_t tx, int32_t ty, int32_t tz, int32_t sx, int32_t sy, int32_t sz);
using TargetTypeFn  = int32_t(__cdecl*)(int32_t id);
using ImpactFn      = void(__cdecl*)(uint8_t* round, int32_t hitVehicleId);

constexpr uint32_t kPlaySound3D  = 0x42B2E0; // (soundIdx, x, y, z, volume%, pitch% (0 = 100))
constexpr uint32_t kRockVehicle  = 0x41B270; // hull/sight jolt (obj, dx, dy, dz, magnitude)
constexpr uint32_t kBearing3D    = 0x406330; // world bearing from self (args 4-6) to target (args 1-3)
constexpr uint32_t kTargetType   = 0x416A60; // TGTTYPE value for the crew "new target" phrase
constexpr int32_t  kPhNewTarget  = 15;       // intercom: "<troops|tank|BMP|vehicle|aircraft|helo>, <direction>"
constexpr uint32_t kWeaponTable  = 0x46AE38;
constexpr uint32_t kWeaponStride = 0x70;
constexpr int32_t  kWeaponCount  = 69;

// Stock sound table rows (0x487740 + idx * 100).
constexpr int32_t kSndHitLarge  = 13; // Tnkhtlrg.wav
constexpr int32_t kSndHitSmall  = 14; // Tnkhtsml.wav
constexpr int32_t kSndShellDirt = 25; // ShellDirt4.Wav

// ImpactExplosion(round, hitVehicleId) callers; 0x42DDE4 (artillery) is hooked by radio_chatter.
constexpr uint32_t kImpactSites[] = { 0x4057AC, 0x40677B, 0x40719A, 0x407E67, 0x420B32 };

constexpr float kUnitsPerM = 256.0f;

enum class Kind { Damaged, Killed, Deflected, Plink, Blast, NearMiss, Artillery };

// Render-only view jolt (640x480 virtual pixels): the image kicks toward the side the round struck and
// rings out like the hull settling on its suspension. Wall-clock based so it stays smooth at high fps.
// Autocannon rattles use a crisp high-frequency micro-shudder without slow suspension heave.
struct Shake { uint64_t startMs = 0; float ax = 0, ay = 0; bool rattle = false; bool active = false; };
constexpr float kShakeLifeSec  = 1.6f;
constexpr float kRattleLifeSec = 0.42f;
constexpr int kMaxShakes = 4;
Shake g_shakes[kMaxShakes];


int32_t g_flashTick = -100000;
Kind    g_flashKind = Kind::Plink;
float   g_flashX = 0, g_flashZ = 0;

int32_t g_lastSubtitleTick[7] = {};
int32_t g_lastVoiceTick = -100000;
int32_t g_lastPlinkSoundTick = -100000;
int32_t g_lastPlinkLogTick = -100000;
int32_t g_lastAutoSoundTick = -100000;
int32_t g_lastAutoBurstTick = -100000;
int32_t g_lastAutoEyeTick = -100000;
int32_t g_lastAutoLogTick = -100000;
int32_t g_lastHeloLogTick = -100000;
int     g_heloLogCount = 0;

int32_t Now() { return mem<int32_t>(addr::g_GameTicks); }

bool ValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000u && v < 0x80000000u;
}

template <class T> T Rd(const uint8_t* p, uint32_t off) { return *reinterpret_cast<const T*>(p + off); }

const uint8_t* FindObject(int32_t id) {
    if (id == 0) return nullptr;
    const uint8_t* o = reinterpret_cast<FindObjFn>(addr::FindObjectById)(id);
    return ValidPtr(o) ? o : nullptr;
}

const uint8_t* TankData(const uint8_t* obj) {
    const uint8_t* td = obj ? Rd<const uint8_t*>(obj, 0x288) : nullptr;
    return ValidPtr(td) ? td : nullptr;
}

bool Alive(const uint8_t* obj) {
    const uint8_t* td = TankData(obj);
    return td && Rd<uint8_t>(td, 0x30) != 0;
}

uint32_t SideOf(const uint8_t* obj) {
    const uint8_t* td = TankData(obj);
    return td ? (Rd<uint32_t>(td, 0x30) & 0xC000u) : 0xFFFFFFFFu;
}

struct WeaponInfo { int32_t ke = 0, ce = 0, blast = 0, splash = 0, burst = 1; bool valid = false; };
WeaponInfo Weapon(int32_t wid) {
    WeaponInfo w;
    if (wid < 0 || wid >= kWeaponCount) return w;
    uint32_t row = kWeaponTable + static_cast<uint32_t>(wid) * kWeaponStride;
    w.ke = mem<int32_t>(row + 12u);
    w.ce = mem<int32_t>(row + 20u);
    w.blast = mem<int32_t>(row + 24u);
    w.splash = mem<int32_t>(row + 28u);
    w.burst = mem<int32_t>(row + 0x54u);
    w.valid = true;
    return w;
}
bool AutocannonRound(const WeaponInfo& w) { return w.valid && HitFeedbackIsAutocannon(w.ke, w.ce, w.splash, w.burst); }
bool HeavyRound(const WeaponInfo& w) { return w.valid && HitFeedbackIsHeavyRound(w.ke, w.ce, w.splash, w.burst); }
bool Explosive(const WeaponInfo& w) { return w.blast > 0 || w.splash > 0; }

// Who fired a projectile: shells via the radio's SpawnShell bookkeeping; missiles/rockets (object type 6)
// carry their launcher's id at +0x158 (SpawnMissile 0x407530 stores it for guidance).
int32_t ShooterOfRound(int32_t projectileId, const uint8_t* round = nullptr) {
    int32_t id = RadioShooterOf(projectileId);
    if (id != 0) return id;
    if (!round) round = FindObject(projectileId);
    if (round && Rd<int32_t>(round, 0x38) == 6) return Rd<int32_t>(round, 0x158);
    return 0;
}

// " from BMP-3 IFV" / " from infantry" for subtitles; empty when the shooter is unknown.
void ShooterSuffix(int32_t shooterId, char* out, size_t cap) {
    out[0] = '\0';
    const uint8_t* sh = FindObject(shooterId);
    if (!sh) return;
    int32_t ut = Rd<int32_t>(sh, 0x74);
    if (ut < 0 || ut >= 94) return;
    uint32_t namePtr = mem<uint32_t>(0x479A08u + static_cast<uint32_t>(ut) * 128u + 120u);
    if (namePtr < 0x400000u || namePtr >= 0x600000u) return;
    const char* name = reinterpret_cast<const char*>(static_cast<uintptr_t>(namePtr));
    if (Rd<int32_t>(sh, 0x38) == 13 || (name[0] == 'I' && name[1] == 'N' && name[2] == 'F' && name[3] == '\0'))
        std::snprintf(out, cap, " from infantry");
    else
        std::snprintf(out, cap, " from %.24s", name);
}

bool ScreenAngle(float px, float pz, float sx, float sz, float& angle);

// Stereo pan (-1 left .. +1 right) of a world point relative to the current view.
float ViewPan(const uint8_t* player, float srcXm, float srcZm) {
    float px = Rd<int32_t>(player, 0x40) / kUnitsPerM, pz = Rd<int32_t>(player, 0x48) / kUnitsPerM;
    float ang = 0.f;
    return ScreenAngle(px, pz, srcXm, srcZm, ang) ? std::sin(ang) : 0.f;
}

// Hull-relative direction of a world point, exactly as the stock crew target callout computes it
// (0x416AF0): 0 = direct front, then clockwise in 45-degree sectors. Also returns a 1..12 clock.
struct HullDir { int32_t sector = 0; int clock = 12; };
HullDir HullDirection(const uint8_t* self, int32_t tx, int32_t ty, int32_t tz) {
    HullDir d;
    int32_t b = reinterpret_cast<Bearing3DFn>(kBearing3D)(tx, ty, tz, Rd<int32_t>(self, 0x40), Rd<int32_t>(self, 0x44),
                                                         Rd<int32_t>(self, 0x48));
    uint32_t rel = static_cast<uint32_t>(b) - Rd<uint32_t>(self, 0x4C);
    d.sector = static_cast<int32_t>((0u - (((rel + 0x0FA4FA40u) >> 29) & 7u)) & 7u);
    double cw = static_cast<double>(0u - rel) / 4294967296.0; // clockwise fraction of a turn
    int c = static_cast<int>(std::floor(cw * 12.0 + 0.5)) % 12;
    d.clock = c == 0 ? 12 : c;
    return d;
}

void PlayAt(int32_t snd, const uint8_t* player, float dirX, float dirZ, float distM, int32_t vol, int32_t pitch) {
    // Place the sound a few metres out in the threat direction so it pans accurately toward the struck side.
    float len = std::sqrt(dirX * dirX + dirZ * dirZ);
    float ux = len > 1e-3f ? dirX / len : 0.f, uz = len > 1e-3f ? dirZ / len : 0.f;
    int32_t x = Rd<int32_t>(player, 0x40) + static_cast<int32_t>(ux * distM * kUnitsPerM);
    int32_t y = Rd<int32_t>(player, 0x44) + static_cast<int32_t>(1.5f * kUnitsPerM);
    int32_t z = Rd<int32_t>(player, 0x48) + static_cast<int32_t>(uz * distM * kUnitsPerM);
    SpatialAudioPlayOneShot(snd, x, y, z, vol, pitch);
}

// Screen angle (0 = straight ahead/up, clockwise positive) of a world XZ point relative to the camera.
bool ScreenAngle(float px, float pz, float sx, float sz, float& angle) {
    const int16_t* c = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
    float rx = c[0], rz = c[6]; // camera right (column-major Q14, zoom-scaled)
    float fx = c[2], fz = c[8]; // camera forward
    float rl = std::sqrt(rx * rx + rz * rz), fl = std::sqrt(fx * fx + fz * fz);
    if (rl < 1.f || fl < 1.f) return false;
    float vx = sx - px, vz = sz - pz;
    float r = (vx * rx + vz * rz) / rl, f = (vx * fx + vz * fz) / fl;
    if (std::fabs(r) + std::fabs(f) < 1e-3f) return false;
    angle = std::atan2(r, f);
    return true;
}

// amplitude in 640x480 virtual pixels (1 px ~ 5 px at 1440p)
void AddShake(const uint8_t* player, float srcXm, float srcZm, float amp, bool rattle = false) {
    if (amp <= 0.f) return;
    float px = Rd<int32_t>(player, 0x40) / kUnitsPerM, pz = Rd<int32_t>(player, 0x48) / kUnitsPerM;
    float ang = 0.f;
    bool known = ScreenAngle(px, pz, srcXm, srcZm, ang);
    float ax = 0.f, ay = 0.f;
    if (rattle) {
        // High-frequency metallic shudder: jitters in alternating directions without lifting the sight high.
        uint64_t t = SDL_GetTicks();
        float sx = ((t & 1u) ? 1.f : -1.f) * (0.65f + 0.35f * static_cast<float>((t >> 1) & 3u) / 3.f);
        float sy = ((t & 2u) ? 1.f : -1.f) * (0.55f + 0.45f * static_cast<float>((t >> 2) & 3u) / 3.f);
        ax = amp * (known ? (0.45f * std::sin(ang) + 0.55f * sx) : sx);
        ay = amp * 0.70f * sy;
    } else {
        // Struck from the right, the hull is shoved left and the sight picture jumps right; a frontal hit
        // also pitches the nose up, so the picture dips. Always some vertical bounce.
        ax = known ? std::sin(ang) * amp : 0.f;
        ay = amp * (known ? .55f + .35f * std::cos(ang) : .7f);
    }
    Shake* slot = &g_shakes[0];
    for (auto& sh : g_shakes) {
        if (!sh.active) { slot = &sh; break; }
        if (sh.startMs < slot->startMs) slot = &sh;
    }
    *slot = Shake{ SDL_GetTicks(), ax, ay, rattle, true };
}

void KickSightEye(const uint8_t* player, float srcXm, float srcZm, float strength, bool jitter = false) {
    if (strength <= 0.f) return;
    float px = Rd<int32_t>(player, 0x40) / kUnitsPerM, pz = Rd<int32_t>(player, 0x48) / kUnitsPerM;
    float ang = 0.f;
    bool known = ScreenAngle(px, pz, srcXm, srcZm, ang);
    if (jitter) {
        // Rapid brow-pad vibration during autocannon bursts: bounces around the exit pupil annoyingly
        // without slamming the eye all the way off-axis in one direction.
        uint64_t t = SDL_GetTicks();
        float jx = ((t & 1u) ? 1.f : -1.f) * (0.6f + 0.4f * static_cast<float>((t >> 1) & 3u) / 3.f);
        float jy = ((t & 4u) ? 1.f : -1.f) * (0.6f + 0.4f * static_cast<float>((t >> 3) & 3u) / 3.f);
        float vx = (known ? -0.45f * std::sin(ang) : 0.f) * strength + 0.75f * jx * strength;
        float vy = 0.75f * jy * strength;
        RealisticSightKickEye(vx, vy);
        return;
    }
    float vx = known ? -std::sin(ang) * strength : 0.f;
    float vy = strength * (known ? .65f + .30f * std::cos(ang) : .8f);
    RealisticSightKickEye(vx, vy);
}

void Flash(Kind kind, float srcX, float srcZ) {
    g_flashTick = Now();
    g_flashKind = kind;
    g_flashX = srcX;
    g_flashZ = srcZ;
}

bool SubtitleReady(Kind kind, int32_t cooldownTicks) {
    int32_t& last = g_lastSubtitleTick[static_cast<int>(kind)];
    int32_t now = Now();
    if (now >= last && now - last < cooldownTicks) return false;
    last = now;
    return true;
}

// Nearest live enemy whose hull-relative sector matches the hit, when the projectile's shooter is unknown
// (rounds not created through FireWeapon, e.g. infantry AT weapons).
int32_t GuessShooter(const uint8_t* player, int32_t sector) {
    uint32_t mySide = SideOf(player);
    int count = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    int32_t px = Rd<int32_t>(player, 0x40), pz = Rd<int32_t>(player, 0x48);
    int32_t best = 0;
    double bestScore = 1e30;
    const double maxD2 = 6000.0 * 6000.0 * kUnitsPerM * kUnitsPerM;
    for (int i = 0; i < count; ++i) {
        const uint8_t* o = mem<const uint8_t*>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
        if (!ValidPtr(o) || o == player) continue;
        if (Rd<int32_t>(o, 0x38) != 1) continue; // units (vehicles, infantry teams, aircraft) only
        if (!Alive(o) || SideOf(o) == mySide || SideOf(o) == 0xFFFFFFFFu) continue;
        double dx = Rd<int32_t>(o, 0x40) - px, dz = Rd<int32_t>(o, 0x48) - pz, d2 = dx * dx + dz * dz;
        if (d2 >= maxD2 || d2 < 20.0 * kUnitsPerM * 20.0 * kUnitsPerM) continue;
        int32_t sec = HullDirection(player, Rd<int32_t>(o, 0x40), Rd<int32_t>(o, 0x44), Rd<int32_t>(o, 0x48)).sector;
        int32_t off = std::abs(sec - sector);
        off = std::min(off, 8 - off);
        if (off > 1) continue;              // the hit point can sit one sector off the firing line
        double score = d2 * (off ? 4.0 : 1.0);
        if (score >= bestScore) continue;
        best = Rd<int32_t>(o, 0x00);
        bestScore = score;
    }
    return best;
}

// Stock intercom "new target" phrase with the threat's type and hull direction, e.g. "Troops, left flank!",
// said by the TC right after the line being spoken now (ahead of the damage reports). The subtitle shows
// what is said plus what hit us, and appears when the voice starts. Without a voice: an info line at once.
// TGTTYPE values (0x416A60): 0 troops, 1 tank, 2 BMP, 3 vehicle, 4 aircraft, 5 helo.
const char* const kTypeWord[6] = { "Troops", "Tank", "BMP", "Vehicle", "Aircraft", "Helo" };
const char* const kSectorWord[8] = { "direct front", "right front", "right flank", "right rear",
                                     "direct rear", "left rear", "left flank", "left front" };
void CrewCallout(const uint8_t* player, int32_t shooterId, const HullDir& dir, const char* why, const char* info) {
    int32_t now = Now();
    char msg[200];
    std::snprintf(msg, sizeof(msg), "[%s]", info);
    if (now >= g_lastVoiceTick && now - g_lastVoiceTick < 450) { RadioPushSubtitle(msg); return; }
    bool guessed = false;
    if (shooterId == 0 || !FindObject(shooterId)) { shooterId = GuessShooter(player, dir.sector); guessed = true; }
    int32_t type = shooterId ? reinterpret_cast<TargetTypeFn>(kTargetType)(shooterId) : -1;
    if (type < 0 || type > 5) {
        LogPrintf("[HITFX] %s: no shooter known or visible in sector %d, crew stays quiet\n", why, dir.sector);
        RadioPushSubtitle(msg);
        return;
    }
    g_lastVoiceTick = now;
    std::snprintf(msg, sizeof(msg), "TC: %s, %s!  [%s]", kTypeWord[type], kSectorWord[dir.sector & 7], info);
    const int32_t args[2] = { type, dir.sector };
    int32_t delay = SpeechPlayQueued(static_cast<uint32_t>(Rd<int32_t>(player, 0x00)), kPhNewTarget, args, 2, 600, true, msg);
    if (delay >= 0)
        LogPrintf("[HITFX] %s: crew callout in %.1fs (shooter %08X%s, type %d, sector %d)\n", why, delay / 100.0,
                  static_cast<uint32_t>(shooterId), guessed ? " guessed" : "", type, dir.sector);
    else
        LogPrintf("[HITFX] %s: crew callout skipped, crew busy talking (subtitle only)\n", why);
}

void Rock(const uint8_t* player, int32_t dx, int32_t dy, int32_t dz, int32_t magnitude) {
    reinterpret_cast<RockFn>(kRockVehicle)(const_cast<uint8_t*>(player), dx, dy, dz, magnitude);
}

void __cdecl Hook_Impact(uint8_t* round, int32_t hitVehicleId) {
    // Bomblets land here one by one, not at the artillery call.
    const int32_t weapon = ValidPtr(round) ? Rd<int32_t>(round, 0x74) : -1;
    const bool bomblet = weapon == 58 || weapon == 59;
    if (ValidPtr(round)) {
        if (bomblet) RadioArtilleryImpact(round);
        HitFeedbackOnImpact(round, hitVehicleId, bomblet);
        TcSpotterOnImpact(round, hitVehicleId);
    }
    g_diagImpact = true;
    reinterpret_cast<ImpactFn>(addr::ImpactExplosion)(round, hitVehicleId);
    g_diagImpact = false;
    HitFeedbackShowImpact(round, hitVehicleId);
    HitFeedbackShareImpact(round, hitVehicleId, bomblet);
}

} // namespace

void HitFeedbackInstallHooks() {
    int ok = 0;
    for (uint32_t site : kImpactSites)
        if (InstallCallVerified(site, addr::ImpactExplosion, reinterpret_cast<void*>(&Hook_Impact))) ++ok;
    LogPrintf("[HITFX] Taking-fire feedback installed (near-miss impact hooks %d/%d; hits via radio ApplyHit hook)\n",
              ok, static_cast<int>(sizeof(kImpactSites) / sizeof(kImpactSites[0])));
}

void HitFeedbackOnMissionStart() {
    for (auto& sh : g_shakes) sh.active = false;
    g_flashTick = -100000;
    for (auto& t : g_lastSubtitleTick) t = -100000;
    g_lastVoiceTick = -100000;
    g_lastPlinkSoundTick = -100000;
    g_lastPlinkLogTick = -100000;
    g_lastAutoSoundTick = -100000;
    g_lastAutoBurstTick = -100000;
    g_lastAutoEyeTick = -100000;
    g_lastAutoLogTick = -100000;
    g_lastHeloLogTick = -100000;
    g_heloLogCount = 0;
}

void HitFeedbackOnApplyHit(int32_t targetId, int32_t projectileId, int32_t weaponId,
                           int32_t dx, int32_t dy, int32_t dz, bool splash,
                           bool aliveBefore, uint32_t dmgBefore, bool simulatedDamage, bool penetrated) {
    int32_t playerId = mem<int32_t>(addr::g_PlayerVehicleId);
    if (targetId == 0 || targetId != playerId) return;
    const uint8_t* player = FindObject(playerId);
    const uint8_t* td = TankData(player);
    if (!player || !td || !aliveBefore) return;

    bool alive = Alive(player);
    uint32_t dmgAfter = Rd<uint32_t>(td, 0xB4);
    WeaponInfo w = Weapon(weaponId);

    // Threat source: the firing vehicle when known (direct fire), otherwise the impact/blast point.
    int32_t shooterId = ShooterOfRound(projectileId);
    const uint8_t* shooter = (shooterId != 0 && shooterId != playerId) ? FindObject(shooterId) : nullptr;
    int32_t px = Rd<int32_t>(player, 0x40), py = Rd<int32_t>(player, 0x44), pz = Rd<int32_t>(player, 0x48);
    int32_t sx = px + dx, sy = py + dy, sz = pz + dz;
    if (shooter && !splash) { sx = Rd<int32_t>(shooter, 0x40); sy = Rd<int32_t>(shooter, 0x44); sz = Rd<int32_t>(shooter, 0x48); }
    if (sx == px && sz == pz) return; // no direction information at all
    float dirX = static_cast<float>(sx - px), dirZ = static_cast<float>(sz - pz);
    float srcXm = sx / kUnitsPerM, srcZm = sz / kUnitsPerM;
    HullDir dir = HullDirection(player, sx, sy, sz);

    char wname[48];
    CombatAIWeaponName(weaponId, wname, sizeof(wname));
    char from[40];
    ShooterSuffix(splash ? 0 : shooterId, from, sizeof(from));
    char msg[160];

    if (!alive) {
        PlayAt(kSndHitLarge, player, dirX, dirZ, 4.f, 100, 80);
        Flash(Kind::Killed, srcXm, srcZm);
        AddShake(player, srcXm, srcZm, 13.0f);
        LogPrintf("[HITFX] KILLED (vehicle %08X, alive byte now %02X) by %s from %d o'clock\n", static_cast<uint32_t>(playerId),
                  Rd<uint8_t>(td, 0x30), wname, dir.clock);
        return;
    }
    if (simulatedDamage) {
        PlayAt(kSndHitLarge, player, dirX, dirZ, 4.f, 100, 92);
        Flash(Kind::Damaged, srcXm, srcZm);
        AddShake(player, srcXm, srcZm, splash ? 5.5f : 9.f);
        KickSightEye(player, srcXm, srcZm, splash ? 2.2f : 3.6f);
        return; // Keep the physical tank intact and avoid a false deflection callout.
    }
    if (dmgAfter != dmgBefore || penetrated) {
        PlayAt(kSndHitLarge, player, dirX, dirZ, 4.f, 100, 92);
        Flash(Kind::Damaged, srcXm, srcZm);
        AddShake(player, srcXm, srcZm, splash ? 5.5f : 9.0f);
        KickSightEye(player, srcXm, srcZm, splash ? 2.2f : 3.6f);
        if (dmgAfter != dmgBefore) Rock(player, dx, dy, dz, 0x0E38E380); // ~4x main-gun recoil, shoved away from the strike
        LogPrintf("[HITFX] DAMAGED (vehicle %08X) by %s%s (%s) from %d o'clock, dmg %08X->%08X\n", static_cast<uint32_t>(playerId),
                  wname, from, splash ? "blast" : "direct", dir.clock, dmgBefore, dmgAfter);
        const uint32_t lost = dmgAfter & ~dmgBefore;
        const char* fault = lost & 0x40u ? "Lead computer out. Stop before you fire, and lead movers by hand."
                          : lost & 4u    ? "Laser out. Ranges are now estimates."
                          : lost & 8u    ? "Thermal sight out."
                          : lost & 0x10u ? "Commander's sight out." : nullptr;
        if (fault) OverlayShowToast(fault, 6000);
        if (SubtitleReady(Kind::Damaged, 150)) {
            std::snprintf(msg, sizeof(msg), "hit: %s%s, %d o'clock", wname, from, dir.clock);
            CrewCallout(player, splash ? 0 : shooterId, dir, "damaged", msg);
        }
        return;
    }
    if (splash) {
        if (!HeavyRound(w) && !Explosive(w)) return;
        PlayAt(kSndHitSmall, player, dirX, dirZ, 5.f, 85, 0);
        AddShake(player, srcXm, srcZm, 2.5f);
        KickSightEye(player, srcXm, srcZm, 1.4f);
        Rock(player, dx, dy, dz, 0x2400000);
        LogPrintf("[HITFX] blast close aboard (%s) %d o'clock, no damage\n", wname, dir.clock);
        if (SubtitleReady(Kind::Blast, 500)) {
            std::snprintf(msg, sizeof(msg), "[Impact close aboard, %d o'clock]", dir.clock);
            RadioPushSubtitle(msg);
        }
        return;
    }
    if (AutocannonRound(w)) {
        // 20-30mm autocannon bursts hammering composite armor: ZERO hull Rock() (won't pitch our 68-ton
        // tank/turret up), but loud, menacing rapid metallic rattling + super-annoying gunner eye-box
        // vibration and high-frequency sight shudder!
        int32_t now = Now();
        if (now < g_lastAutoSoundTick || now - g_lastAutoSoundTick >= 6) {
            bool newBurst = (now < g_lastAutoBurstTick || now - g_lastAutoBurstTick >= 120);
            g_lastAutoSoundTick = now;
            g_lastAutoBurstTick = now;
            PlayAt(kSndHitSmall, player, dirX, dirZ, 4.f, 95, 108 + (now % 7) * 4);
            if (newBurst) {
                PlayAt(kSndHitLarge, player, dirX, dirZ, 4.f, 68, 134);
            }
        }
        Flash(Kind::Deflected, srcXm, srcZm);
        AddShake(player, srcXm, srcZm, 1.65f, true);
        if (now < g_lastAutoEyeTick || now - g_lastAutoEyeTick >= 5) {
            g_lastAutoEyeTick = now;
            KickSightEye(player, srcXm, srcZm, 2.25f, true);
        }
        if (now < g_lastAutoLogTick || now - g_lastAutoLogTick >= 300) {
            g_lastAutoLogTick = now;
            LogPrintf("[HITFX] AUTOCANNON RATTLE %s%s from %d o'clock (shooter %08X)\n",
                      wname, from, dir.clock, static_cast<uint32_t>(shooterId));
        }
        if (SubtitleReady(Kind::Deflected, 450)) {
            std::snprintf(msg, sizeof(msg), "taking %s fire%s, %d o'clock, armor holding", wname, from, dir.clock);
            CrewCallout(player, shooterId, dir, "autocannon", msg);
        }
        return;
    }
    if (HeavyRound(w)) {
        PlayAt(kSndHitLarge, player, dirX, dirZ, 4.f, 100, 118); // brighter ring than a penetrating hit
        Flash(Kind::Deflected, srcXm, srcZm);
        // A 68-ton tank barely shifts on a glancing ricochet, but the shockwave ("ringing the bell")
        // knocks the gunner's brow slightly off the eyepiece pad.
        AddShake(player, srcXm, srcZm, 2.8f);
        KickSightEye(player, srcXm, srcZm, 2.4f);
        Rock(player, dx, dy, dz, 0x02B00000); // ~0.75x main-gun recoil
        RicochetPlay(ViewPan(player, srcXm, srcZm), w.ke > 0 ? .9f : .6f, // sabot/AP glances ring loudest
                     mem<int32_t>(addr::g_CurrentView) <= 7); // views 0..7 are at the tank
        LogPrintf("[HITFX] DEFLECTED %s%s from %d o'clock (shooter %08X)\n", wname, from, dir.clock, static_cast<uint32_t>(shooterId));
        if (SubtitleReady(Kind::Deflected, 200)) {
            std::snprintf(msg, sizeof(msg), "deflected %s%s, %d o'clock, no damage", wname, from, dir.clock);
            CrewCallout(player, shooterId, dir, "deflected", msg);
        }
        return;
    }
    // Bullets tick on the steel; the gun's own report arrives from where the gun is.
    int32_t now = Now();
    const bool strike = weaponId == 67 && !splash;
    if (now < g_lastPlinkSoundTick || now - g_lastPlinkSoundTick >= 6) {
        g_lastPlinkSoundTick = now;
        if (!BulletStrikePlay(ViewPan(player, srcXm, srcZm), strike ? .6f : .4f, mem<int32_t>(addr::g_CurrentView) <= 7))
            PlayAt(kSndHitSmall, player, dirX, dirZ, strike ? 3.f : 4.f, strike ? 88 : 45, strike ? 145 + (now % 7) * 5 : 105 + (now % 4) * 8);
        if (strike) {
            AddShake(player,srcXm,srcZm,.62f,true);
            KickSightEye(player,srcXm,srcZm,.68f,true);
        }
    }
    if (now < g_lastPlinkLogTick || now - g_lastPlinkLogTick >= 500) {
        g_lastPlinkLogTick = now;
        LogPrintf("[HITFX] small-arms hits (%s%s) from %d o'clock\n", wname, from, dir.clock);
    }
    if (SubtitleReady(Kind::Plink, 1200)) {
        std::snprintf(msg, sizeof(msg), "taking %s fire%s, %d o'clock", wname, from, dir.clock);
        CrewCallout(player, shooterId, dir, "small-arms", msg);
    }
}

void HitFeedbackShowImpact(const uint8_t* round, int32_t hitVehicleId) {
    if (!ValidPtr(round)) return;
    impacts::pool.record(mem<uint32_t>(addr::g_GameTicks), Rd<int32_t>(round, 0x74),
                         {Rd<int32_t>(round, 0x40) / kUnitsPerM, Rd<int32_t>(round, 0x44) / kUnitsPerM,
                          Rd<int32_t>(round, 0x48) / kUnitsPerM}, hitVehicleId > 0);
    tc_gun::burst(Rd<int32_t>(round, 0x74), Rd<int32_t>(round, 0x40) / kUnitsPerM, Rd<int32_t>(round, 0x44) / kUnitsPerM,
                  Rd<int32_t>(round, 0x48) / kUnitsPerM);
    // Where it came from: against its flight, or from its shooter if another PC reported it.
    float fromX = -Rd<int32_t>(round, 0x58) / kUnitsPerM, fromZ = -Rd<int32_t>(round, 0x60) / kUnitsPerM;
    if (std::hypot(fromX, fromZ) < .01f)
        if (const uint8_t* by = FindObject(ShooterOfRound(Rd<int32_t>(round, 0x00), round)); ValidPtr(by)) {
            fromX = (Rd<int32_t>(by, 0x40) - Rd<int32_t>(round, 0x40)) / kUnitsPerM;
            fromZ = (Rd<int32_t>(by, 0x48) - Rd<int32_t>(round, 0x48)) / kUnitsPerM;
        }
    damage::repairUnderFire(Rd<int32_t>(round, 0x74), Rd<int32_t>(round, 0x40) / kUnitsPerM, Rd<int32_t>(round, 0x44) / kUnitsPerM,
                            Rd<int32_t>(round, 0x48) / kUnitsPerM, fromX, fromZ, hitVehicleId > 0 ? uint32_t(hitVehicleId) : 0);
}

void HitFeedbackOnImpact(const uint8_t* round, int32_t hitVehicleId, bool artillery) {
    // Artillery does not tell a garrison that anyone is in sight. Direct fire does.
    if (ValidPtr(round) && !artillery)
        if (const uint8_t* by = FindObject(ShooterOfRound(Rd<int32_t>(round, 0x00), round)); by && SideOf(by) == 0x8000)
            strongpoint::firedOn(Rd<int32_t>(round, 0x40) / kUnitsPerM, Rd<int32_t>(round, 0x48) / kUnitsPerM);
    int32_t playerId = mem<int32_t>(addr::g_PlayerVehicleId);
    if (!ValidPtr(round) || playerId == 0 || hitVehicleId == playerId) return; // direct hits: ApplyHit path
    const uint8_t* player = FindObject(playerId);
    if (!player || !Alive(player)) return;

    int32_t rx = Rd<int32_t>(round, 0x40), ry = Rd<int32_t>(round, 0x44), rz = Rd<int32_t>(round, 0x48);
    int32_t px = Rd<int32_t>(player, 0x40), py = Rd<int32_t>(player, 0x44), pz = Rd<int32_t>(player, 0x48);
    float dxm = (rx - px) / kUnitsPerM, dym = (ry - py) / kUnitsPerM, dzm = (rz - pz) / kUnitsPerM;
    float distM = std::sqrt(dxm * dxm + dym * dym + dzm * dzm);
    if (distM > 32.f || distM < 0.5f) return;

    WeaponInfo w = Weapon(Rd<int32_t>(round, 0x74));
    if (!w.valid || (!HeavyRound(w) && !Explosive(w))) return;
    int32_t shooterId = ShooterOfRound(Rd<int32_t>(round, 0x00), round);
    if (shooterId == playerId) return;
    if (shooterId != 0) {
        const uint8_t* shooter = FindObject(shooterId);
        if (shooter && SideOf(shooter) == SideOf(player)) return; // friendly rounds passing by
    }

    Kind kind = artillery ? Kind::Artillery : Kind::NearMiss;
    float srcXm = rx / kUnitsPerM, srcZm = rz / kUnitsPerM;
    if (distM < 20.f) PlayAt(kSndShellDirt, player, dxm, dzm, std::min(distM, 6.f), 90, 0); // debris on the hull
    if (distM < 12.f) Rock(player, rx - px, ry - py, rz - pz, 0x2000000);
    if (distM < 20.f) AddShake(player, srcXm, srcZm, distM < 12.f ? 2.2f : 1.1f);
    LogPrintf("[HITFX] %s %.0fm away\n", artillery ? "artillery impact" : "near miss", distM);
    HullDir dir = HullDirection(player, rx, ry, rz);
    char msg[128];
    if (artillery) {
        if (SubtitleReady(kind, 800)) {
            std::snprintf(msg, sizeof(msg), "[Incoming! Rounds impacting %d o'clock]", dir.clock);
            RadioPushSubtitle(msg);
        }
    } else if (SubtitleReady(kind, 500)) {
        std::snprintf(msg, sizeof(msg), "[Near miss, %d o'clock]", dir.clock);
        RadioPushSubtitle(msg);
    }
}

void HitFeedbackShareImpact(const uint8_t* round, int32_t hitVehicleId, bool artillery) {
    if (!NetLanSessionActive() || !ValidPtr(round)) return;
    coop::Burst b;
    b.weapon = Rd<int32_t>(round, 0x74);
    // The stock sprites do for small rounds, and those land many times a second.
    if (impacts::size(b.weapon) < impacts::Size::Shot) return;
    b.shooter = static_cast<uint32_t>(ShooterOfRound(Rd<int32_t>(round, 0x00), round));
    b.struck = hitVehicleId > 0 ? static_cast<uint32_t>(hitVehicleId) : 0;
    b.x = Rd<int32_t>(round, 0x40);
    b.y = Rd<int32_t>(round, 0x44);
    b.z = Rd<int32_t>(round, 0x48);
    b.artillery = artillery;
    coop::shareBurst(b);
}

void HitFeedbackRemoteImpact(int32_t weapon, uint32_t shooter, uint32_t struck, int32_t x, int32_t y, int32_t z,
                             bool artillery) {
    // The same fields a missile has, which keeps its shooter at +0x158. Id 0 matches no local round.
    alignas(4) uint8_t round[0x290]{};
    auto put = [&](int at, int32_t v) { std::memcpy(round + at, &v, sizeof v); };
    put(0x38, 6);
    put(0x40, x); put(0x44, y); put(0x48, z);
    put(0x74, weapon);
    put(0x158, static_cast<int32_t>(shooter));
    if (artillery) RadioArtilleryImpact(round);
    HitFeedbackOnImpact(round, static_cast<int32_t>(struck), artillery);
    HitFeedbackShowImpact(round, static_cast<int32_t>(struck));
}

// ---- Per-frame / overlay ---------------------------------------------------------------------------
void HitFeedbackOnFrame() {
    // Diagnostic trace for friendly attack helos (e.g. AH-1W) to spot why they hold/stall.
    static const bool whole = GetEnvironmentVariableA("M1TP2_RANGE_FLIGHT", nullptr, 0) != 0;
    if (g_heloLogCount >= 10 && !whole) return;
    int32_t now = Now();
    if (now < 1000 || (now >= g_lastHeloLogTick && now - g_lastHeloLogTick < (whole ? 300 : 2000))) return;
    const uint8_t* player = FindObject(mem<int32_t>(addr::g_PlayerVehicleId));
    if (!player) return;
    uint32_t mySide = SideOf(player);
    int count = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    bool any = false;
    for (int i = 0; i < count; ++i) {
        const uint8_t* o = mem<const uint8_t*>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
        if (!ValidPtr(o) || Rd<int32_t>(o, 0x38) != 9) continue; // helicopters
        const uint8_t* td = TankData(o);
        if (!td || !Alive(o) || SideOf(o) != mySide) continue;
        int32_t px = Rd<int32_t>(o, 0x40) / 256, py = Rd<int32_t>(o, 0x44) / 256, pz = Rd<int32_t>(o, 0x48) / 256;
        int32_t dx = Rd<int32_t>(o, 0x8C) / 256, dz = Rd<int32_t>(o, 0x94) / 256;
        int32_t st = Rd<int32_t>(td, 0x18), act = Rd<int32_t>(td, 0x24), timer = Rd<int32_t>(td, 0xD4);
        int32_t wpc = Rd<int32_t>(o, 0x28C), omode = Rd<int32_t>(o, 0x294);
        int32_t wpx = Rd<int32_t>(o, (omode != 0x22 && wpc > 0) ? 0x2A0u : 0x3A8u) / 256;
        int32_t wpz = Rd<int32_t>(o, (omode != 0x22 && wpc > 0) ? 0x2A4u : 0x3ACu) / 256;
        LogPrintf("[HELO] t=%d id=%08X pos=(%d,%d,%d) dest=(%d,%d) st=%d act=%d tmr=%d wpc=%d mode=0x%X wp=(%d,%d)\n",
                  now, static_cast<uint32_t>(Rd<int32_t>(o, 0x00)), px, py, pz, dx, dz, st, act, timer, wpc, omode, wpx, wpz);
        if (whole)
            LogPrintf("[HELO] %08X target=%08X reload=%d burst=%d weapon=%d rule=%d fired=%d ammo=%d/%d/%d/%d flying=%08X range=%d yaw=%d\n",
                      Rd<uint32_t>(o, 0), Rd<uint32_t>(o, 0x88), Rd<int32_t>(o, 0x144) - now, Rd<int32_t>(td, 0x74), Rd<int32_t>(td, 0x80),
                      Rd<int32_t>(td, 0xC), Rd<int32_t>(td, 0xD8), Rd<int32_t>(td, 0x4C), Rd<int32_t>(td, 0x50), Rd<int32_t>(td, 0x54),
                      Rd<int32_t>(td, 0x58), Rd<uint32_t>(o, 0x15C), Rd<int32_t>(td, 0x70) / 256, (Rd<int32_t>(o, 0x78) - Rd<int32_t>(o, 0x4C)) / 11930465);
        any = true;
    }
    if (any) {
        g_lastHeloLogTick = now;
        ++g_heloLogCount;
    }
}

void HitFeedbackGetViewShake(float& x, float& y) {
    x = y = 0.f;
    uint64_t nowMs = SDL_GetTicks();
    for (auto& sh : g_shakes) {
        if (!sh.active) continue;
        float t = static_cast<float>(nowMs - sh.startMs) * .001f;
        float life = sh.rattle ? kRattleLifeSec : kShakeLifeSec;
        if (t >= life) { sh.active = false; continue; }
        if (sh.rattle) {
            // Crisp high-frequency (~18 Hz) armor-rattle vibration, no slow suspension heave.
            float env = std::exp(-t / .11f);
            x += sh.ax * env * std::cos(6.2831853f * 18.5f * t);
            y += sh.ay * env * std::sin(6.2831853f * 21.0f * t + .7f);
        } else {
            // Sharp kick (hull struck), then the hull rocking back on its suspension.
            float kick = std::exp(-t / .13f), sway = .45f * std::exp(-t / .45f) * std::sin(6.2831853f * 2.1f * t);
            x += sh.ax * (kick * std::cos(6.2831853f * 6.5f * t) + sway);
            y += sh.ay * (kick * std::cos(6.2831853f * 5.0f * t + .3f) + sway * .8f);
        }
    }
}

bool HitFeedbackHasVisuals() {
    int32_t now = Now();
    return now >= g_flashTick && now - g_flashTick < 40;
}

namespace {
ImU32 KindColor(Kind k, float a) {
    a = std::clamp(a, 0.f, 1.f);
    switch (k) {
        case Kind::Killed:
        case Kind::Damaged:   return ImGui::GetColorU32(ImVec4(0.85f, 0.12f, 0.06f, a));
        default:              return ImGui::GetColorU32(ImVec4(1.00f, 0.86f, 0.62f, a));
    }
}
} // namespace

// Brief, subtle darkening/tint at the view edges after a heavy hit, strongest on the struck side.
void HitFeedbackDrawOverlay(int winW, int winH) {
    int32_t now = Now();
    int32_t fAge = now - g_flashTick;
    if (fAge < 0 || fAge >= 40) return;
    const uint8_t* player = FindObject(mem<int32_t>(addr::g_PlayerVehicleId));
    if (!player) return;
    float px = Rd<int32_t>(player, 0x40) / kUnitsPerM, pz = Rd<int32_t>(player, 0x48) / kUnitsPerM;

    int vx = 0, vy = 0, vw = 0, vh = 0;
    VideoGetViewport(true, vx, vy, vw, vh);
    if (vw <= 0 || vh <= 0) return;
    int l = std::clamp(mem<int>(addr::g_ClipLeft), 0, 639), r = std::clamp(mem<int>(addr::g_ClipRight), l, 639) + 1;
    int t = std::clamp(mem<int>(addr::g_ClipTop), 0, 479), b = std::clamp(mem<int>(addr::g_ClipBottom), t, 479) + 1;
    float top = static_cast<float>(winH - (vy + vh));
    ImVec2 p0(vx + l * vw / 640.f, top + t * vh / 480.f);
    ImVec2 p1(vx + r * vw / 640.f, top + b * vh / 480.f);
    float w = p1.x - p0.x, h = p1.y - p0.y;
    if (w < 40.f || h < 40.f) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(p0, p1, true);

    float a = 1.f - fAge / 40.f;
    a *= g_flashKind == Kind::Deflected ? .16f : .26f;
    float ang = 0.f;
    bool dirKnown = ScreenAngle(px, pz, g_flashX, g_flashZ, ang);
    auto edgeW = [&](float edgeAng) {
        return dirKnown ? .25f + .75f * std::max(0.f, std::cos(ang - edgeAng)) : 1.f;
    };
    float bw = w * .12f, bh = h * .14f;
    ImU32 clear = KindColor(g_flashKind, 0.f);
    ImU32 cT = KindColor(g_flashKind, a * edgeW(0.f)), cB = KindColor(g_flashKind, a * edgeW(3.14159f));
    ImU32 cL = KindColor(g_flashKind, a * edgeW(-1.5708f)), cR = KindColor(g_flashKind, a * edgeW(1.5708f));
    dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + bh), cT, cT, clear, clear);
    dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - bh), p1, clear, clear, cB, cB);
    dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + bw, p1.y), cL, clear, clear, cL);
    dl->AddRectFilledMultiColor(ImVec2(p1.x - bw, p0.y), p1, clear, cR, cR, clear);
    dl->PopClipRect();
    (void)winW;
}

} // namespace m1
