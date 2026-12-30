#include "combat_ai.h"
#include "smoke.h"
#include "forest_cover.h"
#include "bunker.h"
#include "campaign_hud.h"
#include "campaign_worker.h"
#include "coop_field.h"
#include "tc_gun.h"
#include "proving_grounds.h"
#include "crew.h"
#include "gunship.h"
#include "helicopter.h"
#include "threat.h"
#include "vehicle_damage.h"
#include "vehicle_shape.h"
#include "common.h"
#include "patch.h"
#include "net_lan.h"
#include "objectives.h"
#include "radio_chatter.h"
#include <windows.h>
#include <utility>
#include <algorithm>
#include <unordered_map>
#include <cstdio>
#include <cstring>

namespace m1 {

namespace {

constexpr uint32_t kWeaponTableAddr   = 0x46AE38u; // 69 entries x 112 bytes (0x70)
constexpr uint32_t kWeaponStride      = 112u;
constexpr int      kWeaponCount       = 69;

constexpr uint32_t kArmorTableAddr    = 0x4696C8u; // 30 entries x 200 bytes (0xC8)
constexpr uint32_t kArmorStride       = 200u;
constexpr int      kArmorCount        = 30;

constexpr uint32_t kUnitTableAddr     = 0x479A08u; // 94 entries x 128 bytes (0x80)
constexpr uint32_t kUnitStride        = 128u;
constexpr int      kUnitCount         = 94;

constexpr uint32_t kSelectBestWeapon  = 0x415AE0u;
constexpr uint32_t kSetActiveWeapon   = 0x415900u;
constexpr uint32_t kCanSpotTarget     = 0x415DA0u;
constexpr uint32_t kGetTargetObj      = 0x42B740u;
constexpr uint32_t kDist3D            = 0x458DA7u;
constexpr uint32_t kBearing3D         = 0x406330u;
constexpr uint32_t kHeloFindRetreat   = 0x404DE0u;
constexpr uint32_t kHeloRetreatSite   = 0x4059EAu;

constexpr uint32_t kHeloAcquireSelectSite = 0x405B01u;
constexpr uint32_t kSelectWeaponSites[] = {
    0x405C35u, 0x416EE6u, 0x416F45u, 0x420ED3u
};
constexpr uint32_t kCanSpotSites[] = {
    0x416086u, 0x416E74u, 0x4200DBu
};

static inline float CurrentOpforLowVis() {
    int32_t skyPreset = mem<int32_t>(addr::g_SkyPreset);
    bool isNight      = (mem<int32_t>(addr::g_WorldNight) != 0);
    float fogStart    = mem<float>(addr::g_SkyFogStart);
    return combat_ai::OpforLowVisFactor(skyPreset, isNight, fogStart);
}

struct WeaponPatchOrig {
    int32_t maxRange = 0;
    int32_t keClose  = 0;
    int32_t keFar    = 0;
    bool    captured = false;
};

WeaponPatchOrig g_origW38{}; // 125mm APFSDS (T-80U / T-90E)
WeaponPatchOrig g_origW39{}; // 125mm APDS   (T-72B1 / T-72M1)
WeaponPatchOrig g_origW48{}; // 14.5mm KPVT / 12.7mm AP (BRDM-2 / BTR-80 / roof HMG)
bool            g_tablesEnhanced = false;

std::unordered_map<uint32_t, int> g_heloShotsSinceRetreat;
uint32_t g_nightRng = 0xA171C3B5u; // SeedAim

struct SmokeState {
    uint32_t id = 0;
    uint32_t lastSmokeTick = 0;
    uint32_t lastDmg = 0;
    bool hasSmoke = false;
    bool hasDmg = false;
};
SmokeState g_smokeState[128]{};

// Every launch used to start with the same errors. A range run with a seed still repeats itself.
static void SeedAim() {
    char seed[16]{};
    const DWORD n = GetEnvironmentVariableA("M1TP2_RANGE_SEED", seed, sizeof seed);
    uint32_t v = n && n < sizeof seed ? uint32_t(std::strtoul(seed, nullptr, 10)) : uint32_t(GetTickCount64()) ^ (GetCurrentProcessId() << 16);
    v += 0x9E3779B9u;
    v = (v ^ (v >> 16)) * 0x85EBCA6Bu;
    v = (v ^ (v >> 13)) * 0xC2B2AE35u;
    g_nightRng = (v ^ (v >> 16)) | 1; // never 0, where it would stay
}

static inline float NightRandUnit() {
    g_nightRng ^= g_nightRng << 13;
    g_nightRng ^= g_nightRng >> 17;
    g_nightRng ^= g_nightRng << 5;
    return static_cast<float>(g_nightRng & 0xFFFFu) / 65536.0f;
}

// Triangular bell-curve random in [-1, +1] for realistic aiming dispersion.
static inline float NightRandSignedTri() {
    return (NightRandUnit() + NightRandUnit()) - 1.0f;
}

// Approx unit Gaussian (mean 0, sigma 1, clamped to [-3, +3]) via CLT of 4 uniforms.
static inline float RandGauss() {
    float sum = (NightRandUnit() + NightRandUnit() + NightRandUnit() + NightRandUnit()) - 2.0f;
    return std::clamp(sum * 1.7320508f, -3.0f, 3.0f);
}

// Per-frame velocity cache so target maneuvering/jinking rate is live at fire time
// (fixes tanks reloading every ~6-8s clearing the old 2.5s window).
struct VelEntry {
    uint32_t id    = 0;
    uint32_t tick  = 0;
    float    vx    = 0.f;
    float    vz    = 0.f;
    float    accel = 0.f;
};
static VelEntry g_velCache[64]{};
static uint32_t g_velLastTick = 0;

static float LookupTargetAccel(uint32_t id) {
    for (const auto& e : g_velCache) {
        if (e.id == id) return e.accel;
    }
    return 0.f;
}

static inline bool CombatAIActive() {
    return g_cfg.realisticCombatAI;
}

static inline bool ValidPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000u && v < 0x80000000u;
}

static void PatchWeaponKe(int wid, WeaponPatchOrig& orig, bool enhance,
                          int32_t newMaxRangeM, int32_t newKeClose, int32_t newKeFar) {
    if (wid < 0 || wid >= kWeaponCount) return;
    uint32_t row = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
    if (!orig.captured) {
        orig.maxRange = mem<int32_t>(row + 8u);
        orig.keClose  = mem<int32_t>(row + 12u);
        orig.keFar    = mem<int32_t>(row + 16u);
        orig.captured = true;
    }
    int32_t vals[3];
    if (enhance) {
        vals[0] = newMaxRangeM * 256;
        vals[1] = newKeClose;
        vals[2] = newKeFar;
    } else {
        vals[0] = orig.maxRange;
        vals[1] = orig.keClose;
        vals[2] = orig.keFar;
    }
    WriteBytes(row + 8u, vals, sizeof(vals));
}

} // namespace

void CombatAIWeaponName(int32_t wid, char* out, unsigned cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (wid < 0 || wid >= kWeaponCount) {
        std::snprintf(out, cap, "AT round");
        return;
    }
    uint32_t row = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
    uint32_t namePtr = mem<uint32_t>(row + 100u);
    if (namePtr < 0x400000u || namePtr >= 0x600000u) {
        std::snprintf(out, cap, "AT round");
        return;
    }
    const char* src = reinterpret_cast<const char*>(static_cast<uintptr_t>(namePtr));
    size_t dst = 0;
    bool prevSpace = true;
    for (size_t i = 0; i < 40 && src[i] != '\0' && dst + 1 < cap; ++i) {
        unsigned char ch = static_cast<unsigned char>(src[i]);
        if (ch == '\n' || ch == '\r' || ch == ' ') {
            if (!prevSpace) {
                out[dst++] = ' ';
                prevSpace = true;
            }
        } else if (ch >= 32 && ch < 127) {
            out[dst++] = static_cast<char>(ch);
            prevSpace = false;
        }
    }
    while (dst > 0 && out[dst - 1] == ' ') --dst;
    out[dst] = '\0';
    if (dst == 0) std::snprintf(out, cap, "AT round");
}

namespace {

// The round in each tank gun. The stock game forgets it whenever the crew loses its target for a moment, and starts
// a full reload when the target is back, even with the same round.
struct LoadedRound { int32_t weapon = -1, rounds = 0; uint32_t target = 0; int32_t since = 0, ready = 0; };
static std::unordered_map<uint32_t, LoadedRound> g_loaded;
constexpr int32_t kNoScore = -10000000;

static int32_t LoadRound(void* vehicle, uint32_t id, uint32_t target, int32_t best, const combat_ai::WeaponCandidate (&slots)[6], const int32_t (&scores)[6]) {
    const auto set = reinterpret_cast<int32_t(__cdecl*)(void*, int32_t, int32_t)>(kSetActiveWeapon);
    auto* v = static_cast<uint8_t*>(vehicle);
    const auto& selected = *reinterpret_cast<const int32_t*>(*reinterpret_cast<uint8_t**>(v + 0x288) + 0x80);
    auto& ready = *reinterpret_cast<int32_t*>(v + 0x144);
    static const bool keeps = [] {
        char text[16];
        return !(campaign_worker::active() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_KEEPROUND", text, sizeof text) && !std::atoi(text));
    }();
    const auto slot = [&](int32_t weapon) {
        for (int i = 0; i < 6; ++i) if (slots[i].id == weapon) return i;
        return -1;
    };
    auto& gun = g_loaded[id];
    const int32_t now = mem<int32_t>(addr::g_GameTicks);
    int32_t loaded = combat_ai::TankGun(selected) ? selected : -1;
    const bool forgotten = selected == -1 && gun.weapon >= 0 && slot(gun.weapon) >= 0 && slots[slot(gun.weapon)].ammo == gun.rounds;
    if (forgotten) loaded = gun.weapon; // not fired since
    int32_t chosen = best;
    if (keeps && loaded >= 0 && loaded != best) {
        const int32_t mine = slot(loaded) >= 0 ? scores[slot(loaded)] : kNoScore, top = scores[slot(best)];
        const bool same = gun.target == target;
        if (mine != kNoScore && combat_ai::KeepsRound(mine, top, same, now - gun.since, loaded, best)) chosen = loaded;
        if (campaign_worker::active())
            LogPrintf("[ROUND] %u loaded=%d (%d) best=%d (%d) target=%08X same=%d since=%d keep=%d\n", id, loaded, mine, best, top, target,
                      same, now - gun.since, chosen == loaded);
    }
    const bool still = chosen == loaded;
    set(vehicle, chosen, 0);
    if (keeps && forgotten && still && gun.ready - ready < 0) ready = gun.ready;
    if (!still) gun.since = now, gun.target = target;
    gun.weapon = chosen;
    gun.rounds = slots[slot(chosen)].ammo;
    gun.ready = ready;
    return chosen;
}

static int32_t SelectBestWeaponImpl(void* shooterVeh, bool allowOutOfRange, bool look = false) {
    using SelectFn  = int32_t(__cdecl*)(void*);
    using SetWepFn  = int32_t(__cdecl*)(void*, int32_t, int32_t);
    using GetTgtFn  = void*(__cdecl*)(void*);
    using Dist3DFn  = int32_t(__cdecl*)(int32_t, int32_t, int32_t);
    using BearingFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);

    if (look && !CombatAIActive()) return -1;
    if (!CombatAIActive() || !ValidPtr(shooterVeh)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    const uint8_t* shooter = static_cast<const uint8_t*>(shooterVeh);
    const uint8_t* sData = *reinterpret_cast<const uint8_t* const*>(shooter + 0x288);
    if (!ValidPtr(sData)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    // Keep the player's manual ammo selection completely stock
    uint32_t shooterId = *reinterpret_cast<const uint32_t*>(shooter + 0x00);
    if (static_cast<int32_t>(shooterId) == mem<int32_t>(addr::g_PlayerVehicleId) &&
        *reinterpret_cast<const int32_t*>(sData + 0xF0) != 0) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    void* tgtPtr = reinterpret_cast<GetTgtFn>(kGetTargetObj)(shooterVeh);
    if (!ValidPtr(tgtPtr)) {
        reinterpret_cast<SetWepFn>(kSetActiveWeapon)(shooterVeh, -1, 0);
        return -1;
    }

    const uint8_t* target = static_cast<const uint8_t*>(tgtPtr);
    const uint8_t* tData = *reinterpret_cast<const uint8_t* const*>(target + 0x288);
    if (!ValidPtr(tData)) {
        return reinterpret_cast<SelectFn>(kSelectBestWeapon)(shooterVeh);
    }

    int32_t sx = *reinterpret_cast<const int32_t*>(shooter + 0x40);
    int32_t sy = *reinterpret_cast<const int32_t*>(shooter + 0x44);
    int32_t sz = *reinterpret_cast<const int32_t*>(shooter + 0x48);
    int32_t tx = *reinterpret_cast<const int32_t*>(target + 0x40);
    int32_t ty = *reinterpret_cast<const int32_t*>(target + 0x44);
    int32_t tz = *reinterpret_cast<const int32_t*>(target + 0x48);

    int32_t dist = reinterpret_cast<Dist3DFn>(kDist3D)(tx - sx, ty - sy, tz - sz);

    // Match stock aspect calculation (0x415B48..0x415B91): 0=front, 1=side, 2=rear
    int32_t bearing = reinterpret_cast<BearingFn>(kBearing3D)(sx, sy, sz, tx, ty, tz);
    int32_t tHeading = *reinterpret_cast<const int32_t*>(target + 0x4C);
    uint32_t rel = uint32_t(bearing) - uint32_t(tHeading);
    uint32_t absRel = std::min(rel,0u-rel);
    int32_t aspect = 0;
    if (absRel > 0x1FFFFFE0) aspect = 1;
    if (absRel > 0x5FFFFFA0) aspect = 2;

    int32_t armorCls = *reinterpret_cast<const int32_t*>(tData + 0x84);
    armorCls = std::clamp(armorCls, 0, kArmorCount - 1);
    uint32_t armorRow = kArmorTableAddr + static_cast<uint32_t>(armorCls) * kArmorStride;
    uint32_t zoneAddr = armorRow + 4u + static_cast<uint32_t>(aspect) * 28u;
    uint32_t topAddr  = armorRow + 4u + 6u * 28u;

    combat_ai::TargetArmorInfo tgt{};
    tgt.flags = *reinterpret_cast<const uint32_t*>(tData + 0x30);
    tgt.ke    = mem<int32_t>(zoneAddr + 0u);
    tgt.ce    = mem<int32_t>(zoneAddr + 4u);
    tgt.he    = mem<int32_t>(zoneAddr + 8u);
    tgt.topKe = mem<int32_t>(topAddr + 0u);
    tgt.topCe = mem<int32_t>(topAddr + 4u);

    unsigned victim = *reinterpret_cast<const unsigned*>(target+0x74);
    if (damage::enabled() && *reinterpret_cast<const int*>(target+0x38)==1 &&
        victim<94 && victim!=88 && (victim<24 || victim>26)) {
        tgt.enhanced=true;
        tgt.front=mem<int>(armorRow+4);
        tgt.hullKeBlock=mem<int>(zoneAddr+12);
        tgt.hullCeBlock=mem<int>(zoneAddr+16);
        tgt.hullTandemBlock=mem<int>(zoneAddr+20);
        tgt.roofCeBlock=mem<int>(topAddr+16);
        tgt.kill=mem<int>(kUnitTableAddr+victim*kUnitStride+108);
        tgt.oblique=damage::aspect(rel,aspect);
    }
    int32_t unitType = *reinterpret_cast<const int32_t*>(shooter + 0x74);
    int32_t objType  = *reinterpret_cast<const int32_t*>(shooter + 0x38);
    bool isOpforMbt = false;
    if (unitType >= 0 && unitType < kUnitCount) {
        uint32_t uRow = kUnitTableAddr + static_cast<uint32_t>(unitType) * kUnitStride;
        uint32_t uSide = mem<uint32_t>(uRow + 64u) & 0xC000u;
        uint32_t uRole = mem<uint32_t>(uRow + 116u);
        isOpforMbt = (uSide == 0x4000u && uRole == 1u);
    }

    combat_ai::ShooterContext sc{};
    sc.shooterId  = shooterId;
    sc.isOpforMbt = isOpforMbt;
    sc.isHelo     = (objType == 9);
    sc.apache     = sc.isHelo && (unitType == 55 || unitType == 56) &&
                    (*reinterpret_cast<const uint32_t*>(sData + 0x30) & 0xc000) == 0x8000;
    sc.isMoving        = ((*reinterpret_cast<const uint32_t*>(sData + 0xB4) & 4u) != 0);
    if (tgt.enhanced) {
        int speed=*reinterpret_cast<const int*>(shooter+0x70);
        sc.isMoving=speed>128 || speed< -128;
    }
    sc.dist            = dist;
    sc.allowOutOfRange = allowOutOfRange && sc.isHelo;

    combat_ai::WeaponCandidate slots[6]{};
    const int32_t* wepIds = reinterpret_cast<const int32_t*>(sData + 0x34);
    const int32_t* ammos  = reinterpret_cast<const int32_t*>(sData + 0x4C);
    for (int i = 0; i < 6; ++i) {
        int32_t wid = wepIds[i];
        if (wid < 0 || wid >= kWeaponCount) continue;
        uint32_t wRow = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
        slots[i].id         = wid;
        slots[i].minRange   = mem<int32_t>(wRow + 4u);
        slots[i].maxRange   = mem<int32_t>(wRow + 8u);
        slots[i].keClose    = mem<int32_t>(wRow + 12u);
        slots[i].keFar      = mem<int32_t>(wRow + 16u);
        slots[i].cePen      = mem<int32_t>(wRow + 20u);
        slots[i].blast      = mem<int32_t>(wRow + 24u);
        slots[i].targetMask = mem<uint32_t>(wRow + 32u);
        slots[i].guidance   = mem<int32_t>(wRow + 40u);
        slots[i].ammo       = ammos[i];
        slots[i].roof = mem<int>(wRow+44)!=0;
        slots[i].tandem = mem<int>(wRow+48)!=0;
    }

    int32_t scores[6];
    std::fill_n(scores, 6, kNoScore);
    int32_t chosen = combat_ai::ChooseBestWeapon(sc, tgt, slots, 6, scores);
    if (look) return chosen;
    if (!sc.isHelo && combat_ai::TankGun(chosen)) return LoadRound(shooterVeh, shooterId, *reinterpret_cast<const uint32_t*>(target), chosen, slots, scores);
    if (sc.isHelo && gunship::controls(uint32_t(reinterpret_cast<uintptr_t>(shooterVeh)))) {
        chosen = gunship::weapon(uint32_t(reinterpret_cast<uintptr_t>(shooterVeh)), chosen);
        reinterpret_cast<SetWepFn>(kSetActiveWeapon)(shooterVeh, chosen, 0);
        return chosen;
    }
    // Attack states 2 (closing) and 3 (hovering) do nothing at all without a weapon, so a helicopter
    // that spent its long-range missiles hung there for the rest of the battle. State 0 picks again:
    // it closes in when a remaining weapon could do the job, and drops the target when none can.
    auto& state = *reinterpret_cast<int32_t*>(const_cast<uint8_t*>(sData) + 0x18);
    if (sc.isHelo && chosen == -1 && !allowOutOfRange) {
        sc.allowOutOfRange = true;
        if (state == 3 || (state == 2 && combat_ai::ChooseBestWeapon(sc, tgt, slots, 6) == -1)) {
            LogPrintf("[HELO] %u cannot reach its target at %d m, state %d -> 0\n", shooterId, dist/256, state);
            state = 0;
            *reinterpret_cast<int32_t*>(const_cast<uint8_t*>(sData) + 0xD4) = 0;
        }
    }
    reinterpret_cast<SetWepFn>(kSetActiveWeapon)(shooterVeh, chosen, 0);
    return chosen;
}

static int32_t __cdecl Hook_SelectBestWeapon(void* shooterVeh) {
    return SelectBestWeaponImpl(shooterVeh, false);
}

static int32_t __cdecl Hook_SelectBestWeaponHeloAcquire(void* shooterVeh) {
    const int32_t chosen = SelectBestWeaponImpl(shooterVeh, true);
    return helicopter::takes(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(shooterVeh)), chosen) ? chosen : -1;
}

static int32_t __cdecl Hook_HeloPostShotRetreat(void* heloVeh, int32_t x, int32_t z) {
    using RetreatFn = int32_t(__cdecl*)(void*, int32_t, int32_t);
    if (ValidPtr(heloVeh) && gunship::controls(uint32_t(reinterpret_cast<uintptr_t>(heloVeh)))) return 0; // it breaks off on its own
    if (!CombatAIActive() || !ValidPtr(heloVeh)) {
        return reinterpret_cast<RetreatFn>(kHeloFindRetreat)(heloVeh, x, z);
    }

    const uint8_t* helo = static_cast<const uint8_t*>(heloVeh);
    const uint8_t* hData = *reinterpret_cast<const uint8_t* const*>(helo + 0x288);
    uint32_t heloId = *reinterpret_cast<const uint32_t*>(helo + 0x00);
    int32_t  targetId = *reinterpret_cast<const int32_t*>(helo + 0x88);
    uint32_t dmgFlags = ValidPtr(hData) ? *reinterpret_cast<const uint32_t*>(hData + 0xB4) : 0xFFu;

    int& shots = g_heloShotsSinceRetreat[heloId];
    // Stay on station for a 2-shot burst when healthy and tracking a live target,
    // then pop flares and relocate like stock v1.2 so helos stay active without becoming v1.1 hover-turrets.
    if (shots < 1 && targetId != 0 && (dmgFlags & 0x7Fu) == 0u) {
        shots++;
        return 0;
    }
    shots = 0;
    return reinterpret_cast<RetreatFn>(kHeloFindRetreat)(heloVeh, x, z);
}

// Whether the crew of an MG bunker leaves its present target alone for now.
static bool NestHolds(bunker::Site& fort, uint32_t p, unsigned now) {
    const auto id=mem<unsigned>(p+0x88);
    const auto t=id?reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id):0;
    if (!t || mem<int>(t+0x38)!=1) return false;
    const auto cls=tc_spotter::classifyUnit(mem<int>(t+0x74),1);
    auto d=[&](int o) { return float(mem<int>(t+o)-mem<int>(p+o))/256; };
    return fort.holds(std::hypot(d(0x40),d(0x48)),cls==tc_spotter::TargetClass::Mbt || cls==tc_spotter::TargetClass::Ifv,
                      id==mem<unsigned>(addr::g_PlayerVehicleId) ? tc_gun::exposed() : coop::hatchUp(id),now);
}

static int32_t __cdecl Hook_CanSpotTarget(void* targetObj, void* observerObj, int32_t forceSpot);

// Anti-aircraft crews look at the sky first. The stock ones took whatever they noticed: a 2S6 fired its 30 mm at a tank
// 3.5 km away with two Apaches in view.
struct AirWatch { uint32_t target = 0; int next = 0; };
static std::unordered_map<uint32_t, AirWatch> g_airWatch;
static int g_airWatchTick = 0;

static bool IsAircraft(uint32_t o) { return o && (mem<int>(o + 0x38) == 9 || mem<int>(o + 0x38) == 14); }

static void WatchTheSky(uint32_t p, uint32_t td) {
    const int now = mem<int>(addr::g_GameTicks);
    if (now < g_airWatchTick) g_airWatch.clear(); // a new battle
    g_airWatchTick = now;
    if (!mem<uint8_t>(td + 0x30) || mem<int>(td + 0x28) == -1 || mem<int>(td + 0x74)) return; // out of action, or in a burst
    const auto id = mem<uint32_t>(p);
    if (id >> 24 != (mem<uint32_t>(addr::g_LocalMachineId) & 0xff)) return;
    auto& watch = g_airWatch[id];
    if (now < watch.next) return;
    watch.next = now + 50;
    auto& ordered = mem<uint32_t>(td + 0xd0); // the target it is told to take
    if (ordered && ordered != watch.target) return;

    uint32_t best = 0;
    float nearest = 1e9f;
    const int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (!ValidPtr(reinterpret_cast<const void*>(o)) || !IsAircraft(o)) continue;
        const auto data = mem<uint32_t>(o + 0x288);
        if (!ValidPtr(reinterpret_cast<const void*>(data)) || !mem<uint8_t>(data + 0x30)
            || !reinterpret_cast<int(__cdecl*)(uint32_t, uint32_t)>(0x415D20)(o, p)) continue;
        const auto d = [&](int k) { return float(mem<int>(o + k) - mem<int>(p + k)) / 256.f; };
        const float dist = std::hypot(d(0x40), d(0x44), d(0x48));
        float reach = 0;
        for (int k = 0; k < 6; ++k) {
            const int w = mem<int>(td + 0x34 + 4 * k);
            if (w < 0 || w >= kWeaponCount || mem<int>(td + 0x4c + 4 * k) <= 0) continue;
            const uint32_t row = kWeaponTableAddr + unsigned(w) * kWeaponStride;
            if (mem<uint32_t>(row + 32) & mem<uint32_t>(data + 0x30) & 0xfc00) reach = std::max(reach, CombatAIWeaponReach(w) * (CombatAIGuided(w) ? 1.f : 1.25f));
        }
        if (dist > reach) continue;
        // Two crews do not both take the nearest one when there are others.
        float score = dist;
        for (const auto& [other, w] : g_airWatch) if (other != id && w.target == mem<uint32_t>(o) && now - w.next < 100) score += 1500;
        if (score >= nearest) continue;
        if (!Hook_CanSpotTarget(reinterpret_cast<void*>(o), reinterpret_cast<void*>(p), combat_ai::HasAirRadar(mem<int>(p + 0x74)))) continue;
        nearest = score;
        best = mem<uint32_t>(o);
    }
    const auto current = mem<uint32_t>(p + 0x88);
    const auto held = current ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(current) : 0;
    if (best && IsAircraft(held) && mem<uint8_t>(mem<uint32_t>(held + 0x288) + 0x30)) best = current; // stays with its aircraft
    if (ordered == watch.target) ordered = best;
    if (best && best != current) {
        mem<uint32_t>(p + 0x88) = 0; // the stock scan takes the ordered one now
        mem<int>(td + 0x6c) = 0;
        mem<int>(td + 8) = now - 1;
        LogPrintf("[AIR-DEFENSE] %08X (unit %d) takes aircraft %08X\n", id, mem<int>(p + 0x74), best);
    }
    watch.target = best;
}

// Both native vehicle AI updates call 0x416b50 with one object pointer.
// Keep the real 16-round bursts and ammo checks. A tracking Shilka can
// rescan between bursts without repeating the full initial search delay.
static void __cdecl UpdateGunner(uint32_t p) {
    auto update=reinterpret_cast<void(__cdecl*)(uint32_t)>(0x416b50);
    auto* nest=p && mem<int>(p+0x38)==13 ? bunker::find(mem<unsigned>(p)) : nullptr;
    if (nest && !nest->reinforced) {
        auto& fort=*nest;
        auto td=mem<unsigned>(p+0x288);
        if (!td || !mem<uint8_t>(td+0x30) || !bunker::beltFed(mem<int>(td+0x34))) return update(p);
        unsigned now=mem<unsigned>(addr::g_GameTicks);
        if (fort.shotAt && now-fort.shotAt>=100) fort.firingAt=fort.shotAt=0;
        if (fort.empty || fort.reloading(now) || range::holdFire(reinterpret_cast<void*>(p),false)) return;
        fort.reloadUntil=0;
        // Stock infantry waits 5-12 seconds between scans. This range gunner
        // remains on watch, retaining native acquisition, aim and line of sight.
        auto& next=mem<unsigned>(td+8);
        int before=mem<int>(td+0x4c);
        auto& burst=mem<int>(td+0x74);
        auto& cooldown=mem<unsigned>(p+(mem<int>(td+0xfc)?0x7e0:0x144));
        if (NestHolds(fort,p,now)) {
            burst=0; // looks for other targets meanwhile
            if (int(cooldown-now)<20) cooldown=now+20;
        }
        // Crews open fire up to a quarter beyond the range in the weapon table. Only this gun gets the longer one.
        auto& listed=mem<int>(kWeaponTableAddr+mem<int>(td+0x34)*kWeaponStride+8);
        const int stock=std::exchange(listed,bunker::Site::gunReach*256*4/5);
        update(p);
        listed=stock;
        int left=mem<int>(td+0x4c);
        if (left==before) {
            if (int(next-now)>40) next=now+40;
            return;
        }
        // FireWeapon decrements actual ammunition and its per-actor burst
        // counter. Never modify the shared PKM row or replenish ammunition.
        fort.firingAt=mem<unsigned>(p+0x88);
        fort.shotAt=now;
        fort.empty=left<=0;
        burst=fort.empty?0:left%bunker::Site::beltSize;
        if (burst) {
            cooldown=now+bunker::Site::shotTicks;
        } else if (!fort.empty) {
            fort.reloadUntil=now+bunker::Site::reloadTicks;
            next=fort.reloadUntil-1;
            cooldown=fort.reloadUntil;
        }
        return;
    }
    if (!p || mem<int>(p+0x38)!=1) return update(p);
    auto td=mem<unsigned>(p+0x288);
    if (!td) return update(p);
    auto& next=mem<unsigned>(td+8);
    auto prior=next;
    auto target=mem<unsigned>(p+0x88);
    int burst=mem<int>(td+0x74);
    const bool airDefense=CombatAIActive() && combat_ai::IsAirDefense(mem<int>(p+0x74));
    if (airDefense) WatchTheSky(p,td);
    const int looks=mem<int>(td+0x6c);
    target=mem<unsigned>(p+0x88);
    update(p);
    if (!mem<unsigned char>(td+0x30)) return;
    unsigned now=mem<unsigned>(addr::g_GameTicks);
    if (auto s=crew::skills(mem<unsigned>(p)); s && next!=prior && int(next-now)>=100) {
        int base=400-100*std::clamp(mem<int>(td+0x1c),0,3);
        int random=std::clamp(int(next-now)-base,0,600);
        next=now+s->reaction()+random;
    }
    if (airDefense && next!=prior && mem<unsigned>(p+0x88)) {
        const int unit=mem<int>(p+0x74);
        const int scan=combat_ai::AirDefenseScan(unit,(mem<uint32_t>(td+0x30)&0xc000)==0x4000);
        const auto aircraft=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<unsigned>(p+0x88));
        if (IsAircraft(aircraft)) {
            if (int(next-now)>scan) next=now+scan;
            // The stock crew ranges along the barrel and starts over when that is 50 m off: it never got a shot at a jet.
            if (looks==0 && target==mem<unsigned>(p+0x88) && !mem<int>(td+0x6c) && !mem<int>(td+0x74) && mem<int>(td+0x80)!=-1) {
                int yaw=0, pitch=0, range=0;
                reinterpret_cast<void(__cdecl*)(int,int,int,int,int,int,int*,int*,int*)>(0x4064F0)(
                    mem<int>(aircraft+0x40),mem<int>(aircraft+0x44),mem<int>(aircraft+0x48),
                    mem<int>(p+0x40),mem<int>(p+0x44),mem<int>(p+0x48),&yaw,&pitch,&range);
                if (std::abs(int(unsigned(yaw)-mem<unsigned>(p+0x78))/11930465)<=10) { // degrees: the turret has come round
                    mem<int>(td+0x70)=range;
                    mem<int>(td+0x6c)=1;
                } else next=now+30;
            }
        }
    }
    if (mem<int>(p+0x74)==41 && CombatAIActive()
        && mem<int>(td+0x4c)>0 && mem<int>(td+0x28)!=-1 && !(mem<int>(td+0xb4)&64)) {
        unsigned current=mem<unsigned>(p+0x88);
        if (!current && !target) return;
        if (next==prior && burst!=1) return;
        auto t=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(current?current:target);
        if (!t || mem<int>(t+0x38)!=1) return;
        // Native AI rechecks LOS, traverse and range on each targeting cycle.
        if ((burst==1 && !mem<int>(td+0x74)) || next!=prior) {
            if (int(next-now)>24) next=now+24;
            if (burst==1 && !mem<int>(td+0x74)) {
                auto& reload=mem<unsigned>(p+0x144);
                if (int(reload-now)==100 && mem<int>(td+0x34)==57 && mem<int>(td+0x80)==-1) {
                    // Selecting the only gun again would charge a tank reload.
                    mem<int>(td+0x80)=57;
                    reload=now+24;
                }
            }
        }
    }
}

// Seeing an enemy and reporting it are one step in the stock game: the sighting tick (+0x148) and message 0x47,
// which tells the other machines. The map, the radio and the fire support lists all read that tick.
constexpr uint32_t kReportSite = 0x415EC9u, kPostMessage = 0x457740u;
static bool g_keepQuiet = false;

static int32_t __cdecl Hook_PostSighting(uint32_t id, int32_t msg, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f) {
    using PostFn = int32_t(__cdecl*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);
    return g_keepQuiet ? 0 : reinterpret_cast<PostFn>(kPostMessage)(id, msg, a, b, c, d, e, f);
}

static bool IsAir(const uint8_t* obj) {
    const int32_t type = *reinterpret_cast<const int32_t*>(obj + 0x38);
    return type == 9 || type == 0xE;
}

// The stock look at a jet goes 1.8 m over its middle, which is above the true fuselage. From level or from above
// it met nothing, so no aircraft ever saw a jet. JetBox makes room for that look.
static bool g_lookAtJet = false;

static int32_t SpotAndReport(void* targetObj, void* observerObj, int32_t forceSpot) {
    using SpotFn = int32_t(__cdecl*)(void*, void*, int32_t);
    const auto spot = reinterpret_cast<SpotFn>(kCanSpotTarget);
    if (!ValidPtr(targetObj) || !ValidPtr(observerObj)) return spot(targetObj, observerObj, forceSpot);
    auto* tgt = static_cast<uint8_t*>(targetObj);
    const auto* obs = static_cast<const uint8_t*>(observerObj);
    const auto at = [](const uint8_t* o, int axis) { return *reinterpret_cast<const int32_t*>(o + 0x40 + axis * 4) / 256.0; };
    const float dist = static_cast<float>(std::hypot(at(tgt, 0) - at(obs, 0), at(tgt, 2) - at(obs, 2)));
    auto& sighted = *reinterpret_cast<int32_t*>(tgt + 0x148);
    const int32_t before = sighted;
    g_keepQuiet = !combat_ai::ReportsToMap(IsAir(obs), IsAir(tgt), dist, *reinterpret_cast<const int*>(obs + 0x74));
    g_lookAtJet = *reinterpret_cast<const int32_t*>(tgt + 0x38) == 0xE;
    const int32_t seen = spot(targetObj, observerObj, forceSpot);
    g_lookAtJet = false;
    if (g_keepQuiet) sighted = before;
    g_keepQuiet = false;
    // Name the spotter when an enemy comes (back) onto the map.
    const uint8_t* data = *reinterpret_cast<const uint8_t* const*>(obs + 0x288);
    if (sighted != before && sighted - before > 2000 && ValidPtr(data)
        && (*reinterpret_cast<const uint32_t*>(data + 0x30) & 0xC000u) == (mem<uint32_t>(0x486E50u) & 0xC000u))
        LogPrintf("[IVIS] target %08X (unit %d) reported by %08X (unit %d) at %.0f m\n",
                  *reinterpret_cast<const uint32_t*>(tgt), *reinterpret_cast<const int32_t*>(tgt + 0x74),
                  *reinterpret_cast<const uint32_t*>(obs), *reinterpret_cast<const int32_t*>(obs + 0x74), dist);
    return seen;
}

// Smoke that crews on our side cannot look through. The game's own sight test ignores it.
struct SmokeCloud { float x, z, radius; int from, until; };
static SmokeCloud g_clouds[96];
static int g_cloudHead = 0;
static void AddCloud(float x, float z, float radius, int life) {
    const int now = mem<int32_t>(addr::g_GameTicks);
    g_clouds[g_cloudHead++ % 96] = {x, z, radius, now, now + life};
}
static bool SmokeBetween(float ax, float az, float bx, float bz) {
    const int now = mem<int32_t>(addr::g_GameTicks);
    for (const auto& c : g_clouds)
        if (now >= c.from && now < c.until && combat_ai::LineMeets(ax, az, bx, bz, c.x, c.z, c.radius)) return true;
    return false;
}
// What an AI crew on our side misses: at night it has the same thermal picture as the player, and smoke hides the rest.
// The player's own gunner sees as far as his sight does.
static bool AllyBlindAt(const uint8_t* observer, const uint8_t* target, bool tracks) {
    const uint8_t* own = *reinterpret_cast<const uint8_t* const*>(observer + 0x288);
    if (!ValidPtr(own) || (*reinterpret_cast<const uint32_t*>(own + 0x30) & 0xC000u) != 0x8000u || IsAir(observer) || IsAir(target) ||
        *reinterpret_cast<const uint32_t*>(observer) == mem<uint32_t>(addr::g_PlayerVehicleId)) return false;
    const auto at = [](const uint8_t* o, int k) { return float(*reinterpret_cast<const int32_t*>(o + k) / 256.0); };
    const float ax = at(observer, 0x40), az = at(observer, 0x48), bx = at(target, 0x40), bz = at(target, 0x48);
    const float metres = std::hypot(ax - bx, az - bz);
    if (metres > 600 && SmokeBetween(ax, az, bx, bz)) return true;
    static const bool limited = [] {
        char text[16];
        return !(campaign_worker::active() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_NIGHTSPOT", text, sizeof text) && !std::atoi(text));
    }();
    if (!limited || !CombatAIDark()) return false;
    const int32_t reload = *reinterpret_cast<const int32_t*>(target + 0x144) - mem<int32_t>(addr::g_GameTicks);
    const float chance = combat_ai::AllyNightSpotChance(metres, reload > 0 && reload < 1200, tracks);
    return chance < 1 && NightRandUnit() > chance;
}

static int32_t __cdecl Hook_CanSpotTarget(void* targetObj, void* observerObj, int32_t forceSpot) {
    using Dist3DFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t);

    float lowVis = CombatAIActive() ? CurrentOpforLowVis() : 0.0f;
    // Aircraft take a moment to notice each other.
    if (CombatAIActive() && ValidPtr(observerObj) && ValidPtr(targetObj) && IsAir(static_cast<const uint8_t*>(observerObj)) &&
        IsAir(static_cast<const uint8_t*>(targetObj)) &&
        !helicopter::noticed(uint32_t(reinterpret_cast<uintptr_t>(observerObj)), uint32_t(reinterpret_cast<uintptr_t>(targetObj)))) return 0;
    if (ValidPtr(observerObj)) {
        if (!forceSpot) {
            auto s=crew::skills(*static_cast<unsigned*>(observerObj));
            if (s && NightRandUnit()>s->spot()) return 0;
        }
        float heat=damage::fireIntensity(observerObj);
        if (heat>0 && NightRandUnit()<heat*(forceSpot?.25f:.65f)) return 0;
        // A bunker crew sees only what its slit covers, so it never waits on a target it cannot shoot.
        const auto* fort=bunker::sites.empty() ? nullptr : bunker::find(*static_cast<unsigned*>(observerObj));
        if (fort && ValidPtr(targetObj)) {
            const auto* at=reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(targetObj)+0x40);
            if (!fort->covers({at[0]/256.f,at[1]/256.f+1.2f,at[2]/256.f})) return 0;
        }
    }
    if (CombatAIActive() && ValidPtr(targetObj) && ValidPtr(observerObj) &&
        AllyBlindAt(static_cast<const uint8_t*>(observerObj), static_cast<const uint8_t*>(targetObj), forceSpot != 0)) return 0;
    if (lowVis > 0.01f && ValidPtr(targetObj) && ValidPtr(observerObj)) {
        const uint8_t* tgt = static_cast<const uint8_t*>(targetObj);
        const uint8_t* obs = static_cast<const uint8_t*>(observerObj);
        const uint8_t* obsData = *reinterpret_cast<const uint8_t* const*>(obs + 0x288);
        if (ValidPtr(obsData)) {
            uint32_t obsSide = *reinterpret_cast<const uint32_t*>(obsData + 0x30) & 0xC000u;
            if (obsSide == 0x4000u) {
                int32_t dx = *reinterpret_cast<const int32_t*>(tgt + 0x40) - *reinterpret_cast<const int32_t*>(obs + 0x40);
                int32_t dy = *reinterpret_cast<const int32_t*>(tgt + 0x44) - *reinterpret_cast<const int32_t*>(obs + 0x44);
                int32_t dz = *reinterpret_cast<const int32_t*>(tgt + 0x48) - *reinterpret_cast<const int32_t*>(obs + 0x48);
                int32_t distU = reinterpret_cast<Dist3DFn>(kDist3D)(dx, dy, dz);

                int32_t tgtType   = *reinterpret_cast<const int32_t*>(tgt + 0x38);
                int32_t tgtSpd    = *reinterpret_cast<const int32_t*>(tgt + 0x70);
                const int* fired  = threat::fired(*reinterpret_cast<const uint32_t*>(tgt));

                combat_ai::NightSpotContext ctx{};
                ctx.lowVisFactor    = lowVis;
                ctx.observerIsOpfor = true;
                ctx.targetIsAir     = (tgtType == 9 || tgtType == 0xE);
                ctx.targetMoving    = (tgtSpd >= 512 || tgtSpd <= -512);
                ctx.targetJustFired = fired && mem<int32_t>(addr::g_GameTicks) - *fired < combat_ai::kFlashSeen;
                const int32_t obsUnit = *reinterpret_cast<const int32_t*>(obs + 0x74);
                ctx.flashHunter     = obsUnit == 28 || obsUnit == 38 || obsUnit == 39;
                ctx.forceSpot       = (forceSpot != 0);
                ctx.thermalM        = combat_ai::ThermalReachM(obsUnit);
                ctx.distM           = static_cast<float>(distU) / 256.0f;

                float chance = combat_ai::OpforNightSpotChance(ctx);
                // It shoots at the place where the flash was.
                if (gunship::marked(uint32_t(reinterpret_cast<uintptr_t>(obs)), *reinterpret_cast<const uint32_t*>(tgt))) chance = 1.0f;
                if (chance <= 0.0f) return 0;
                if (chance < 1.0f && NightRandUnit() > chance) return 0;
            }
        }
    }
    return SpotAndReport(targetObj, observerObj, forceSpot);
}

} // namespace

static std::unordered_map<uint32_t, combat_ai::Ranging> g_ranging;

int32_t CombatAIWrapAiFireWeapon(void* shooterObj, int32_t(__cdecl* fireFn)(void*)) {
    using GetTgtFn = void*(__cdecl*)(void*);
    using Dist3DFn = int32_t(__cdecl*)(int32_t, int32_t, int32_t);

    if (!ValidPtr(shooterObj)) return fireFn(shooterObj);
    bool aiActive = CombatAIActive();
    float lowVis = aiActive ? CurrentOpforLowVis() : 0.0f;
    float heat=damage::fireIntensity(shooterObj);
    auto team=crew::skills(*static_cast<unsigned*>(shooterObj));

    uint8_t* shooter = static_cast<uint8_t*>(shooterObj);
    uint8_t* sData   = *reinterpret_cast<uint8_t**>(shooter + 0x288);
    if (!ValidPtr(sData)) {
        return fireFn(shooterObj);
    }

    // The crew may have picked its weapon a second ago, before the oil tank came in between.
    if (aiActive && *reinterpret_cast<const int32_t*>(sData + 0x74) <= 0 &&
        gunship::blocked(uint32_t(reinterpret_cast<uintptr_t>(shooterObj)))) return 0;
    uint32_t shooterId = *reinterpret_cast<const uint32_t*>(shooter + 0x00);
    bool isPlayer = (shooterId == mem<unsigned>(addr::g_PlayerVehicleId));
    uint32_t side = *reinterpret_cast<const uint32_t*>(sData + 0x30) & 0xC000u;
    if (side != 0x4000u || isPlayer) lowVis = 0.0f;
    // The player's own trigger does not come through here. This is his AI gunner, who aims like any other M1A2's.
    bool applyFcs = aiActive;
    if (!applyFcs && !heat && !lowVis && !team) return fireFn(shooterObj);

    void* tgtPtr = reinterpret_cast<GetTgtFn>(kGetTargetObj)(shooterObj);
    if (!ValidPtr(tgtPtr)) {
        return fireFn(shooterObj);
    }

    const uint8_t* tgt = static_cast<const uint8_t*>(tgtPtr);
    int32_t dx = *reinterpret_cast<const int32_t*>(tgt + 0x40) - *reinterpret_cast<const int32_t*>(shooter + 0x40);
    int32_t dy = *reinterpret_cast<const int32_t*>(tgt + 0x44) - *reinterpret_cast<const int32_t*>(shooter + 0x44);
    int32_t dz = *reinterpret_cast<const int32_t*>(tgt + 0x48) - *reinterpret_cast<const int32_t*>(shooter + 0x48);
    float distM = static_cast<float>(reinterpret_cast<Dist3DFn>(kDist3D)(dx, dy, dz)) / 256.0f;

    int32_t wid = *reinterpret_cast<const int32_t*>(sData + 0x80);
    int32_t guidance = 0;
    bool isMissile = false;
    if (wid >= 0 && wid < kWeaponCount) {
        uint32_t wRow = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
        guidance = mem<int32_t>(wRow + 40u);
        isMissile = (guidance != 0);
    }

    combat_ai::NightAimJitter j = combat_ai::OpforNightAimJitter(lowVis, true, isMissile, distM);
    const float sight = combat_ai::NightSightError(*reinterpret_cast<const int32_t*>(shooter + 0x74));
    j.yawHalfDeg *= sight; j.pitchHalfDeg *= sight; j.rangeFracErr *= sight;
    float fcsYaw = 0.f, fcsPitch = 0.f, fcsRng = 0.f;
    float dbgShooterMps = 0.f, dbgCrossMps = 0.f, dbgAccel = 0.f;
    if (applyFcs) {
        float svx = *reinterpret_cast<const int32_t*>(shooter + 0x58) / 256.0f;
        float svz = *reinterpret_cast<const int32_t*>(shooter + 0x60) / 256.0f;
        float tvx = *reinterpret_cast<const int32_t*>(tgt + 0x58) / 256.0f;
        float tvz = *reinterpret_cast<const int32_t*>(tgt + 0x60) / 256.0f;
        float fdx = dx / 256.0f, fdz = dz / 256.0f;
        float horiz = std::sqrt(fdx * fdx + fdz * fdz);
        dbgShooterMps = std::sqrt(svx * svx + svz * svz);
        dbgCrossMps   = (horiz > 1.0f) ? std::fabs((tvx * fdz - tvz * fdx) / horiz) : 0.0f;
        dbgAccel      = LookupTargetAccel(*reinterpret_cast<const uint32_t*>(tgt + 0x00));

        combat_ai::FcsAimContext fctx{};
        fctx.unitType     = *reinterpret_cast<const int32_t*>(shooter + 0x74);
        fctx.objType      = *reinterpret_cast<const int32_t*>(shooter + 0x38);
        fctx.guidance     = guidance;
        fctx.distM        = distM;
        fctx.shooterMps   = dbgShooterMps;
        fctx.tgtCrossMps  = dbgCrossMps;
        fctx.tgtAccelMps2 = dbgAccel;
        fctx.atAircraft   = IsAir(tgt);

        combat_ai::NightAimJitter fj = combat_ai::VehicleFcsAimJitter(fctx);
        fcsYaw   = fj.yawHalfDeg;
        fcsPitch = fj.pitchHalfDeg;
        fcsRng   = fj.rangeFracErr;
        // Stock helicopters fire like a benchrest. A salvo of rockets covers a place, and a gun under the nose shakes.
        if (!guidance && gunship::controls(uint32_t(reinterpret_cast<uintptr_t>(shooterObj)))) {
            fcsYaw   = wid == 50 ? .42f : .15f;
            fcsPitch = wid == 50 ? .16f : .09f;
            j = {}; // it aims at the flash or through its thermal sight, not at what it can make out in the dark
            if (lowVis > .5f && gunship::blind(uint32_t(reinterpret_cast<uintptr_t>(shooterObj)))) fcsYaw *= 1.6f, fcsPitch *= 1.6f;
        }
    }
    if (applyFcs && !isPlayer && side == 0x8000u && !guidance && !IsAir(shooter)) {
        static const float share = [] {
            char text[16];
            return campaign_worker::active() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_ALLYAIM", text, sizeof text) ? std::atoi(text) / 100.f : 1.f;
        }();
        const float blur = share * combat_ai::ThermalAimError(distM, CombatAIDark());
        fcsYaw = std::hypot(fcsYaw, blur);
        fcsPitch = std::hypot(fcsPitch, blur * .7f);
    }
    combat_ai::Ranging* ranging = nullptr;
    if (applyFcs && combat_ai::TankGun(wid)) {
        ranging = &g_ranging[shooterId];
        ranging->lay(*reinterpret_cast<const uint32_t*>(tgt), mem<int32_t>(addr::g_GameTicks), dx / 256.f, dz / 256.f);
        const float left = ranging->error(lowVis, dbgShooterMps,
            combat_ai::ClassifyVehicleFcs(*reinterpret_cast<const int32_t*>(shooter + 0x74)) == combat_ai::FcsTier::ModernFcs);
        for (float* e : {&fcsYaw, &fcsPitch, &fcsRng, &j.yawHalfDeg, &j.pitchHalfDeg, &j.rangeFracErr}) *e *= left;
    }
    if (team && wid>=22 && wid<=25) {
        float error=team->aim();
        j.yawHalfDeg+=.075f*error;
        j.pitchHalfDeg+=.045f*error;
        j.rangeFracErr+=.035f*error;
        heat*=1.f-.055f*team->morale;
    }
    j.yawHalfDeg+=.24f*heat;
    j.pitchHalfDeg+=.15f*heat;
    if (applyFcs && !isPlayer && side == 0x8000u && combat_ai::TankGun(wid) && !guidance && distM > 800 && *reinterpret_cast<const int32_t*>(tgt + 0x38) == 1) {
        static const bool holds = [] {
            char text[16];
            return !(campaign_worker::active() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_HOLDFIRE", text, sizeof text) && !std::atoi(text));
        }();
        const auto* alarm = threat::of(shooterId);
        const bool underFire = alarm && mem<int32_t>(addr::g_GameTicks) - alarm->last < 1000;
        // An even spread of +-h is about as wide as a sigma of 0.41 h.
        const float chance = combat_ai::HitChance(distM, std::hypot(fcsYaw, .41f * j.yawHalfDeg), std::hypot(fcsPitch, .41f * j.pitchHalfDeg));
        if (holds && !combat_ai::WorthFiring(chance, underFire)) return 0;
    }
    if (j.yawHalfDeg <= 0.0f && j.pitchHalfDeg <= 0.0f && j.rangeFracErr <= 0.0f &&
        fcsYaw <= 0.0f && fcsPitch <= 0.0f && fcsRng <= 0.0f) {
        return fireFn(shooterObj);
    }

    // Temporarily perturb aim angles & lased range only for this shot, then restore cleanly.
    constexpr double kBamPerDeg = 4294967296.0 / 360.0;
    int32_t origYaw   = *reinterpret_cast<int32_t*>(shooter + 0x78);
    int32_t origPitch = *reinterpret_cast<int32_t*>(shooter + 0x7C);
    int32_t origRange = *reinterpret_cast<int32_t*>(sData + 0x70);

    float dYawDeg   = NightRandSignedTri() * j.yawHalfDeg + RandGauss() * fcsYaw;
    float dPitchDeg = NightRandSignedTri() * j.pitchHalfDeg + RandGauss() * fcsPitch;
    dYawDeg   = std::clamp(dYawDeg,   -4.5f, 4.5f);
    dPitchDeg = std::clamp(dPitchDeg, -2.5f, 2.5f);

    int32_t dYaw   = static_cast<int32_t>(dYawDeg * kBamPerDeg);
    int32_t dPitch = static_cast<int32_t>(dPitchDeg * kBamPerDeg);
    *reinterpret_cast<int32_t*>(shooter + 0x78) = int32_t(uint32_t(origYaw)+uint32_t(dYaw));
    *reinterpret_cast<int32_t*>(shooter + 0x7C) = int32_t(uint32_t(origPitch)+uint32_t(dPitch));
    float totalRngErr = j.rangeFracErr + fcsRng;
    if (totalRngErr > 0.0f && origRange > 0) {
        float scale = std::clamp(1.0f + NightRandSignedTri() * j.rangeFracErr + RandGauss() * fcsRng, 0.55f, 1.55f);
        *reinterpret_cast<int32_t*>(sData + 0x70) = std::max(256 * 100, static_cast<int32_t>(origRange * scale));
    }

    int32_t res = fireFn(shooterObj);

    *reinterpret_cast<int32_t*>(shooter + 0x78) = origYaw;
    *reinterpret_cast<int32_t*>(shooter + 0x7C) = origPitch;
    *reinterpret_cast<int32_t*>(sData + 0x70)   = origRange;
    if (res && ranging) ranging->fired(mem<int32_t>(addr::g_GameTicks));
    if (res && applyFcs && (fcsYaw > 0.f || fcsPitch > 0.f)) {
        LogPrintf("[FCS] unit=%d w=%d(g=%d) dist=%.0fm sSpd=%.1f xSpd=%.1f acc=%.2f sig=(%.2f,%.2f) d=(%+.2f,%+.2f) round=%d\n",
                  *reinterpret_cast<const int32_t*>(shooter + 0x74), wid, guidance, distM,
                  dbgShooterMps, dbgCrossMps, dbgAccel, fcsYaw, fcsPitch, dYawDeg, dPitchDeg, ranging ? ranging->rounds : 0);
    }
    return res;
}

namespace {

} // namespace

void CombatAIApplyTables() {
    bool want = CombatAIActive();
    if (g_origW38.captured && want == g_tablesEnhanced) return;
    // T-80U / T-90E 125mm APFSDS: realistic 3BM42/46 velocity retention (2400m, 940->580mm KE — deadly inside 1000m)
    PatchWeaponKe(38, g_origW38, want, 2400, 940, 580);
    // T-72B1 / T-72M1 125mm APDS: realistic 3BM22/26 retention (2200m, 620->380mm KE)
    PatchWeaponKe(39, g_origW39, want, 2200, 620, 380);
    // 14.5mm KPVT (BRDM-2 / BTR-80): sights graduated to 2000 m (2500 m extended suppressive fire), same light KE
    PatchWeaponKe(48, g_origW48, want, 2000, 51, 25);
    g_tablesEnhanced = want;
    LogPrintf("[COMBAT-AI] Ballistics tables %s (T-80/90 APFSDS=%d->%d@%dm, T-72 APDS=%d->%d@%dm, 14.5mm=%d->%d@%dm)\n",
              want ? "ENHANCED" : "STOCK",
              want ? 940 : g_origW38.keClose, want ? 580 : g_origW38.keFar, want ? 2400 : g_origW38.maxRange / 256,
              want ? 620 : g_origW39.keClose, want ? 380 : g_origW39.keFar, want ? 2200 : g_origW39.maxRange / 256,
              want ? 51 : g_origW48.keClose, want ? 25 : g_origW48.keFar, want ? 2000 : g_origW48.maxRange / 256);
}

// The mission's sky is set after the window opens, so it is reported from the first battle frames.
static float g_loggedLowVis = -1.f;

void CombatAIOnMissionStart() {
    g_heloShotsSinceRetreat.clear();
    g_ranging.clear();
    g_loaded.clear();
    for (auto& e : g_velCache) e = {};
    for (auto& s : g_smokeState) s = {};
    g_velLastTick = 0;
    CombatAIApplyTables();
    g_loggedLowVis = -1.f;
}

void CombatAIOnFrame() {
    if (!CombatAIActive() || mem<int32_t>(addr::g_GamePaused)) return;
    uint32_t nowTick = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    if (nowTick < g_velLastTick) {
        for (auto& e : g_velCache) e = {};
        g_velLastTick = nowTick;
        return;
    }
    if (nowTick - g_velLastTick < 25u) return; // sample every 0.25 s
    g_velLastTick = nowTick;
    if (const float lv = CurrentOpforLowVis(); lv != g_loggedLowVis) {
        g_loggedLowVis = lv;
        LogPrintf("[COMBAT-AI] Mission visibility: skyPreset=%d night=%d fogStart=%.0fm -> OPFOR low-vis=%.2f\n",
                  mem<int32_t>(addr::g_SkyPreset), mem<int32_t>(addr::g_WorldNight), mem<float>(addr::g_SkyFogStart), lv);
    }

    int objCount = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < objCount; ++i) {
        uint32_t va = mem<uint32_t>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
        const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(va));
        if (!ValidPtr(obj)) continue;
        if (const int type = *reinterpret_cast<const int32_t*>(obj + 0x38); type != 1 && type != 9) continue;
        const uint8_t* td = *reinterpret_cast<const uint8_t* const*>(obj + 0x288);
        if (!ValidPtr(td) || !td[0x30]) continue;

        uint32_t id = *reinterpret_cast<const uint32_t*>(obj + 0x00);
        float vx = *reinterpret_cast<const int32_t*>(obj + 0x58) / 256.0f;
        float vz = *reinterpret_cast<const int32_t*>(obj + 0x60) / 256.0f;

        int slot = -1, empty = -1, oldest = 0;
        for (int s = 0; s < 64; ++s) {
            if (g_velCache[s].id == id) { slot = s; break; }
            if (g_velCache[s].id == 0 && empty < 0) empty = s;
            if (g_velCache[s].tick < g_velCache[oldest].tick) oldest = s;
        }
        if (slot >= 0) {
            float dt = static_cast<int32_t>(nowTick - g_velCache[slot].tick) / 100.0f;
            if (dt >= 0.15f && dt <= 2.0f) {
                float dvx = vx - g_velCache[slot].vx, dvz = vz - g_velCache[slot].vz;
                float inst = std::sqrt(dvx * dvx + dvz * dvz) / dt;
                // Hold peak acceleration smoothly across FCS lead-settling time (~1 s).
                g_velCache[slot].accel = std::max(inst, g_velCache[slot].accel * 0.65f);
            } else if (dt > 2.0f) {
                g_velCache[slot].accel = 0.0f;
            }
            g_velCache[slot].vx = vx; g_velCache[slot].vz = vz; g_velCache[slot].tick = nowTick;
        } else {
            int dst = (empty >= 0) ? empty : oldest;
            g_velCache[dst] = {id, nowTick, vx, vz, 0.0f};
        }
    }
}

// A flare in view drew off every Stinger sooner or later: a Hind drops them all the time.
constexpr uint32_t kFlareSite = 0x4078EBu, kFindFlare = 0x406810u;
static uint32_t __cdecl Hook_FindFlare(uint32_t missile) {
    const auto flare = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(kFindFlare)(missile);
    return flare && CombatAIActive() && NightRandUnit() * 100.f >= float(combat_ai::FlarePercent(mem<int>(missile + 0x74))) ? 0 : flare;
}

static uint32_t g_atgmLogTick = 0;
constexpr double   kDiveM          = 600.;
constexpr uint32_t kAtgmSteerFn    = 0x4064F0u;
constexpr uint32_t kAtgmWireSite   = 0x40779Au; // case 1: TOW / AT-4 / AT-5
constexpr uint32_t kSamSite        = 0x407990u; // case 2: Stinger / SA-13 / SA-16 / SA-19
constexpr uint32_t kAtgmLaserSite  = 0x407AD0u; // case 3/4: AT-8 / AT-9 / AT-10 / AT-11 / Hellfire

static void AtgmSteer(int32_t mx, int32_t my, int32_t mz,
                                   int32_t tx, int32_t ty, int32_t tz,
                                   int32_t* outYaw, int32_t* outPitch, int32_t* outDist) {
    using SteerFn = void(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t,
                                   int32_t*, int32_t*, int32_t*);
    reinterpret_cast<SteerFn>(kAtgmSteerFn)(mx, my, mz, tx, ty, tz, outYaw, outPitch, outDist);
    if (!CombatAIActive() || !outYaw || !outPitch || !outDist) return;

    float fdx = (tx - mx) / 256.f, fdy = (ty - my) / 256.f, fdz = (tz - mz) / 256.f;
    float distM = std::sqrt(fdx * fdx + fdy * fdy + fdz * fdz);
    if (distM < 30.f) return;

    // Match the guided target among live ground vehicles (within 5 m of tx/tz).
    int objCount = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    const uint8_t* matched = nullptr;
    float bestD2 = 25.f;
    for (int i = 0; i < objCount; ++i) {
        uint32_t va = mem<uint32_t>(addr::g_ObjectSlots + 4u * static_cast<uint32_t>(i));
        const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(va));
        if (!ValidPtr(obj) || *reinterpret_cast<const int32_t*>(obj + 0x38) != 1) continue;
        float ox = (*reinterpret_cast<const int32_t*>(obj + 0x40) - tx) / 256.f;
        float oz = (*reinterpret_cast<const int32_t*>(obj + 0x48) - tz) / 256.f;
        float d2 = ox * ox + oz * oz;
        if (d2 < bestD2) { bestD2 = d2; matched = obj; }
    }
    if (!matched) return;

    uint32_t tgtId = *reinterpret_cast<const uint32_t*>(matched + 0x00);
    float tvx = *reinterpret_cast<const int32_t*>(matched + 0x58) / 256.f;
    float tvz = *reinterpret_cast<const int32_t*>(matched + 0x60) / 256.f;
    float horiz = std::sqrt(fdx * fdx + fdz * fdz);
    float crossMps = (horiz > 1.f) ? std::fabs((tvx * fdz - tvz * fdx) / horiz) : 0.f;
    float accel = LookupTargetAccel(tgtId);

    uint32_t nowTick = static_cast<uint32_t>(mem<int32_t>(addr::g_GameTicks));
    float phase = nowTick * 0.035f + static_cast<float>((tgtId * 2654435761u) & 0xFFu) * 0.025f;
    float driftYawDeg = combat_ai::AtgmSteerDriftDeg(crossMps, accel, distM, phase);
    if (driftYawDeg == 0.f) return;
    float driftPitchDeg = combat_ai::AtgmSteerDriftDeg(crossMps * 0.6f, accel * 0.6f, distM, phase + 1.7f) * 0.45f;

    constexpr double kBamPerDeg = 4294967296.0 / 360.0;
    *outYaw   = int32_t(uint32_t(*outYaw)   + uint32_t(int32_t(driftYawDeg   * kBamPerDeg)));
    *outPitch = int32_t(uint32_t(*outPitch) + uint32_t(int32_t(driftPitchDeg * kBamPerDeg)));
    if (nowTick - g_atgmLogTick >= 100u) {
        g_atgmLogTick = nowTick;
        LogPrintf("[ATGM] drift tgt=%u dist=%.0fm xSpd=%.1f acc=%.2f d=(%+.2f,%+.2f)\n",
                  tgtId, distM, crossMps, accel, driftYawDeg, driftPitchDeg);
    }
}

// Hellfires climb and then dive on the roof. The stock steering closes a twentieth of the error a tick and moves a
// diving missile forward at full speed, so each one passed some 5 m over its tank and burst 14 m behind it.
static void DiveOnTarget(uint32_t missile, double dx, double dy, double dz, int32_t& yaw, int32_t& pitch) {
    const double flat = std::max(std::hypot(dx, dz), 1.), slope = dy / flat;
    if (flat > kDiveM * 256. || slope > -.2) return; // still climbing or level
    // The nose angle that gives this slope, and half of the way there each tick.
    const double nose = std::asin(std::max(slope, -.95)) * (4294967296. / 6.283185307179586);
    const double gain = 10. / std::clamp(mem<int32_t>(0x4810CCu), 1, 10);
    const auto toward = [&](int32_t now, int32_t want) {
        const double error = int32_t(uint32_t(want) - uint32_t(now));
        return int32_t(uint32_t(now) + uint32_t(int32_t(std::clamp(error * gain, -5e8, 5e8))));
    };
    pitch = toward(mem<int32_t>(missile + 0x50), int32_t(nose));
    yaw = toward(mem<int32_t>(missile + 0x4C), yaw);
}
static uint32_t MissileAt(int32_t x, int32_t y, int32_t z) {
    const int count = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        const uint32_t o = mem<uint32_t>(addr::g_ObjectSlots + 4u * i);
        if (!ValidPtr(reinterpret_cast<const void*>(o)) || mem<int32_t>(o + 0x38) != 6) continue;
        if (mem<int32_t>(o + 0x40) != x || mem<int32_t>(o + 0x44) != y || mem<int32_t>(o + 0x48) != z) continue;
        return mem<uint32_t>(o + 0x74) < uint32_t(kWeaponCount) ? o : 0;
    }
    return 0;
}
// A dispenser drops chaff together with the visible flares (stock object 11).
// Nearby chaff can obscure a crossing target on radar, but cannot decoy a heat seeker.
static bool InChaff(uint32_t target) {
    const int count = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!ValidPtr(reinterpret_cast<void*>(o)) || mem<int>(o + 0x38) != 11) continue;
        const auto delta = [&](int axis) { return (mem<int>(target + axis) - mem<int>(o + axis)) / 256.f; };
        if (std::hypot(delta(0x40), delta(0x44), delta(0x48)) < 180) return true;
    }
    return false;
}
// Anti-aircraft missiles burst on contact only, and the stock steering chased the place where the aircraft was (an SA-15
// even the place where it was at launch). They passed 0.5 to 60 m from a hovering helicopter and flew on. Now they lead it.
static bool SteerSam(uint32_t missile, int32_t* outYaw, int32_t* outPitch, int32_t* outDist) {
    const int weapon = mem<int32_t>(missile + 0x74);
    if (!combat_ai::SamHitPercent(weapon)) return false;
    const auto id = mem<uint32_t>(missile + 0x88);
    const auto target = id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
    if (!IsAircraft(target)) return false; // drawn off by a flare
    double at[3], to[3], dist = 0;
    for (int i = 0; i < 3; ++i) {
        at[i] = mem<int32_t>(missile + 0x40 + 4 * i);
        to[i] = mem<int32_t>(target + 0x40 + 4 * i);
        dist += (to[i] - at[i]) * (to[i] - at[i]);
    }
    dist = std::sqrt(dist);
    int penalty = 0;
    const auto td = mem<uint32_t>(target + 0x288);
    const bool blueAircraft = ValidPtr(reinterpret_cast<void*>(td)) && (mem<uint32_t>(td + 0x30) & 0xc000) == 0x8000;
    const bool redJet = ValidPtr(reinterpret_cast<void*>(td)) && (mem<uint32_t>(td + 0x30) & 0xc000) == 0x4000 &&
                        mem<int>(target + 0x38) == 14;
    if (blueAircraft || redJet) {
        // Use only the motion visible to the missile owner, even for a remote
        // aircraft. The same per-missile roll still decides the intercept.
        const double dx = to[0] - at[0], dz = to[2] - at[2];
        const double cross = dx * mem<int>(target + 0x60) - dz * mem<int>(target + 0x58);
        const float speed = float(std::abs(cross) / std::max(1., std::hypot(dx, dz)) / 256.);
        const float height = float(to[1] / 256.) - threat::ground({float(to[0] / 256.), float(to[2] / 256.)});
        const bool chaff = combat_ai::RadarSam(weapon) && InChaff(target);
        penalty = combat_ai::BreakPenalty(mem<int>(target + 0x38) == 14, height, speed, chaff);
    }
    // It averages 350 m/s or so. An aircraft in a dive levels off, so little of its descent counts.
    const double seconds = std::min(dist / std::max<double>(mem<int32_t>(missile + 0x70), 350 * 256), 8.);
    for (int i = 0; i < 3; ++i) to[i] += mem<int32_t>(target + 0x58 + 4 * i) * (i == 1 ? std::min(seconds, 1.) : seconds);
    if (!combat_ai::SamGoesHome(mem<uint32_t>(missile), weapon, penalty)) to[1] += 14 * 256; // passes over it
    reinterpret_cast<void(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t*, int32_t*, int32_t*)>(kAtgmSteerFn)(
        int32_t(to[0]), int32_t(to[1]), int32_t(to[2]), int32_t(at[0]), int32_t(at[1]), int32_t(at[2]), outYaw, outPitch, outDist);
    if (dist > kDiveM * 256.) return true;
    const double gain = 10. / std::clamp(mem<int32_t>(0x4810CCu), 1, 10);
    for (auto [out, now] : {std::pair{outYaw, mem<int32_t>(missile + 0x4C)}, std::pair{outPitch, mem<int32_t>(missile + 0x50)}}) {
        const double error = int32_t(uint32_t(*out) - uint32_t(now));
        *out = int32_t(uint32_t(now) + uint32_t(int32_t(std::clamp(error * gain, -5e8, 5e8))));
    }
    return true;
}

// The stock call passes the aim point first, then the missile.
static void __cdecl Hook_AtgmSteer(int32_t ax, int32_t ay, int32_t az,
                                   int32_t x, int32_t y, int32_t z,
                                   int32_t* outYaw, int32_t* outPitch, int32_t* outDist) {
    uint32_t missile = CombatAIActive() && outYaw && outPitch ? MissileAt(x, y, z) : 0;
    if (missile && SteerSam(missile, outYaw, outPitch, outDist)) return;
    if (missile) if (const float aside = combat_ai::StrayMissileM(mem<int32_t>(missile + 0x74), mem<uint32_t>(missile))) {
        const double dx = double(ax) - x, dz = double(az) - z, flat = std::max(std::hypot(dx, dz), 1.);
        if (flat < 1000 * 256.) { // not beside the tanks next to the one that launched it
            ax += int32_t(dz / flat * aside * 256);
            az -= int32_t(dx / flat * aside * 256);
        }
    }
    if (missile && !mem<int32_t>(kWeaponTableAddr + mem<uint32_t>(missile + 0x74) * kWeaponStride + 0x2C)) missile = 0; // the rest is for divers
    if (missile && mem<int32_t>(kWeaponTableAddr + mem<uint32_t>(missile + 0x74) * kWeaponStride + 0x28) == 4) {
        // A radar seeker follows its target. The stock one flew to where the tank stood at launch.
        const auto id = mem<uint32_t>(missile + 0x88);
        const auto target = id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
        if (target && mem<int32_t>(target + 0x38) == 1) {
            ax = mem<int32_t>(missile + 0x8C) = mem<int32_t>(target + 0x40);
            ay = mem<int32_t>(missile + 0x90) = mem<int32_t>(target + 0x44) + 0x186;
            az = mem<int32_t>(missile + 0x94) = mem<int32_t>(target + 0x48);
        }
    }
    AtgmSteer(ax, ay, az, x, y, z, outYaw, outPitch, outDist);
    if (missile) DiveOnTarget(missile, double(ax) - x, double(ay) - y, double(az) - z, *outYaw, *outPitch);
    else if (CombatAIActive() && outYaw && outPitch) gunship::beam(x, y, z, outYaw, outPitch);
}

// What a round, a missile, a laser or a look can touch is a box per object type (0x43F9xx). Jets had the one for infantry:
// 4 m wide and 0 to 3 m above the middle of the aircraft, so a shot through the fuselage of a Su-25 passed under it.
constexpr uint32_t kBoxCase = 0x43FDD0u, kBoxOfInfantry = 0x43FDD8u + 12;
extern "C" __attribute__((used)) void __cdecl JetBox(uint32_t jet) {
    constexpr int reach = 5 * 256; // wings and nose reach 7 m, but not the corners
    const auto* shape = shape::of(mem<int>(jet + 0x74));
    const int bottom = shape ? shape->hull.bottom : -512, top = std::max(shape ? shape->hull.top : 256, g_lookAtJet ? 0x1D4 + 64 : 0);
    mem<int>(0x67DA10) = mem<int>(jet + 0x40) - reach;
    mem<int>(0x67DA1C) = mem<int>(jet + 0x40) + reach;
    mem<int>(0x67DA14) = mem<int>(jet + 0x44) + bottom;
    mem<int>(0x67DA20) = mem<int>(jet + 0x44) + top;
    mem<int>(0x67DA18) = mem<int>(jet + 0x48) - reach;
    mem<int>(0x67DA24) = mem<int>(jet + 0x48) + reach;
}
// The jet is in EBP. The stock test of the line against the box goes on from there.
__attribute__((naked)) static void JetBoxCase() {
    asm volatile("pushl %%ebp\n\t"
                 "call _JetBox\n\t"
                 "addl $4, %%esp\n\t"
                 "movl $0x43FD09, %%eax\n\t"
                 "jmp *%%eax\n\t" ::: "memory");
}
static bool InstallJetBox() {
    if (mem<uint32_t>(kBoxCase) != 0x43FA4Du || mem<uint8_t>(kBoxOfInfantry) != 3 || mem<uint8_t>(kBoxOfInfantry + 1) != 3) return false;
    const uint8_t ground = 0; // the same box as before, by its other entry
    const auto jets = uint32_t(reinterpret_cast<uintptr_t>(&JetBoxCase));
    return WriteBytes(kBoxOfInfantry, &ground, 1) && WriteBytes(kBoxCase, &jets, 4);
}

constexpr uint32_t kPopSmokeFn     = 0x408DF0u;
constexpr uint32_t kApplyHitSmoke  = 0x409711u;

static SmokeState& FindSmokeState(uint32_t id, uint32_t nowTick) {
    int empty = -1, oldest = 0;
    for (int i = 0; i < 128; ++i) {
        if (g_smokeState[i].id == id) return g_smokeState[i];
        if (g_smokeState[i].id == 0 && empty < 0) empty = i;
        if (g_smokeState[i].lastSmokeTick < g_smokeState[oldest].lastSmokeTick) oldest = i;
    }
    SmokeState& slot = g_smokeState[empty >= 0 ? empty : oldest];
    slot = {};
    slot.id = id;
    slot.lastSmokeTick = nowTick;
    return slot;
}

static bool HasWeaponReach(const uint8_t* td, uint32_t dmg, const uint8_t* shooterTd, int32_t dist) {
    if (!ValidPtr(td) || !ValidPtr(shooterTd)) return false;
    const uint32_t targetFlags = *reinterpret_cast<const uint32_t*>(shooterTd + 0x30);
    const int32_t* wepIds = reinterpret_cast<const int32_t*>(td + 0x34);
    const int32_t* ammos  = reinterpret_cast<const int32_t*>(td + 0x4C);
    for (int i = 0; i < 6; ++i) {
        const int32_t wid = wepIds[i];
        if (wid < 0 || wid >= kWeaponCount || ammos[i] <= 0) continue;
        const uint32_t wRow = kWeaponTableAddr + static_cast<uint32_t>(wid) * kWeaponStride;
        const uint32_t mask = mem<uint32_t>(wRow + 32u);
        if ((mask & targetFlags) == 0) continue;
        const int32_t guidance = mem<int32_t>(wRow + 40u);
        if (guidance == 3 && (dmg & 4u) != 0) continue; // broken laser blocks guidance 3 (0x415BEE)
        const int32_t minR = mem<int32_t>(wRow + 4u);
        const int32_t maxR = mem<int32_t>(wRow + 8u);
        const int32_t effMax = (guidance == 0) ? (maxR + (maxR >> 2)) : maxR;
        if (dist > minR && dist < effMax) return true;
    }
    return false;
}

float CombatAILowVis() { return CurrentOpforLowVis(); }
bool CombatAIDark() { return CombatAIActive() && CurrentOpforLowVis() > .5f; }
// Chance per look that this crew sees a ground vehicle at this distance in the present light.
static float NightSight(const uint8_t* observer, double metres) { // a tank that has just fired
    const uint8_t* own = *reinterpret_cast<const uint8_t* const*>(observer + 0x288);
    combat_ai::NightSpotContext ctx{};
    ctx.lowVisFactor = CombatAIActive() ? CurrentOpforLowVis() : 0.f;
    ctx.observerIsOpfor = ValidPtr(own) && (*reinterpret_cast<const uint32_t*>(own + 0x30) & 0xc000u) == 0x4000u; // ours have thermal sights
    ctx.targetJustFired = true;
    ctx.thermalM = combat_ai::ThermalReachM(*reinterpret_cast<const int32_t*>(observer + 0x74));
    ctx.distM = float(metres);
    return combat_ai::OpforNightSpotChance(ctx);
}
extern "C" void __cdecl ApplyHitSmokeEntry(void* veh, int32_t mode, uint32_t projId, int32_t weapon, uint32_t flags) {
    using PopSmokeFn = void(__cdecl*)(void*, int32_t);
    using FindFn     = void*(__cdecl*)(uint32_t);
    using Dist3DFn   = int32_t(__cdecl*)(int32_t, int32_t, int32_t);

    auto* v = static_cast<uint8_t*>(veh);
    auto* td = ValidPtr(v) ? *reinterpret_cast<uint8_t**>(v + 0x288) : nullptr;
    if (!ValidPtr(td)) {
        reinterpret_cast<PopSmokeFn>(kPopSmokeFn)(veh, mode);
        return;
    }

    const int32_t now = mem<int32_t>(addr::g_GameTicks);
    const uint32_t id = *reinterpret_cast<const uint32_t*>(v + 0x00);
    const int32_t unit = *reinterpret_cast<const int32_t*>(v + 0x74);
    const uint32_t side = *reinterpret_cast<const uint32_t*>(td + 0x30) & 0xC000u;
    const uint32_t dmg = *reinterpret_cast<const uint32_t*>(td + 0xB4);
    const uint32_t banksBefore = *reinterpret_cast<const uint32_t*>(td + 0x13C);
    const int32_t driveMode = *reinterpret_cast<const int32_t*>(td + 0x14) & 127;
    const uint32_t targetId = *reinterpret_cast<const uint32_t*>(v + 0x88);

    int aliveCrew = 0;
    for (int i = 0; i < 4; ++i) {
        if (*reinterpret_cast<const int32_t*>(td + 0x20 + 4 * i) != -1) ++aliveCrew;
    }
    uint32_t totalAmmo = 0;
    for (int i = 0; i < 6; ++i) {
        const int32_t wid = *reinterpret_cast<const int32_t*>(td + 0x34 + 4 * i);
        const int32_t n = *reinterpret_cast<const int32_t*>(td + 0x4C + 4 * i);
        if (wid >= 0 && wid < kWeaponCount && n > 0) totalAmmo += static_cast<uint32_t>(n);
    }

    const range::Hit* curHit = range::currentHit();
    const bool hitMatches = curHit && curHit->vehicle == reinterpret_cast<uint32_t>(veh);
    uint32_t shooterId = static_cast<uint32_t>(RadioShooterOf(static_cast<int32_t>(projId)));
    if (!shooterId && hitMatches) shooterId = curHit->owner;
    const uint8_t* shooter = shooterId ? static_cast<const uint8_t*>(reinterpret_cast<FindFn>(addr::FindObjectById)(shooterId)) : nullptr;
    if (!ValidPtr(shooter) || *reinterpret_cast<const uint32_t*>(shooter + 0x00) != shooterId) shooter = nullptr;

    SmokeState& st = FindSmokeState(id, static_cast<uint32_t>(now));
    const bool dmgChanged = !st.hasDmg || dmg != st.lastDmg;
    st.lastDmg = dmg;
    st.hasDmg = true;

    smoke::Context c{};
    c.isPlayer = (id == mem<uint32_t>(addr::g_PlayerVehicleId));
    c.hasCommander = (*reinterpret_cast<const int32_t*>(td + 0x2C) != -1);
    c.abandoned = *(td + 0x30) == 0;
    c.banksLeft = ((banksBefore & 3u) != 3u) && smoke::hasLaunchers(unit);
    c.hasGunner = (*reinterpret_cast<const int32_t*>(td + 0x28) != -1);
    c.hasDriver = (*reinterpret_cast<const int32_t*>(td + 0x24) != -1);
    c.aliveCrew = aliveCrew;
    c.hasAmmo = (totalAmmo > 0);
    c.dmg = dmg;
    c.dmgChanged = dmgChanged;
    c.onFire = (damage::fireIntensity(veh) > 0.0f) || (hitMatches && curHit->detail.fire != damage::Fire::None);
    c.hasTarget = (targetId != 0);
    c.penetrated = hitMatches && (curHit->detail.penetrated || curHit->score > 100);
    c.splash = ((flags & 4u) != 0) || (hitMatches && curHit->splash);
    c.sinceLastSmokeTicks = st.hasSmoke ? (now - static_cast<int32_t>(st.lastSmokeTick)) : -1;
    c.roll = std::clamp(static_cast<int>(NightRandUnit() * 100.0f), 0, 99);

    bool losClear = false, canReach = true;
    c.pullingBack = (driveMode == 4);
    if (shooter) {
        const int32_t vx = *reinterpret_cast<const int32_t*>(v + 0x40);
        const int32_t vy = *reinterpret_cast<const int32_t*>(v + 0x44);
        const int32_t vz = *reinterpret_cast<const int32_t*>(v + 0x48);
        int32_t sx = *reinterpret_cast<const int32_t*>(shooter + 0x40);
        int32_t sy = *reinterpret_cast<const int32_t*>(shooter + 0x44);
        int32_t sz = *reinterpret_cast<const int32_t*>(shooter + 0x48);
        if (!c.pullingBack) {
            const int32_t gx = *reinterpret_cast<const int32_t*>(v + 0x8C) - vx;
            const int32_t gz = *reinterpret_cast<const int32_t*>(v + 0x94) - vz;
            const double sd = std::hypot(static_cast<double>(sx - vx), static_cast<double>(sz - vz));
            if (sd > 1.0 && (static_cast<double>(gx) * (sx - vx) + static_cast<double>(gz) * (sz - vz)) / sd < -120.0 * 256.0) {
                c.pullingBack = true;
            }
        }
        const int32_t shooterType = *reinterpret_cast<const int32_t*>(shooter + 0x38);
        losClear = CoverHasLineOfSight(v, shooter, static_cast<int32_t>(shooterId), shooterType);
        const uint32_t lastSpotted = *reinterpret_cast<const uint32_t*>(shooter + 0x148);
        const bool recentlySpotted = (lastSpotted != 0 && (now - static_cast<int32_t>(lastSpotted)) <= 3000);
        c.knowsShooter = (targetId == shooterId) || losClear || recentlySpotted;
        c.cantSeeShooter = !losClear && !recentlySpotted && (targetId != shooterId);
        // At night a clear line of sight is not enough: the crew has no idea what hit it.
        if (side == 0x4000u && targetId != shooterId &&
            NightSight(v, std::hypot(double(sx - vx), double(sz - vz)) / 256.) <= 0.f) {
            c.cantSeeShooter = true;
            c.knowsShooter = false;
        }
        const uint8_t* sTd = *reinterpret_cast<const uint8_t* const*>(shooter + 0x288);
        if (ValidPtr(sTd)) {
            const int32_t dist = reinterpret_cast<Dist3DFn>(kDist3D)(sx - vx, sy - vy, sz - vz);
            canReach = HasWeaponReach(td, dmg, sTd, dist);
            c.cantReachShooter = !canReach;
        }
    } else {
        c.unknownThreat = (shooterId == 0);
    }

    const smoke::Decision dec = smoke::decide(c);
    if (dec.pop) {
        reinterpret_cast<PopSmokeFn>(kPopSmokeFn)(veh, mode);
    }
    const uint32_t banksAfter = *reinterpret_cast<const uint32_t*>(td + 0x13C);
    if (banksAfter != banksBefore) {
        st.lastSmokeTick = static_cast<uint32_t>(now);
        st.hasSmoke = true;
    }
    LogPrintf("[SMOKE] tick=%d id=%u unit=%d side=0x%X pop=%d reason=%s banks=%u->%u dmg=0x%X chg=%d pen=%d fire=%d crew(d=%d,g=%d,c=%d) ammo=%u tgt=%u shooter=%u see=%d reach=%d roll=%d w=%d\n",
              now, id, unit, side, banksAfter != banksBefore ? 1 : 0, smoke::reasonName(dec.reason),
              banksBefore, banksAfter, dmg, c.dmgChanged ? 1 : 0, c.penetrated ? 1 : 0, c.onFire ? 1 : 0,
              c.hasDriver ? 1 : 0, c.hasGunner ? 1 : 0, c.hasCommander ? 1 : 0, totalAmmo,
              targetId, shooterId, losClear ? 1 : 0, canReach ? 1 : 0, c.roll, weapon);
}

// Called from ApplyHit (0x409711) replacing PopSmoke(veh, mode).
// Stack at entry (ApplyHit entry_esp - 0x38): +0x04 veh, +0x08 mode, +0x40 projId, +0x44 weapon,
// +0x58 flags.
__attribute__((naked)) static void Hook_ApplyHitPopSmoke() {
    asm volatile(
        "pushl 0x58(%%esp)\n\t"  // flags
        "pushl 0x48(%%esp)\n\t"  // weapon
        "pushl 0x48(%%esp)\n\t"  // projId
        "pushl 0x14(%%esp)\n\t"  // mode
        "pushl 0x14(%%esp)\n\t"  // veh
        "call _ApplyHitSmokeEntry\n\t"
        "addl $20, %%esp\n\t"
        "ret\n\t" ::: "memory"
    );
}

int CombatAIHeloWeapon(uint32_t helo, uint32_t targetId) {
    const uint32_t before = std::exchange(mem<uint32_t>(helo + 0x88), targetId);
    const int weapon = SelectBestWeaponImpl(reinterpret_cast<void*>(helo), true, true);
    mem<uint32_t>(helo + 0x88) = before;
    return weapon;
}
bool CombatAICanAnswer(uint32_t p, uint32_t shooter) {
    auto* v = reinterpret_cast<uint8_t*>(p);
    auto* s = reinterpret_cast<uint8_t*>(shooter);
    auto* td = *reinterpret_cast<uint8_t**>(v + 0x288);
    auto* sTd = *reinterpret_cast<uint8_t**>(s + 0x288);
    if (!ValidPtr(td) || !ValidPtr(sTd) || !sTd[0x30] || mem<int32_t>(uint32_t(reinterpret_cast<uintptr_t>(td)) + 0x28) == -1) return false;
    const double dx = mem<int32_t>(p + 0x40) - mem<int32_t>(shooter + 0x40), dz = mem<int32_t>(p + 0x48) - mem<int32_t>(shooter + 0x48);
    const double d = std::hypot(dx, dz);
    if (!HasWeaponReach(td, mem<uint32_t>(uint32_t(reinterpret_cast<uintptr_t>(td)) + 0xb4), sTd, int32_t(d))) return false;
    if (mem<uint32_t>(p + 0x88) == mem<uint32_t>(shooter)) return true;
    return CoverHasLineOfSight(v, s, mem<int32_t>(shooter), mem<int32_t>(shooter + 0x38)) && NightSight(v, d / 256.) > .12f;
}
// A bank of grenades bursts some 40 m out, where the turret points.
static void ScreenAhead(uint32_t p) {
    const double a = mem<uint32_t>(p + 0x78) * (6.283185307179586 / 4294967296.);
    AddCloud(float(mem<int32_t>(p + 0x40) / 256. - std::sin(a) * 40), float(mem<int32_t>(p + 0x48) / 256. - std::cos(a) * 40), 35, 1500);
}
void CombatAITrailSmoke(uint32_t p) {
    const double a = mem<uint32_t>(p + 0x4c) * (6.283185307179586 / 4294967296.);
    const int x = mem<int32_t>(p + 0x40) + int(std::sin(a) * 256 * 5), z = mem<int32_t>(p + 0x48) + int(std::cos(a) * 256 * 5), y = mem<int32_t>(p + 0x44) + 256;
    if (!reinterpret_cast<int32_t(__cdecl*)(void*, int32_t, int32_t, int32_t, int32_t)>(addr::SpawnSmokeEffect)(nullptr, x, y, z, 1)) return;
    AddCloud(x / 256.f, z / 256.f, 9, 600);
    for (int i = 0; i < 512; ++i) {
        const auto o = mem<uint32_t>(addr::g_ObjectSlots + 4u * unsigned(i));
        if (o && mem<int32_t>(o + 0x38) == 2 && mem<int32_t>(o + 0x74) == 1 && mem<int32_t>(o + 0x40) == x && mem<int32_t>(o + 0x48) == z &&
            mem<int32_t>(o + 0x138) == mem<int32_t>(addr::g_GameTicks)) { mem<int32_t>(o + 0x140) = 520; break; }
    }
}
void CombatAISmoke(uint32_t p) {
    const auto td = mem<uint32_t>(p + 0x288);
    const auto now = uint32_t(mem<int32_t>(addr::g_GameTicks));
    auto& st = FindSmokeState(mem<uint32_t>(p), now);
    if (!smoke::hasLaunchers(mem<int32_t>(p + 0x74)) || (mem<uint32_t>(td + 0x13c) & 3) == 3 || mem<int32_t>(td + 0x2c) == -1 ||
        (st.hasSmoke && now - st.lastSmokeTick < uint32_t(smoke::kCooldownTicks))) return;
    const auto banks = mem<uint32_t>(td + 0x13c);
    reinterpret_cast<void(__cdecl*)(void*, int32_t)>(kPopSmokeFn)(reinterpret_cast<void*>(p), 0);
    if (mem<uint32_t>(td + 0x13c) == banks) return;
    ScreenAhead(p);
    st.hasSmoke = true;
    st.lastSmokeTick = now;
    LogPrintf("[SMOKE] tick=%u id=%u unit=%d pop=1 reason=near_miss\n", now, mem<uint32_t>(p), mem<int32_t>(p + 0x74));
}
bool CombatAISees(uint32_t observer, uint32_t target) {
    return Hook_CanSpotTarget(reinterpret_cast<void*>(target), reinterpret_cast<void*>(observer), 0) != 0;
}
bool CombatAIGuided(int weapon) {
    return weapon >= 0 && weapon < kWeaponCount && mem<int32_t>(kWeaponTableAddr + unsigned(weapon) * kWeaponStride + 40) != 0;
}
float CombatAIWeaponReach(int weapon) {
    return weapon < 0 || weapon >= kWeaponCount ? 0.f : mem<int32_t>(kWeaponTableAddr + unsigned(weapon) * kWeaponStride + 8) / 256.f;
}

void CombatAIInstallHooks() {
    SeedAim();
    int updates=0;
    for (uint32_t site : {0x42c115u,0x4516bfu})
        updates+=InstallCallVerified(site,0x416b50,reinterpret_cast<void*>(&UpdateGunner));
    LogPrintf("[COMBAT-AI] Vehicle updates %d/2\n",updates);
    int selOk = InstallCallVerified(kHeloAcquireSelectSite, kSelectBestWeapon,
                                    reinterpret_cast<void*>(&Hook_SelectBestWeaponHeloAcquire)) ? 1 : 0;
    for (uint32_t site : kSelectWeaponSites) {
        selOk += InstallCallVerified(site, kSelectBestWeapon, reinterpret_cast<void*>(&Hook_SelectBestWeapon)) ? 1 : 0;
    }
    bool heloOk = InstallCallVerified(kHeloRetreatSite, kHeloFindRetreat,
                                      reinterpret_cast<void*>(&Hook_HeloPostShotRetreat));
    int spotOk = 0;
    for (uint32_t site : kCanSpotSites) {
        spotOk += InstallCallVerified(site, kCanSpotTarget, reinterpret_cast<void*>(&Hook_CanSpotTarget)) ? 1 : 0;
    }
    const bool reportOk = InstallCallVerified(kReportSite, kPostMessage, reinterpret_cast<void*>(&Hook_PostSighting));
    LogPrintf("[COMBAT-AI] Map report range: %s\n", reportOk ? "OK" : "SKIP");
    int atgmOk = 0;
    atgmOk += InstallCallVerified(kAtgmWireSite,  kAtgmSteerFn, reinterpret_cast<void*>(&Hook_AtgmSteer)) ? 1 : 0;
    atgmOk += InstallCallVerified(kAtgmLaserSite, kAtgmSteerFn, reinterpret_cast<void*>(&Hook_AtgmSteer)) ? 1 : 0;
    atgmOk += InstallCallVerified(kFlareSite, kFindFlare, reinterpret_cast<void*>(&Hook_FindFlare)) ? 1 : 0;
    atgmOk += InstallCallVerified(kSamSite, kAtgmSteerFn, reinterpret_cast<void*>(&Hook_AtgmSteer)) ? 1 : 0;
    bool smokeOk = InstallCallVerified(kApplyHitSmoke, kPopSmokeFn, reinterpret_cast<void*>(&Hook_ApplyHitPopSmoke));
    LogPrintf("[COMBAT-AI] Jet hit box: %s\n", InstallJetBox() ? "OK" : "SKIP");
    CombatAIApplyTables();
    // Armor-deflection feedback moved to hit_feedback.cpp; AI FireWeapon night dispersion is chained
    // through gunnery.cpp's Hook_AiFireWeapon (which owns all 6 AI FireWeapon call sites).
    LogPrintf("[COMBAT-AI] Hooks installed: SelectBestWeapon=%d/5, HeloBurst=%s, NightOptics(spot=%d/3, fire=chained), MissileSteer=%d/4, Smoke=%s\n",
              selOk, heloOk ? "OK" : "SKIP", spotOk, atgmOk, smokeOk ? "OK" : "SKIP");
}

} // namespace m1
