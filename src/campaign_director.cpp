#include "relief.h"
#include "campaign_director.h"
#include <random>
#include "helicopter.h"
#include "installations.h"
#include "trench_line.h"
#include "dynamic_campaign.h"
#include "landmarks.h"
#include "foliage_3d.h"
#include "world_dynamic.h"
#include "net_lan.h"
#include "campaign_hud.h"
#include "campaign_coop.h"
#include "theater_state.h"
#include "vfs_mod.h"
#include "patch.h"
#include "resupply.h"
#include "campaign_worker.h"
#include "common.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace m1 {

void SyncRequisitionSummaryLocked();

namespace {

// ==================== Verified M1TP2.exe v1.2 Engine Addresses ====================
constexpr uintptr_t kVaCallAddTown         = 0x40C5EBu; // e8 f0 95 03 00 -> call 0x445be0
constexpr uintptr_t kVaCallPostObjectsLoad = 0x40C612u; // e8 c9 98 03 00 -> call 0x445ee0
constexpr uintptr_t kVaAddTown             = 0x445BE0u; // void __cdecl AddTown(int x256, int z256, int type)
constexpr uintptr_t kVaPostObjectsLoad     = 0x445EE0u; // void __cdecl PostObjectsLoad()
constexpr uintptr_t kVaAddRoad             = 0x444F40u; // void __cdecl AddRoad(int type, int x1, int z1, int x2, int z2)
constexpr uintptr_t kVaSpawnBuilding       = 0x441E10u; // void __cdecl SpawnBuilding(int bldgId, int x256, int z256, int hdgBam)
constexpr uintptr_t kVaGetTerrainType      = 0x4417E0u; // int  __cdecl GetTerrainTypeAtXZ(int x256, int z256)

constexpr uintptr_t kVaBoxMinX             = 0x4B0134u;
constexpr uintptr_t kVaBoxMaxX             = 0x4B0138u;
constexpr uintptr_t kVaBoxMinZ             = 0x4B013Cu;
constexpr uintptr_t kVaBoxMaxZ             = 0x4B0140u;
constexpr uintptr_t kVaTownCount           = addr::g_TownCount;
constexpr uintptr_t kVaDecalPoolUsed       = 0x4B0DE8u; // cap 4000 (0xFA0)
constexpr uintptr_t kVaBuildingCount       = addr::g_BuildingCount; // cap 3000 (0xBB8)
constexpr uintptr_t kVaTownList            = addr::g_TownList; // stride 12: { int type, int x256, int z256 }

// Verified BuildingTable[68] IDs (0x4E99F8, stride 32 / 0x46CCB8, stride 60)
constexpr int kBldgHall   =  0; // hall_1.3dz  (town hall / civic landmark)
constexpr int kBldgBarn1  =  1; // barn_1.3dz
constexpr int kBldgBarn2  =  2; // barn_2.3dz
constexpr int kBldgBarn3  =  3; // barn_3.3dz
constexpr int kBldgBarn4  =  4; // barn_4.3dz
constexpr int kBldgBarn5  =  5; // barn_5.3dz
constexpr int kBldgHouse1 =  6; // house_1.3dz
constexpr int kBldgHouse2 =  7; // house_2.3dz
constexpr int kBldgHouse3 =  8; // house_3.3dz
constexpr int kBldgStuco1 =  9; // stuco_1.3dz
constexpr int kBldgStuco2 = 10; // stuco_2.3dz
constexpr int kBldgStuco3 = 11; // stuco_3.3dz
constexpr int kBldgStone1 = 12; // stone_1.3dz
constexpr int kBldgApts   = 13; // apts_1.3dz  (multi-story apartment block)
constexpr int kBldgShous1 = 14; // shous_1.3dz
constexpr int kBldgShed1  = 15; // shed_1.3dz
constexpr int kBldgWare   = 19; // ware_1.3dz  (21.6 x 18.0 x 4.0m)
constexpr int kBldgGarage = 20; // garag_1.3dz (10.4 x 6.4 x 3.6m)
constexpr int kBldgOff1   = 21; // off_1.3dz
constexpr int kBldgOff2   = 22; // off_2.3dz   (19.4 x 7.2 x 7.9m)
constexpr int kBldgOff3   = 23; // off_3.3dz
constexpr int kBldgSilo   = 24; // silo_1.3dz  (5.5 x 9.4 x 4.6m)
constexpr int kBldgTower  = 25; // tower_1.3dz (13.7 x 10.7 x 12.2m)
constexpr int kBldgTent   = 27; // tent_1.3dz  (6.2 x 6.3 x 4.0m)
constexpr int kBldgMehos3 = 29; // mehos_3.3dz
constexpr int kBldgMehos4 = 30; // mehos_4.3dz
constexpr int kBldgMehos1 = 32; // mehos_1.3dz
constexpr int kBldgMehos2 = 33; // mehos_2.3dz
constexpr int kBldgEmp1   = 42; // emp_1.3dz   (10.6 x 1.8 x 4.2m heavy berm / revetment)
constexpr int kBldgEmp2   = 43; // emp_2.3dz   (6.1 x 1.0 x 2.4m sandbag / AAA pit)
constexpr int kBldgRadio  = 51; // radio_1.3dz (tall radio tower)
constexpr int kBldgMicro  = 53; // micro_1.3dz (tall microwave / radar tower)
constexpr int kBldgTree1  = 54; // tree_1.3dz
constexpr int kBldgTree2  = 55; // tree_2.3dz
constexpr int kBldgTree3  = 56; // tree_3.3dz
constexpr int kBldgTree4  = 57; // tree_4.3dz
constexpr int kBldgTree5  = 58; // tree_5.3dz
constexpr int kBldgClust  = 59; // clust_1.3dz
constexpr int kBldgBush1  = 61; // bush_1.3dz
constexpr int kBldgBush2  = 62; // bush_2.3dz
constexpr int kBldgPalm1  = 63; // palm_1.3dz
constexpr int kBldgPalm2  = 64; // palm_2.3dz
constexpr int kBldgCyprs  = 66; // cyprs_1.3dz

using AddTownFn         = void(__cdecl*)(int, int, int);
using PostObjectsLoadFn = void(__cdecl*)();
using AddRoadFn         = void(__cdecl*)(int, int, int, int, int);
using SpawnBuildingFn   = void(__cdecl*)(int, int, int, int);
using GetTerrainTypeFn  = int(__cdecl*)(int, int);
using RenderOpsOrdersFn = void*(__cdecl*)(const char*);
using TrackedAllocFn    = void*(__cdecl*)(size_t);
using CrtFreeFn         = void(__cdecl*)(void*);

constexpr uintptr_t kVaOpsOrdersTextPtr = 0x496768u;

struct DynamicSiteReq {
    bool valid = false;
    int  type = 0;      // 6=SAM Site, 7=FOB/Missile Depot, 8=Industrial Hub, 10=Defensive Hull-Down Line
    int  x256 = 0;      // world coordinate in 256 = 1m units
    int  z256 = 0;
    float facingRad = 0.0f;
};

struct ParsedBattle {
    bool valid = false;
    std::string raw;
    std::vector<std::string> lines;
    std::string world;
    int bx = 0, bz = 0, a3 = 0, tm = 0, wx = 0, vis = 0;
    bool hasBlueObj = false;
    bool isBlueDefense = false;
    bool redBreakthrough = false;
    bool hasBlueArty = false;
    bool hasBlueHeli = false;
    bool hasBlueRockets = false;
    bool hasBlueMortars = false;
    bool hasBlueFixedWing = false;
    bool hasBlueUav = false;
    bool hasRedArty = false;
    int firstRedAirPid = 0;
    int blueObjX = 0, blueObjZ = 0;
    int blueX = 0, blueZ = 0, blueHdg = 0;
    bool hasBlue = false;
    uint32_t usedBlueSlots = 0;
    uint32_t usedBlueSupSlots = 0;
    uint32_t usedRedSupSlots = 0;
    int redX = 0, redZ = 0;
    int redCount = 0;
};

struct TownSite {
    int type = 0;
    int gx = 0; // 100m battle.txt units
    int gz = 0;
};

CRITICAL_SECTION g_dirLock;
struct BermAxis { bool valid = false, defending = false; int blueX = 0, blueZ = 0; float dirX = 0, dirZ = 0; } g_bermAxis;
bool g_dirLockInit = false;
bool g_battleDirty = true;
bool g_hooksInstalled = false;
bool g_theaterLoaded = false;
int  g_seqCounter = 0;
std::string g_cachedRedirect;
std::string g_lanOrders; // also marks a validated, frozen multiplayer battle
std::string g_gameRootCached;

TheaterStateStore g_theaterStore{};
ParsedBattle      g_parsed{};
DirectorBoardState g_board{};
DirectorOpOffer   g_activeOffer{};
dynamic::BattleManifest g_groundManifest{};
int               g_playerPlatoonSlot = -1;
EnemyFlight       g_activeFlight{};
AirLosses         g_airLosses{};
int               g_seenAircraft = 0;
bool              g_hasActiveOffer = false;
bool              g_activeDefenseBoard = false;
DirectorOpInfo    g_activeOp{};
DynamicSiteReq    g_pendingSite{};

// Live 3D HVT tracking state
uint64_t          g_hvtUnitMask = 0;
DirectorHvtStatus g_hvtStatus{};
uint32_t          g_lastHvtTickMs = 0;
bool              g_loggedHvtAudit = false;

void EnsureLock() {
    if (!g_dirLockInit) {
        InitializeCriticalSection(&g_dirLock);
        g_dirLockInit = true;
    }
}

static const std::string& GetGameRoot() {
    if (g_gameRootCached.empty()) {
        char exePath[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, exePath, MAX_PATH);
        g_gameRootCached = exePath;
        size_t slash = g_gameRootCached.find_last_of("\\/");
        if (slash != std::string::npos) g_gameRootCached.resize(slash);
    }
    return g_gameRootCached;
}

// Battles run with the working folder set to Game\, so always use the game folder's full path.
static std::string TheaterFile() { return GetGameRoot() + "\\" + TheaterStateStore::kFileName; }

static void EnsureTheaterLoadedLocked() {
    if (!g_theaterLoaded) {
        g_theaterLoaded = true;
        g_theaterStore.Load(TheaterFile().c_str());
    }
}

static int32_t DegToBam(float deg) {
    float norm = std::fmod(deg, 360.0f);
    if (norm < 0.0f) norm += 360.0f;
    return static_cast<int32_t>(static_cast<uint32_t>(norm * (4294967296.0 / 360.0)));
}

static bool InActiveBattleBox(int x256, int z256) {
    int minX = *reinterpret_cast<const int*>(kVaBoxMinX);
    int maxX = *reinterpret_cast<const int*>(kVaBoxMaxX);
    int minZ = *reinterpret_cast<const int*>(kVaBoxMinZ);
    int maxZ = *reinterpret_cast<const int*>(kVaBoxMaxZ);
    return (x256 >= minX && x256 <= maxX && z256 >= minZ && z256 <= maxZ);
}

static void RegisterMapTownIcon(int x256, int z256, int stockIconType) {
    int* countPtr = reinterpret_cast<int*>(kVaTownCount);
    int cur = *countPtr;
    if (cur < 0 || cur >= 30) return;
    int idx = cur;
    *countPtr = cur + 1;
    int* entry = reinterpret_cast<int*>(kVaTownList + static_cast<uintptr_t>(idx) * 12u);
    entry[0] = std::clamp(stockIconType, 1, 5);
    entry[1] = x256;
    entry[2] = z256;
}

static void SpawnBldgM(int bldgId, int cx256, int cz256, float dxM, float dzM, float deg = 0.0f) {
    auto fn = reinterpret_cast<SpawnBuildingFn>(kVaSpawnBuilding);
    int x = cx256 + static_cast<int>(std::lround(dxM * 256.0f));
    int z = cz256 + static_cast<int>(std::lround(dzM * 256.0f));
    fn(bldgId, x, z, DegToBam(deg));
}

static void SpawnRoadM(int roadType, int cx256, int cz256, float x1M, float z1M, float x2M, float z2M) {
    auto fn = reinterpret_cast<AddRoadFn>(kVaAddRoad);
    int x1 = cx256 + static_cast<int>(std::lround(x1M * 256.0f));
    int z1 = cz256 + static_cast<int>(std::lround(z1M * 256.0f));
    int x2 = cx256 + static_cast<int>(std::lround(x2M * 256.0f));
    int z2 = cz256 + static_cast<int>(std::lround(z2M * 256.0f));
    fn(roadType, x1, z1, x2, z2);
}

static void BuildCustomTown(int x256, int z256, int type, float facingRad = 0.0f) {
    if (!InActiveBattleBox(x256, z256)) return;

    if (type == 6) {
        // Fortified SA-3 SAM Compound: open-front star pads matching Platoon 70 (Formation 8: center + +-100m N/S/E/W)
        // Berms sit ~22m behind/flanking each launcher so ground tanks keep clean direct-fire LOS to spot & destroy SA-3s!
        RegisterMapTownIcon(x256, z256, 3);
        SpawnRoadM(2, x256, z256,    0.0f, -100.0f,    0.0f,  100.0f);
        SpawnRoadM(2, x256, z256, -100.0f,    0.0f,  100.0f,    0.0f);
        // Backstop revetments offset behind (north/outer flanks of) the 5 SA-3 pads
        SpawnBldgM(kBldgEmp1,  x256, z256,    0.0f, -124.0f,   0.0f);
        SpawnBldgM(kBldgEmp1,  x256, z256,  124.0f,  -18.0f,  90.0f);
        SpawnBldgM(kBldgEmp1,  x256, z256, -124.0f,  -18.0f, 270.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256,   26.0f,  100.0f,  90.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256,  -26.0f,  100.0f, 270.0f);
        // Command/radar support buildings tucked cleanly in the NW/NE quadrants (clear of center & P15 radar pads)
        SpawnBldgM(kBldgMicro, x256, z256,  -46.0f,  -44.0f,   0.0f);
        SpawnBldgM(kBldgRadio, x256, z256,   46.0f,  -44.0f,   0.0f);
        SpawnBldgM(kBldgTent,  x256, z256,  -52.0f,  -24.0f,  15.0f);
        SpawnBldgM(kBldgTent,  x256, z256,   52.0f,  -24.0f, -15.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256,  -68.0f,   68.0f,  45.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256,   68.0f,   68.0f, 315.0f);
        LogPrintf("[WORLD] Built TOWN 6 (Fortified SAM Site) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 7) {
        RegisterMapTownIcon(x256, z256, 3);
        SpawnRoadM(1, x256, z256, -110.0f, 0.0f, 110.0f, 0.0f);
        SpawnRoadM(2, x256, z256, 0.0f, -85.0f, 0.0f, 85.0f);
        SpawnBldgM(kBldgWare,   x256, z256, -42.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgWare,   x256, z256,  42.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgGarage, x256, z256, -46.0f,  30.0f, 90.0f);
        SpawnBldgM(kBldgSilo,   x256, z256,  34.0f,  26.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256,  46.0f,  26.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256,  58.0f,  26.0f, 0.0f);
        SpawnBldgM(kBldgTent,   x256, z256, -24.0f,  34.0f, 0.0f);
        SpawnBldgM(kBldgTent,   x256, z256, -12.0f,  34.0f, 0.0f);
        SpawnBldgM(kBldgTent,   x256, z256, -24.0f,  48.0f, 0.0f);
        SpawnBldgM(kBldgTent,   x256, z256, -12.0f,  48.0f, 0.0f);
        SpawnBldgM(kBldgTower,  x256, z256,  14.0f, -48.0f, 0.0f);
        SpawnBldgM(kBldgRadio,  x256, z256,  28.0f, -52.0f, 0.0f);
        SpawnBldgM(kBldgEmp1,   x256, z256, -78.0f, -64.0f, 45.0f);
        SpawnBldgM(kBldgEmp1,   x256, z256,  78.0f, -64.0f, 315.0f);
        SpawnBldgM(kBldgEmp1,   x256, z256, -78.0f,  64.0f, 135.0f);
        SpawnBldgM(kBldgEmp1,   x256, z256,  78.0f,  64.0f, 225.0f);
        LogPrintf("[WORLD] Built TOWN 7 (FOB / Missile Depot) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 8) {
        RegisterMapTownIcon(x256, z256, 2);
        const auto* site = installations::place(installations::Kind::Refinery, x256 / 256.f, z256 / 256.f);
        if (!site) return;
        // Offices and workshops fill the quarter by the flare stack.
        const auto road = [&](float a, float b, float c, float d) {
            const auto p = site->world(a, b), q = site->world(c, d);
            SpawnRoadM(1, 0, 0, p.x, p.z, q.x, q.z);
        };
        const auto bldg = [&](int id, float a, float b, float deg) {
            const auto p = site->world(a, b);
            SpawnBldgM(id, 0, 0, p.x, p.z, deg + site->turn * 90.f);
        };
        road(-130, 0, 130, 0);
        road(0, -100, 0, 100);
        bldg(kBldgMehos1, 34, 34, 0);
        bldg(kBldgMehos3, 66, 30, 0);
        bldg(kBldgMehos2, 32, 62, 90);
        bldg(kBldgMehos4, 66, 58, 0);
        bldg(kBldgRadio,  54, 82, 0);
        LogPrintf("[WORLD] Built TOWN 8 (Industrial Complex) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 9) {
        RegisterMapTownIcon(x256, z256, 5);
        SpawnRoadM(1, x256, z256, -120.0f, 0.0f, 120.0f, 0.0f);
        SpawnRoadM(2, x256, z256, 0.0f, -100.0f, 0.0f, 100.0f);
        SpawnBldgM(kBldgMehos1, x256, z256, -24.0f, -20.0f, 0.0f);
        SpawnBldgM(kBldgMehos2, x256, z256, -42.0f, -24.0f, 90.0f);
        SpawnBldgM(kBldgMehos3, x256, z256, -28.0f, -46.0f, 0.0f);
        SpawnBldgM(kBldgMehos4, x256, z256,  24.0f, -22.0f, 90.0f);
        SpawnBldgM(kBldgMehos1, x256, z256,  42.0f, -20.0f, 0.0f);
        SpawnBldgM(kBldgMehos2, x256, z256, -26.0f,  26.0f, 0.0f);
        SpawnBldgM(kBldgMehos4, x256, z256,  26.0f,  28.0f, 90.0f);
        SpawnBldgM(kBldgTower,  x256, z256, -16.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgPalm1,  x256, z256, -14.0f, -14.0f, 0.0f);
        SpawnBldgM(kBldgPalm2,  x256, z256,  15.0f, -15.0f, 0.0f);
        SpawnBldgM(kBldgPalm1,  x256, z256,  34.0f, -32.0f, 0.0f);
        SpawnBldgM(kBldgPalm2,  x256, z256, -38.0f,  16.0f, 0.0f);
        SpawnBldgM(kBldgPalm1,  x256, z256,  18.0f,  16.0f, 0.0f);
        SpawnBldgM(kBldgPalm2,  x256, z256, -50.0f, -12.0f, 0.0f);
        SpawnBldgM(kBldgEmp1,   x256, z256, -14.0f,  14.0f, 0.0f);
        SpawnBldgM(kBldgEmp2,   x256, z256,  14.0f,  14.0f, 0.0f);
        LogPrintf("[WORLD] Built TOWN 9 (Desert Oasis / Checkpoint) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 10) {
        float fx = std::cos(facingRad), fz = std::sin(facingRad);
        float rx = -fz, rz = fx;
        float deg = facingRad * 57.29578f;
        for (int i = -2; i <= 2; ++i) {
            float lat = i * 32.0f;
            float fwd = 42.0f + (std::abs(i) == 2 ? -8.0f : 0.0f);
            SpawnBldgM(kBldgEmp1, x256, z256, fx * fwd + rx * lat, fz * fwd + rz * lat, deg);
        }
        SpawnBldgM(kBldgEmp2,  x256, z256, rx * -88.0f + fx * 22.0f, rz * -88.0f + fz * 22.0f, deg);
        SpawnBldgM(kBldgEmp2,  x256, z256, rx *  88.0f + fx * 22.0f, rz *  88.0f + fz * 22.0f, deg);
        SpawnBldgM(kBldgTent,  x256, z256, -fx * 35.0f - rx * 18.0f, -fz * 35.0f - rz * 18.0f, deg);
        SpawnBldgM(kBldgRadio, x256, z256, -fx * 42.0f + rx * 18.0f, -fz * 42.0f + rz * 18.0f, 0.0f);
        LogPrintf("[WORLD] Built TOWN 10 (Defensive Hull-Down Line) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    }
}

static uint32_t TownRngNext(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static bool IsCurrentWorldDesert() {
    const char* w = g_activeOp.world[0] ? g_activeOp.world
                  : (g_board.world[0] ? g_board.world
                  : (!g_parsed.world.empty() ? g_parsed.world.c_str() : ""));
    if (!w || !w[0]) return false;
    return (_strnicmp(w, "iraq", 4) == 0 || _strnicmp(w, "egypt", 5) == 0 ||
            _strnicmp(w, "lybia", 5) == 0 || _strnicmp(w, "ntc", 3) == 0);
}

static void BuildExpandedTown(int x256, int z256, int type) {
    if (!InActiveBattleBox(x256, z256)) return;
    RegisterMapTownIcon(x256, z256, type);

    // The loaded map decides. The campaign's world name is empty in training and on the range.
    const WorldTheater theater = WorldDynamicGetTheater();
    const bool desert = theater == WorldTheater::Auto ? IsCurrentWorldDesert()
                                                      : theater == WorldTheater::GulfOil || theater == WorldTheater::NorthAfrica;
    uint32_t rng = static_cast<uint32_t>(x256 * 2654435761u) ^
                   static_cast<uint32_t>(z256 * 2246822519u) ^
                   static_cast<uint32_t>(type * 3266489917u);
    if (rng == 0) rng = 0x13579BDFu;

    // 90-degree cardinal rotation per town so every settlement has a distinct orientation
    const int rotIdx = static_cast<int>(TownRngNext(rng) & 3u);
    const float rotDeg = rotIdx * 90.0f;
    static constexpr float kCos90[4] = { 1.0f,  0.0f, -1.0f,  0.0f };
    static constexpr float kSin90[4] = { 0.0f,  1.0f,  0.0f, -1.0f };
    const float cR = kCos90[rotIdx];
    const float sR = kSin90[rotIdx];

    auto getTerr = reinterpret_cast<GetTerrainTypeFn>(kVaGetTerrainType);
    auto toWorldX = [&](float lx, float lz) -> int {
        return x256 + static_cast<int>(std::lround((lx * cR - lz * sR) * 256.0f));
    };
    auto toWorldZ = [&](float lx, float lz) -> int {
        return z256 + static_cast<int>(std::lround((lx * sR + lz * cR) * 256.0f));
    };

    int roadsSpawned = 0;
    int bldgsSpawned = 0;

    auto tryRoad = [&](int roadType, float x1, float z1, float x2, float z2) {
        if (*reinterpret_cast<const int*>(kVaDecalPoolUsed) >= 3400) return;
        // The stock routine bends any road over 250 m at random. Short legs keep the streets straight.
        const int legs = std::max(1, static_cast<int>(std::ceil(std::hypot(x2 - x1, z2 - z1) / 215.0f)));
        for (int i = 0; i < legs; ++i) {
            const float a = float(i) / legs, b = float(i + 1) / legs;
            int wx1 = toWorldX(x1 + (x2 - x1) * a, z1 + (z2 - z1) * a), wz1 = toWorldZ(x1 + (x2 - x1) * a, z1 + (z2 - z1) * a);
            int wx2 = toWorldX(x1 + (x2 - x1) * b, z1 + (z2 - z1) * b), wz2 = toWorldZ(x1 + (x2 - x1) * b, z1 + (z2 - z1) * b);
            if (getTerr(wx1, wz1) == 7 && getTerr(wx2, wz2) == 7) continue;
            reinterpret_cast<AddRoadFn>(kVaAddRoad)(roadType, wx1, wz1, wx2, wz2);
        }
        ++roadsSpawned;
    };

    auto tryBldg = [&](int bldgId, float lx, float lz, float localDeg) {
        if (*reinterpret_cast<const int*>(kVaBuildingCount) >= 2750) return;
        int wx = toWorldX(lx, lz);
        int wz = toWorldZ(lx, lz);
        if (!InActiveBattleBox(wx, wz)) return;
        int t = getTerr(wx, wz);
        // Never drop buildings into lakes/rivers (7), dense forest (6/14), or on top of roads (11/12)
        if (t == 6 || t == 7 || t == 11 || t == 12 || t == 14) return;
        reinterpret_cast<SpawnBuildingFn>(kVaSpawnBuilding)(bldgId, wx, wz, DegToBam(localDeg + rotDeg));
        ++bldgsSpawned;
    };

    auto pickHouse = [&]() -> int {
        if (desert) {
            static constexpr int kDesH[] = { kBldgMehos1, kBldgMehos2, kBldgMehos3, kBldgMehos4 };
            return kDesH[TownRngNext(rng) % 4];
        }
        static constexpr int kEurH[] = {
            kBldgHouse1, kBldgHouse2, kBldgHouse3,
            kBldgStuco1, kBldgStuco2, kBldgStuco3,
            kBldgStone1, kBldgShous1
        };
        return kEurH[TownRngNext(rng) % 8];
    };
    auto pickUrban = [&]() -> int {
        if (desert) {
            static constexpr int kDesU[] = { kBldgOff1, kBldgOff2, kBldgOff3, kBldgApts, kBldgMehos1, kBldgMehos2 };
            return kDesU[TownRngNext(rng) % 6];
        }
        static constexpr int kEurU[] = { kBldgApts, kBldgOff1, kBldgOff2, kBldgOff3, kBldgStuco2, kBldgStone1 };
        return kEurU[TownRngNext(rng) % 6];
    };
    auto pickFarm = [&]() -> int {
        if (desert) {
            static constexpr int kDesF[] = { kBldgShed1, kBldgGarage, kBldgWare, kBldgMehos3, kBldgMehos4 };
            return kDesF[TownRngNext(rng) % 5];
        }
        static constexpr int kEurF[] = { kBldgBarn1, kBldgBarn2, kBldgBarn3, kBldgBarn4, kBldgBarn5, kBldgShed1, kBldgGarage };
        return kEurF[TownRngNext(rng) % 7];
    };
    auto pickTree = [&]() -> int {
        if (desert) {
            static constexpr int kDesT[] = { kBldgPalm1, kBldgPalm2, kBldgPalm1 };
            return kDesT[TownRngNext(rng) % 3];
        }
        // NOTE: Do NOT include kBldgTree5 (58, tree_5.3dz): stock 1998 3dz.cat ships tree_5.3dz
        // corrupted (shifted +1 byte so numMats=256), overflowing 0x44E660's 5-matrix stack context!
        static constexpr int kEurT[] = { kBldgTree1, kBldgTree2, kBldgTree3, kBldgTree4, kBldgClust, kBldgBush1, kBldgBush2 };
        return kEurT[TownRngNext(rng) % 7];
    };
    auto jitter = [&](float rangeM) -> float {
        int r = static_cast<int>(TownRngNext(rng) % 101u) - 50;
        return (r / 50.0f) * rangeM;
    };

    if (type == 1) {
        // ---- TOWN 1: Major Town / City (~520m across, 3x3 paved boulevard grid, ~70-85 bldgs) ----
        // Spawn street grid FIRST so GetTerrainTypeAtXZ keeps all buildings cleanly off the roads!
        tryRoad(1, -255.0f,    0.0f,  255.0f,    0.0f); // Main E-W avenue
        tryRoad(1,    0.0f, -255.0f,    0.0f,  255.0f); // Main N-S avenue
        tryRoad(1, -210.0f, -120.0f,  210.0f, -120.0f); // North boulevard
        tryRoad(1, -210.0f,  120.0f,  210.0f,  120.0f); // South boulevard
        tryRoad(1, -120.0f, -210.0f, -120.0f,  210.0f); // West boulevard
        tryRoad(1,  120.0f, -210.0f,  120.0f,  210.0f); // East boulevard

        // Central Civic Plaza (buildings recessed >=26m from 0,0 crossroads for wide tank lanes)
        tryBldg(desert ? kBldgOff2 : kBldgHall,  -30.0f, -30.0f,   0.0f);
        tryBldg(kBldgTower,                       32.0f, -32.0f,  90.0f);
        tryBldg(kBldgApts,                       -32.0f,  32.0f, 180.0f);
        tryBldg(kBldgOff1,                        32.0f,  32.0f, 270.0f);

        // 4 Inner Urban Blocks (center at +-60m, +-60m; ~36m spacing along inner avenues)
        static constexpr float kQuad[4][2] = { {-1,-1}, {1,-1}, {-1,1}, {1,1} };
        for (int q = 0; q < 4; ++q) {
            float sx = kQuad[q][0], sz = kQuad[q][1];
            // Houses front all four streets of the block, with gaps a tank can drive through
            for (int k = 0; k < 3; ++k) {
                const float d = 48.0f + k * 23.0f;
                tryBldg(k ? pickHouse() : pickUrban(), sx * d + jitter(2.0f), sz * 26.0f + jitter(1.5f), sz > 0 ? 0.0f : 180.0f);
                tryBldg(k ? pickHouse() : pickUrban(), sx * 26.0f + jitter(1.5f), sz * d + jitter(2.0f), sx > 0 ? 270.0f : 90.0f);
                if (k == 2) continue; // one house on the outer corner, not two
                tryBldg(pickHouse(), sx * d + jitter(2.0f), sz * 94.0f + jitter(1.5f), sz > 0 ? 180.0f : 0.0f);
                tryBldg(pickHouse(), sx * 94.0f + jitter(1.5f), sz * d + jitter(2.0f), sx > 0 ? 90.0f : 270.0f);
            }
            // Courtyard tree / greenery
            tryBldg(pickTree(),  sx * 62.0f + jitter(6.0f), sz * 58.0f + jitter(6.0f), 0.0f);
        }

        // Outer Residential Strips along North, South, West suburbs (outside +-120m ring)
        for (int side = -1; side <= 1; side += 2) {
            // North & South outer frontage
            for (int i = -7; i <= 7; ++i) {
                if (std::abs(i) < 2) continue; // keep main N-S highway clear
                float bx = i * 24.0f + jitter(2.0f);
                if (std::abs(std::abs(bx) - 120.0f) < 22.0f) continue; // keep outer N-S street clear
                tryBldg(pickHouse(), bx, side * 148.0f + jitter(3.0f), side > 0 ? 0.0f : 180.0f);
                if ((TownRngNext(rng) % 3) != 0) {
                    tryBldg(pickHouse(), bx + jitter(5.0f), side * 184.0f + jitter(4.0f), side > 0 ? 180.0f : 0.0f);
                }
            }
            // West outer residential frontage
            for (int i = -4; i <= 4; ++i) {
                if (std::abs(i) < 2) continue;
                float bz = i * 24.0f + jitter(2.0f);
                if (std::abs(std::abs(bz) - 120.0f) < 22.0f) continue;
                if (side < 0) {
                    tryBldg(pickHouse(), -148.0f + jitter(3.0f), bz, 90.0f);
                    if ((TownRngNext(rng) & 1) == 0) {
                        tryBldg(pickFarm(), -186.0f + jitter(4.0f), bz + jitter(5.0f), 270.0f);
                    }
                }
            }
        }

        // East Industrial / Logistics Quarter (x = +152..+215m)
        tryBldg(kBldgWare,   156.0f, -72.0f, 270.0f);
        tryBldg(kBldgWare,   156.0f, -34.0f, 270.0f);
        tryBldg(kBldgWare,   156.0f,  42.0f, 270.0f);
        tryBldg(kBldgGarage, 156.0f,  82.0f, 270.0f);
        tryBldg(kBldgOff2,   196.0f, -54.0f,   0.0f);
        tryBldg(kBldgSilo,   196.0f,  36.0f,   0.0f);
        tryBldg(kBldgSilo,   196.0f,  52.0f,   0.0f);
        tryBldg(kBldgSilo,   196.0f,  68.0f,   0.0f);
        tryBldg(kBldgRadio,  204.0f, -90.0f,   0.0f);

        // Outskirt trees & windbreaks
        for (int k = 0; k < 10; ++k) {
            float ang = k * 0.6283185f + jitter(0.15f);
            float rad = 215.0f + jitter(25.0f);
            tryBldg(pickTree(), std::cos(ang) * rad, std::sin(ang) * rad, 0.0f);
        }
    } else if (type == 2) {
        // ---- TOWN 2: Medium Town (~360m across, crossroads + parallel streets, ~38-48 bldgs) ----
        tryRoad(1, -185.0f,   0.0f, 185.0f,   0.0f);
        tryRoad(1,    0.0f, -185.0f,  0.0f, 185.0f);
        tryRoad(2, -140.0f, -95.0f, 140.0f, -95.0f);
        tryRoad(2, -140.0f,  95.0f, 140.0f,  95.0f);

        // Town Center
        tryBldg(desert ? kBldgOff1 : kBldgHall, -28.0f, -28.0f,   0.0f);
        tryBldg(kBldgApts,                       28.0f, -28.0f,  90.0f);
        tryBldg(kBldgOff2,                      -28.0f,  28.0f, 180.0f);
        tryBldg(kBldgTower,                      28.0f,  28.0f, 270.0f);

        // Main avenue blocks (both sides of E-W and N-S streets)
        for (int s = -1; s <= 1; s += 2) {
            for (int i = 1; i <= 3; ++i) {
                float d = 32.0f + i * 36.0f;
                tryBldg(pickHouse(), s * d + jitter(3.0f), -26.0f + jitter(2.0f), 180.0f);
                tryBldg(pickHouse(), s * d + jitter(3.0f),  26.0f + jitter(2.0f),   0.0f);
            }
            for (int i = 1; i <= 2; ++i) {
                float d = 28.0f + i * 34.0f;
                tryBldg(pickHouse(), -26.0f + jitter(2.0f), s * d + jitter(3.0f),  90.0f);
                tryBldg(pickHouse(),  26.0f + jitter(2.0f), s * d + jitter(3.0f), 270.0f);
            }
            // Outer side-street residential & farms (outside +-95m lanes)
            for (int i = -2; i <= 2; ++i) {
                if (i == 0) continue;
                tryBldg((std::abs(i) == 2) ? pickFarm() : pickHouse(),
                        i * 48.0f + jitter(4.0f), s * 122.0f + jitter(3.0f), s > 0 ? 0.0f : 180.0f);
            }
        }

        // Small local depot / farmyard edge
        tryBldg(kBldgWare,   132.0f, -64.0f, 270.0f);
        tryBldg(kBldgGarage, 132.0f,  64.0f, 270.0f);
        tryBldg(kBldgSilo,  -132.0f, -64.0f,   0.0f);

        for (int k = 0; k < 8; ++k) {
            float ang = k * 0.785398f + jitter(0.18f);
            float rad = 148.0f + jitter(18.0f);
            tryBldg(pickTree(), std::cos(ang) * rad, std::sin(ang) * rad, 0.0f);
        }
    } else {
        // ---- TOWN 3: Rural Village (~230m across, village crossroads, ~18-24 bldgs) ----
        tryRoad(2, -125.0f,   0.0f, 125.0f,   0.0f);
        tryRoad(2,    0.0f, -95.0f,   0.0f,  95.0f);

        for (int s = -1; s <= 1; s += 2) {
            for (int i = 0; i < 3; ++i) {
                float bx = s * (26.0f + i * 34.0f) + jitter(3.0f);
                int b1 = (i == 2) ? pickFarm() : pickHouse();
                int b2 = (i == 2) ? pickFarm() : pickHouse();
                tryBldg(b1, bx, -24.0f + jitter(2.0f), 180.0f);
                if (i < 2 || (TownRngNext(rng) & 1) == 0) {
                    tryBldg(b2, bx,  24.0f + jitter(2.0f),   0.0f);
                }
            }
            tryBldg(pickHouse(), -24.0f + jitter(2.0f), s * 56.0f + jitter(3.0f),  90.0f);
            tryBldg(pickFarm(),   24.0f + jitter(2.0f), s * 56.0f + jitter(3.0f), 270.0f);
        }
        tryBldg(kBldgSilo, -64.0f, -54.0f, 0.0f);
        tryBldg(kBldgGarage, 64.0f, 54.0f, 0.0f);
        for (int k = 0; k < 5; ++k) {
            float ang = k * 1.2566f + jitter(0.2f);
            float rad = 92.0f + jitter(16.0f);
            tryBldg(pickTree(), std::cos(ang) * rad, std::sin(ang) * rad, 0.0f);
        }
    }

    LogPrintf("[WORLD] Built EXPANDED TOWN %d (%s: %d bldgs, %d roads) at (%d,%d)m\n",
              type, desert ? "desert" : "euro", bldgsSpawned, roadsSpawned, x256 >> 8, z256 >> 8);
}

// Berm lines on the map have no facing of their own. In a battle they cover the attacker's side.
static float BermFacing(int x256, int z256) {
    if (!g_bermAxis.valid) return 0;
    if (g_bermAxis.defending) return std::atan2(g_bermAxis.dirZ, g_bermAxis.dirX);
    return std::atan2(float(g_bermAxis.blueZ - z256), float(g_bermAxis.blueX - x256));
}

static void BuildAirfield(int x256, int z256) {
    if (!InActiveBattleBox(x256, z256)) return;
    RegisterMapTownIcon(x256, z256, 4);
    const auto* site = installations::place(installations::Kind::Airfield, x256 / 256.f, z256 / 256.f);
    if (!site) return;
    // Stock roads under the paving show it on the map and give it a road surface.
    const auto road = [&](float a, float b, float c, float d) {
        const auto p = site->world(a, b), q = site->world(c, d);
        SpawnRoadM(1, 0, 0, p.x, p.z, q.x, q.z);
    };
    for (int i = -2; i < 2; ++i) { road(i * 290.f, 0, i * 290.f + 290, 0); road(i * 245.f, 105, i * 245.f + 245, 105); }
    for (float u : {-491.f, 0.f, 491.f}) road(u, 0, u, 105);
    const auto bldg = [&](int id, float a, float b, float deg) {
        const auto p = site->world(a, b);
        SpawnBldgM(id, 0, 0, p.x, p.z, deg + site->turn * 90.f);
    };
    bldg(kBldgMehos3, 200, 180, 0);
    bldg(kBldgMehos4, 150, 236, 0);
    for (float v : {185.f, 197.f, 209.f}) bldg(kBldgTent, -165, v, 0);
    bldg(kBldgGarage, 226, 205, 0);
    for (float u : {-520.f, 520.f}) for (float v : {-70.f, 150.f}) bldg(kBldgEmp1, u, v, 90);
}

static void __cdecl Hook_AddTown(int x256, int z256, int type) {
    installations::beginWorld();
    if (type == 4 && g_cfg.expandedTowns) {
        BuildAirfield(x256, z256);
        return;
    }
    if (type >= 6 && type <= 10) {
        BuildCustomTown(x256, z256, type, type == 10 && (CampaignIsActive() || !g_lanOrders.empty()) ? BermFacing(x256, z256) : 0.0f);
        return;
    }
    if (g_cfg.expandedTowns && type >= 1 && type <= 3) {
        BuildExpandedTown(x256, z256, type);
        return;
    }
    reinterpret_cast<AddTownFn>(kVaAddTown)(x256, z256, type);
}

static void __cdecl Hook_PostObjectsLoad() {
    installations::endWorld();
    DynamicSiteReq req{};
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    req = g_pendingSite;
    g_pendingSite = DynamicSiteReq{};
    LeaveCriticalSection(&g_dirLock);

    if (req.valid && ((g_cfg.campaignMode == CAMPAIGN_DYNAMIC && CampaignIsActive()) || !g_lanOrders.empty())) {
        // Safety belt: if a live custom objective site (SAM/FOB/Depot/Berm) touches a dense-forest triangle
        // in the active 64x64 grid, clear that triangle to open meadow before PostObjectsLoad builds decals & trees!
        const int tileSz = *reinterpret_cast<const int*>(addr::g_WorldTileSize);
        if (tileSz == 750 * 256) {
            const int orgX = *reinterpret_cast<const int*>(addr::g_WorldOriginX);
            const int orgZ = *reinterpret_cast<const int*>(addr::g_WorldOriginZ);
            int* terrGrid = reinterpret_cast<int*>(addr::g_WorldTerrainGrid);
            static constexpr int kOffM[5][2] = {{0,0}, {200,0}, {-200,0}, {0,200}, {0,-200}};
            for (const auto& o : kOffM) {
                int lx = req.x256 + o[0] * 256 - orgX;
                int lz = req.z256 + o[1] * 256 - orgZ;
                if (lx < 0 || lz < 0 || lx >= 64 * tileSz || lz >= 64 * tileSz) continue;
                int tx = lx / tileSz, tz = lz / tileSz;
                int hi = ((lx - tx * tileSz) > (lz - tz * tileSz)) ? 1 : 0;
                int& cell = terrGrid[(tz * 64 + tx) * 2 + hi];
                if (cell == 6 || cell == 14) cell = 0;
            }
        }
        BuildCustomTown(req.x256, req.z256, req.type, req.facingRad);
    }
    auto terrFn = reinterpret_cast<GetTerrainTypeFn>(kVaGetTerrainType);
    const bool desert = IsCurrentWorldDesert();
    if (WorldDynamicGetTheater() == WorldTheater::Auto) {
        const char* wn = g_activeOp.world[0] ? g_activeOp.world : g_board.world;
        if (wn && _strnicmp(wn, "iraq", 4) == 0) {
            WorldDynamicSetTheater(WorldTheater::GulfOil);
        } else if (desert) {
            WorldDynamicSetTheater(WorldTheater::NorthAfrica);
        } else {
            WorldDynamicSetTheater(WorldTheater::EuroTemperate);
        }
    }
    WorldDynamicBuildRoadSpurs(terrFn);
    WorldDynamicPopulateLandmarks(desert, terrFn);
    reinterpret_cast<PostObjectsLoadFn>(kVaPostObjectsLoad)();
    WorldInfraOnWorldLoaded(desert, terrFn);
    FoliageWorldLoaded(desert, terrFn);
}

static bool PatchRelCall(uintptr_t callSite, const uint8_t expected[5], void* targetFn) {
    auto* p = reinterpret_cast<uint8_t*>(callSite);
    if (std::memcmp(p, expected, 5) != 0) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(targetFn) - (callSite + 5u));
    p[0] = 0xE8;
    std::memcpy(p + 1, &rel, 4);
    VirtualProtect(p, 5, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

// ==================== String / File / Platoon Classification Helpers ====================

static std::string ToLowerStr(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

static bool FileExistsA(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string ReadTextFile(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return {};
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return {}; }
    long sz = std::ftell(f);
    if (sz <= 0 || sz > 2 * 1024 * 1024) { std::fclose(f); return {}; }
    std::fseek(f, 0, SEEK_SET);
    std::string out(static_cast<size_t>(sz), '\0');
    size_t got = std::fread(out.data(), 1, static_cast<size_t>(sz), f);
    std::fclose(f);
    out.resize(got);
    return out;
}

static bool WriteTextFile(const std::string& p, const std::string& body) {
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(body.data(), 1, body.size(), f) == body.size();
    return (std::fclose(f) == 0) && ok;
}

static int ClampGrid(int v) { return std::clamp(v, 60, 1860); }

static bool IsDesertWorld(const std::string& w) {
    std::string lo = ToLowerStr(w);
    return lo == "iraq" || lo == "egypt" || lo == "lybia1" || lo == "lybia2";
}

static bool IsEuroOrGulfWorld(const std::string& w) {
    std::string lo = ToLowerStr(w);
    return lo == "poland" || lo == "mold" || lo == "iraq" || lo == "egypt";
}

// Verified from PlatoonTable (0x4847E0)
static bool IsBlueHeliSupport(int pid)      { return pid == 17 || pid == 18 || pid == 21 || pid == 22 || pid == 23; }
static bool IsBlueFixedWingSupport(int pid) { return pid == 19 || pid == 24 || pid == 89 || pid == 90; }
static bool IsBlueUavSupport(int pid)       { return pid == 20 || pid == 91; }
static bool IsBlueArtySupport(int pid)      { return (pid >= 84 && pid <= 88) || pid == 106; }
static bool IsRedCombatAirSupport(int pid)        { return (pid >= 61 && pid <= 63) || pid == 65 || pid == 96; }

static bool IsRedArtySupport(int pid)       { return (pid >= 92 && pid <= 95) || pid == 107; }
static bool IsBluePlatoonId(int pid) {
    return (pid <= 34) || (pid >= 79 && pid <= 91) || (pid >= 99 && pid <= 102) || pid == 104 || pid == 106;
}

static int DowngradeRedMbt(int pid) {
    if (pid == 35) return 37; // T-90E -> T-80U
    if (pid == 36) return 38;
    if (pid == 37) return 39; // T-80U -> T-72B1
    if (pid == 38) return 40;
    if (pid == 39) return 41; // T-72B1 -> T-72M1
    if (pid == 40) return 42;
    return pid;
}

// Tanks that hold a place. Newer ones late in the campaign, older ones when fuel is short.
static int GarrisonTankPid(bool late, bool desert, bool fuelShort) {
    const int pid = late ? (desert ? 39 : 37) : 41;
    return fuelShort ? DowngradeRedMbt(pid) : pid;
}

// The platoons the engaged unit can field. Short of fuel it fights in older tanks.
// `own` gets the platoons as the unit lists them, which is what it pays its losses with.
static int PlanEnemyPlatoons(int front, int maxPlatoons, int* pids, int* counts, bool fuelShort,
                             char* name, size_t cap, int formation, int* own = nullptr) {
    const int n = dynamic::planEnemyPlatoons(front, maxPlatoons, pids, counts, name, cap, formation);
    if (own && n > 0) std::copy_n(pids, n, own);
    if (fuelShort) for (int i = 0; i < n; ++i) pids[i] = DowngradeRedMbt(pids[i]);
    return n;
}

static int PlatoonUnit(int pid) {
    for (const auto& m : dynamic::kPlatoonMap) if (m.pid == pid) return m.unitType;
    return -1;
}

static int LightenRedForEasy(int pid) {
    if (pid == 35 || pid == 37 || pid == 39) return 41; // downgrade heavy MBTs to T-72M1
    if (pid == 36 || pid == 38 || pid == 40 || pid == 42) return 60; // tank HQ -> BRDM recon
    if (pid == 43 || pid == 44) return 45; // BMP-3 -> BMP-2
    return pid;
}

static const char* TownTypeLabel(int t) {
    switch (t) {
        case 1: return "Urban City";
        case 2: return "Town";
        case 3: return "Village";
        case 4: return "Airbase";
        case 5: return "Desert Town";
        case 6: return "SAM site";
        case 7: return "Missile depot";
        case 8: return "Fuel complex";
        case 9: return "Oasis checkpoint";
        default: return "Open ground";
    }
}

static std::vector<TownSite> LoadWorldTowns(const std::string& gameRoot, const std::string& worldName) {
    std::vector<TownSite> out;
    if (gameRoot.empty() || worldName.empty()) return out;

    auto findObjectsFile = [&](const std::string& baseDir) -> std::string {
        std::string direct = baseDir + "\\World\\" + worldName + "\\objects.txt";
        if (FileExistsA(direct)) return direct;
        WIN32_FIND_DATAA fd{};
        HANDLE h = FindFirstFileA((baseDir + "\\World\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return {};
        std::string target = ToLowerStr(worldName);
        std::string found;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ToLowerStr(fd.cFileName) == target) {
                std::string cand = baseDir + "\\World\\" + fd.cFileName + "\\objects.txt";
                if (FileExistsA(cand)) { found = cand; break; }
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        return found;
    };

    std::string objPath;
    if (g_cfg.enableMods) {
        if (!VfsResolvePath("World\\" + worldName + "\\objects.txt", objPath)) {
            objPath.clear();
        }
    }
    if (objPath.empty()) {
        objPath = findObjectsFile(gameRoot);
    }
    if (objPath.empty()) return out;

    std::string txt = ReadTextFile(objPath);
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t nl = txt.find('\n', pos);
        std::string line = (nl == std::string::npos) ? txt.substr(pos) : txt.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? txt.size() : (nl + 1);
        int t = 0, xm = 0, zm = 0;
        if (std::sscanf(line.c_str(), "TOWN %d %d %d", &t, &xm, &zm) == 3) {
            if (t >= 1 && t <= 9 && xm >= 3000 && xm <= 189000 && zm >= 3000 && zm <= 189000) {
                out.push_back({t, xm / 100, zm / 100});
            }
        }
    }
    return out;
}

struct WorldTerrainMap {
    std::vector<uint8_t> data; // 256x256x2 triangles (750m tiles across 192km theater)
    bool valid() const { return data.size() == 256u * 256u * 2u; }
    int sampleMeters(float xM, float zM) const {
        if (!valid() || xM < 0.f || zM < 0.f || xM >= 192000.f || zM >= 192000.f) return 0;
        int tx = std::clamp(int(xM / 750.f), 0, 255);
        int tz = std::clamp(int(zM / 750.f), 0, 255);
        float u = (xM - tx * 750.f) / 750.f;
        float v = (zM - tz * 750.f) / 750.f;
        int hi = (u > v) ? 1 : 0;
        return data[static_cast<size_t>((tz * 256 + tx) * 2 + hi)];
    }
    bool isOpenSite(int gx, int gz, float radM) const {
        if (!valid()) return true;
        float cx = gx * 100.f, cz = gz * 100.f;
        static constexpr float kRing[9][2] = {
            {0,0}, {1,0}, {-1,0}, {0,1}, {0,-1},
            {0.707f,0.707f}, {-0.707f,0.707f}, {0.707f,-0.707f}, {-0.707f,-0.707f}
        };
        for (const auto& o : kRing) {
            int t = sampleMeters(cx + o[0] * radM, cz + o[1] * radM);
            if (t == 6 || t == 7 || t == 14) return false; // dense forest or water
        }
        return true;
    }
};

static WorldTerrainMap LoadWorldTerrain(const std::string& gameRoot, const std::string& worldName) {
    WorldTerrainMap out;
    if (worldName.empty()) return out;
    std::string path;
    if (g_cfg.enableMods) {
        if (!VfsResolvePath("World\\" + worldName + "\\terrain.dat", path)) path.clear();
    }
    if (path.empty()) {
        std::string direct = gameRoot + "\\World\\" + worldName + "\\terrain.dat";
        if (FileExistsA(direct)) {
            path = direct;
        } else {
            WIN32_FIND_DATAA fd{};
            HANDLE h = FindFirstFileA((gameRoot + "\\World\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                std::string target = ToLowerStr(worldName);
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ToLowerStr(fd.cFileName) == target) {
                        std::string cand = gameRoot + "\\World\\" + fd.cFileName + "\\terrain.dat";
                        if (FileExistsA(cand)) { path = cand; break; }
                    }
                } while (FindNextFileA(h, &fd));
                FindClose(h);
            }
        }
    }
    if (path.empty()) return out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    out.data.resize(256u * 256u * 2u);
    size_t got = std::fread(out.data.data(), 1, out.data.size(), f);
    std::fclose(f);
    if (got != out.data.size()) out.data.clear();
    return out;
}

// Terrain elevation in stock units of 0.25 m, one sample per 750 m tile corner.
static std::vector<uint32_t> LoadWorldHeights(const std::string& gameRoot, const std::string& worldName) {
    std::string path;
    if (!g_cfg.enableMods || !VfsResolvePath("World\\" + worldName + "\\height.dat", path))
        path = gameRoot + "\\World\\" + worldName + "\\height.dat";
    std::vector<uint32_t> out(256u * 256u);
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    const size_t got = std::fread(out.data(), sizeof(uint32_t), out.size(), f);
    std::fclose(f);
    if (got != out.size()) out.clear();
    return out;
}

// In the dynamic campaign the chosen mission decides who attacks, whatever the paired offer says.
static bool Defending(const DirectorOpOffer& sel, const dynamic::ActiveMission* dynM) {
    if (dynM && dynM->gx > 0 && dynM->gz > 0) return dynM->opKind == 2;
    return sel.opKind == 6 || sel.opKind == 9;
}

// Platoons beside the player's own. On a hold from Medium up the line is thinner, or the enemy
// never gets near it.
static int MaxAttached(const DirectorOpOffer& sel, const dynamic::ActiveMission* dynM, bool random = false) {
    return dynM && dynM->gx > 0 && dynM->opKind == 2 && sel.difficulty >= OP_DIFF_MEDIUM ? (random ? 1 : 2) : 3;
}

// Battle file headings: zero faces north (-Z) and positive turns west.
static int HeadingTo(double dx, double dz) {
    return (360 + int(std::lround(std::atan2(-dx, -dz) * 57.29577951))) % 360;
}

static float HeightAt(const std::vector<uint32_t>& heights, float x, float z) {
    if (heights.empty()) return 0.f;
    const float u = std::clamp(x / 750.f, 0.f, 254.9f), v = std::clamp(z / 750.f, 0.f, 254.9f);
    const int i = int(v) * 256 + int(u);
    const float a = u - int(u), b = v - int(v);
    const auto h = [&](int n) { return float(heights[n]) * .25f; };
    return (h(i) * (1 - a) + h(i + 1) * a) * (1 - b) + (h(i + 256) * (1 - a) + h(i + 257) * a) * b;
}

// The stock template always comes at the objective from one side. Turn it onto the sector's
// real axis: attacks come from the last friendly sector, enemy offensives from the next enemy
// one. The template's own numbers seed the choice, so the map and the battle always agree.
static ParsedBattle AimBattle(const ParsedBattle& pb, const DirectorOpOffer& sel,
                              const dynamic::ActiveMission* dynM, const std::string& gameRoot) {
    if (!pb.valid || !dynM || dynM->gx <= 0 || dynM->gz <= 0 || (dynM->axisX == 0 && dynM->axisZ == 0)) return pb;
    const bool defending = Defending(sel, dynM);
    const auto terrain = LoadWorldTerrain(gameRoot, pb.world);
    const auto towns = LoadWorldTowns(gameRoot, pb.world);
    uint32_t seed = uint32_t(pb.blueX * 7919 + pb.blueZ * 104729 + pb.redX * 31 + pb.tm * 977 + dynM->gx * 13 + dynM->gz);
    auto random = [&] { return float(dynamic::stratRand(seed) % 1000u) / 1000.f; };

    const float base = std::atan2(float(dynM->axisZ), float(dynM->axisX));
    float best = -1e9f, angle = base, range = 35;
    for (int step = -3; step <= 3; ++step) {
        const float a = base + step * .2618f; // 15 degrees
        const float distance = 32.f + random() * 10.f;
        const float ux = std::cos(a), uz = std::sin(a);
        float score = random() * 6.f - std::abs(step) * .8f;
        const int sx = dynM->gx + int(std::lround(ux * distance)), sz = dynM->gz + int(std::lround(uz * distance));
        if (ClampGrid(sx) != sx || ClampGrid(sz) != sz) score -= 40;
        // On a hold the attack forms up beyond that, and has to fit on the map.
        const int ax = dynM->gx + int(std::lround(ux * 60)), az = dynM->gz + int(std::lround(uz * 60));
        if (defending && (ClampGrid(ax) != ax || ClampGrid(az) != az)) score -= 30;
        if (!terrain.isOpenSite(sx, sz, 300.f)) score -= 12;
        for (int d = 6; d <= int(distance); d += 3)
            if (!terrain.isOpenSite(dynM->gx + int(ux * d), dynM->gz + int(uz * d), 100.f)) score -= 2;
        float sites = 0;
        for (const auto& t : towns) {
            const float dx = float(t.gx - dynM->gx), dz = float(t.gz - dynM->gz);
            const float along = dx * ux + dz * uz, across = std::abs(dx * uz - dz * ux);
            if (!defending && std::hypot(float(t.gx - sx), float(t.gz - sz)) < 6) score -= 8; // start in the open
            if (along > 8 && along < distance - 8 && across < 12) sites += 1; // something to fight around
        }
        score += std::min(sites, 3.f) * 1.5f;
        if (score > best) { best = score; angle = a; range = distance; }
    }
    const double ux = std::cos(angle), uz = std::sin(angle); // sector towards the start or the threat

    // Defense templates put the player on the battle centre, so fall back to the enemy's side.
    double fromX = defending ? pb.redX - pb.blueX : pb.blueX - pb.bx;
    double fromZ = defending ? pb.redZ - pb.blueZ : pb.blueZ - pb.bz;
    if (!defending && std::hypot(fromX, fromZ) < 15) { fromX = pb.bx - pb.redX; fromZ = pb.bz - pb.redZ; }
    if (std::hypot(fromX, fromZ) < 1) { fromX = 0; fromZ = 1; }
    const double turn = std::atan2(uz, ux) - std::atan2(fromZ, fromX);
    const double c = std::cos(turn), n = std::sin(turn);
    auto rotate = [&](int& x, int& z) {
        if (x <= 0 && z <= 0) return; // off-map support
        const double dx = x - pb.bx, dz = z - pb.bz;
        x = std::max(1, pb.bx + int(std::lround(c * dx - n * dz)));
        z = std::max(1, pb.bz + int(std::lround(n * dx + c * dz)));
    };
    ParsedBattle out = pb;
    rotate(out.blueX, out.blueZ);
    rotate(out.redX, out.redZ);
    if (out.hasBlueObj) rotate(out.blueObjX, out.blueObjZ);
    int moveX = 0, moveZ = 0;
    if (!defending) {
        moveX = pb.bx + int(std::lround(ux * range)) - out.blueX;
        moveZ = pb.bz + int(std::lround(uz * range)) - out.blueZ;
        out.blueX += moveX;
        out.blueZ += moveZ;
    }
    for (auto& line : out.lines) {
        char kw[32]{}, side[32]{}, type[64]{}, buf[192];
        int pid = 0, x = 0, z = 0, hdg = 0, form = 0, tx = 0, tz = 0, c7 = 0, c8 = 0;
        if (std::sscanf(line.c_str(), "OBJECTIVE: %31s %63s %d %d", side, type, &x, &z) == 4) {
            rotate(x, z);
            std::snprintf(buf, sizeof buf, "OBJECTIVE: %s %s %d %d", side, type, x, z);
        } else if (std::sscanf(line.c_str(), "ADDWAYPT: %d %d", &x, &z) == 2) {
            rotate(x, z);
            std::snprintf(buf, sizeof buf, "ADDWAYPT: %d %d", x, z);
        } else if (std::sscanf(line.c_str(), "%31s %d %d %d %d %d %d %d %d %d", kw, &pid, &x, &z, &hdg, &form,
                               &tx, &tz, &c7, &c8) == 10 && (!std::strcmp(kw, "PLATOON:") || !std::strcmp(kw, "SUPPORT:"))) {
            const bool placed = x > 0 || z > 0, routed = tx > 0 || tz > 0;
            rotate(x, z);
            rotate(tx, tz);
            if (IsBluePlatoonId(pid)) {
                if (placed) { x += moveX; z += moveZ; }
                if (routed) { tx += moveX; tz += moveZ; }
            }
            std::snprintf(buf, sizeof buf, "%s %d %d %d %d %d %d %d %d %d", kw, pid, x, z, hdg, form, tx, tz, c7, c8);
        } else continue;
        line = buf;
    }
    return out;
}

// The attack on a hold forms up this far out, in 100 m cells. The stock assault plan needs more than 3 km: its first
// stop is there, and a platoon that starts closer drives back to it. The battle box lies ahead of the line to fit it in.
static constexpr int kHoldAttack = 40, kHoldBox = 22;

// Enemy infantry belongs on the enemy's side of the player, never in the rear.
static bool EnemySide(const BattleLayoutPreview& L, int gx, int gz) {
    const float dx = -std::sin(L.blueHdgDeg / 57.29577951f), dz = -std::cos(L.blueHdgDeg / 57.29577951f);
    return (gx - L.blueGridX) * dx + (gz - L.blueGridZ) * dz >= (L.defending ? 15.f : 6.f);
}
// What the enemy holds around a line: anything in front of it, out to the flanks, and clear of both
// the start and the sector. The attack can come from any side, so "straight ahead" is too narrow.
static bool FacesLine(const BattleLayoutPreview& L, int gx, int gz) {
    const float dx = -std::sin(L.blueHdgDeg / 57.29577951f), dz = -std::cos(L.blueHdgDeg / 57.29577951f);
    const float x = float(gx - L.blueGridX), z = float(gz - L.blueGridZ), range = std::hypot(x, z);
    return range >= 15 && x * dx + z * dz >= range * .17f && std::hypot(float(gx - L.objGridX), float(gz - L.objGridZ)) >= 15;
}

// Fewer stock platoons on easier battles, which also keeps the 512-object pool healthy.
static int MaxRedPlatoons(int difficulty, int opKind) {
    return difficulty == OP_DIFF_EASY ? (opKind == 9 ? 5 : 4) : difficulty == OP_DIFF_MEDIUM ? 5 : 7;
}
static int MaxGarrisons(int difficulty) {
    return difficulty == OP_DIFF_HARD ? 4 : difficulty == OP_DIFF_MEDIUM ? 3 : 2;
}

// Trenches drawn in the map editor get squads, whichever side they face. The enemy's
// come out of the town garrisons, so a battle never holds more infantry for it.
static void PlanMapTrenches(const ParsedBattle& pb, const BattleLayoutPreview& L, int difficulty,
                            const std::string& gameRoot, strongpoint::Plan& plan) {
    const std::string rel = "World\\" + pb.world + "\\fieldworks.txt";
    std::string path;
    if (!(g_cfg.enableMods && VfsResolvePath(rel, path))) path = gameRoot + "\\" + rel;
    const auto works = fieldworks::load(path, L.bfGridX * 100.f - 4000, L.bfGridZ * 100.f - 4000, 8000);
    if (works.empty()) return;
    const float dx = -std::sin(L.blueHdgDeg / 57.29577951f), dz = -std::cos(L.blueHdgDeg / 57.29577951f);
    const float bx = L.blueGridX * 100.f, bz = L.blueGridZ * 100.f;
    auto pick = [&](bool friendly, int most, auto toward) {
        auto found = strongpoint::findTrenches(works, toward);
        const float cx = friendly ? bx : L.objGridX * 100.f, cz = friendly ? bz : L.objGridZ * 100.f;
        std::sort(found.begin(), found.end(), [&](const auto& a, const auto& b) {
            return std::hypot(a.x - cx, a.z - cz) < std::hypot(b.x - cx, b.z - cz);
        });
        for (auto& t : found) {
            if (most <= 0 || plan.trenchCount >= strongpoint::maxTrenches) break;
            const float range = std::hypot(t.x - bx, t.z - bz);
            if (friendly ? range > 1200 || (t.x - bx) * dx + (t.z - bz) * dz > 600
                         : range < 1200 || !EnemySide(L, strongpoint::cell(t.x), strongpoint::cell(t.z))) continue;
            bool clear = true;
            for (int i = 0; i < plan.count; ++i) clear &= std::hypot(plan.posts[i].x - t.x, plan.posts[i].z - t.z) > 150;
            for (int i = 0; i < plan.trenchCount; ++i) clear &= std::hypot(plan.trenches[i].x - t.x, plan.trenches[i].z - t.z) > 100;
            if (!clear) continue;
            t.friendly = friendly;
            plan.trenches[plan.trenchCount++] = t;
            --most;
        }
    };
    if (L.defending) pick(true, 1, [&](float, float) { return std::pair<float, float>{dx, dz}; });
    pick(false, MaxGarrisons(difficulty), [&](float x, float z) {
        const float ax = bx - x, az = bz - z, l = std::max(1.f, std::hypot(ax, az));
        return std::pair<float, float>{ax / l, az / l};
    });
}

static bool EnemyFuelShort(const TheaterSlot& ts);
static const TheaterSlot& CurrentTheater() {
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    return g_theaterStore.SyncForCampaign(snap);
}
// Prepared positions between the start and the objective, or on the line to hold.
static strongpoint::Plan PlanStrongpoints(const ParsedBattle& pb, const BattleLayoutPreview& L, int difficulty, int opKind,
                                          const dynamic::ActiveMission* dynM, const std::string& gameRoot) {
    // Convoys move.
    if (L.effectiveOpKind == 8) return {};
    const auto terrain = LoadWorldTerrain(gameRoot, pb.world);
    const auto towns = LoadWorldTowns(gameRoot, pb.world);
    const auto heights = LoadWorldHeights(gameRoot, pb.world);
    auto open = [&](float x, float z, float radius) {
        const int gx = strongpoint::cell(x), gz = strongpoint::cell(z);
        if (ClampGrid(gx) != gx || ClampGrid(gz) != gz || !terrain.isOpenSite(gx, gz, radius)) return false;
        for (const auto& t : towns)
            if (std::hypot(t.gx * 100.f - x, t.gz * 100.f - z) < (t.type == 4 ? 900.f : 350.f)) return false;
        return true;
    };
    auto height = [&](float x, float z) { return HeightAt(heights, x, z); };
    const unsigned seed = unsigned(L.objGridX * 31 + L.objGridZ);
    strongpoint::Plan out;
    float dx = -std::sin(L.blueHdgDeg / 57.29577951f), dz = -std::cos(L.blueHdgDeg / 57.29577951f);
    if (L.defending) {
        // NATO engineers only had time for real works on ground it owns. A contested sector gets a hasty trench.
        int level = !dynM ? 2 : dynM->owner != uint8_t(dynamic::SectorOwner::Blue) ? 1 : dynM->control >= 75 ? 3 : 2;
        if (dynM && dynM->damage >= 50) level = std::max(1, level - 1);
        if (GetEnvironmentVariableA("M1TP2_CAMPAIGN_DUG", nullptr, 0)) level = 2; // the test runs want revetments
        out = strongpoint::planLine(L.blueGridX, L.blueGridZ, dx, dz, level, seed, open, height);
        PlanMapTrenches(pb, L, difficulty, gameRoot, out);
        return out;
    }
    const int fortified = dynM ? dynM->fortified : std::clamp(difficulty, 0, 2);
    const int level = strongpoint::strength(fortified, dynM ? dynM->damage : 0, difficulty);
    out = strongpoint::plan(L.blueGridX, L.blueGridZ, L.objGridX, L.objGridZ, level, seed, open, height);

    // One platoon per level of fortification stays dug in, at least two always manoeuvre.
    int pids[8]{}, counts[8]{};
    const int platoons = !dynM || !dynM->fortified ? 0 :
        PlanEnemyPlatoons(dynM->front, MaxRedPlatoons(difficulty, opKind), pids, counts,
                          EnemyFuelShort(CurrentTheater()), nullptr, 0, dynM->redFormation);
    out.dugCount = dynM ? std::clamp(int(dynM->fortified), 0, std::clamp(platoons - 2, 0, strongpoint::maxDug)) : 0;
    for (int i = 0; i < out.dugCount; ++i) {
        constexpr int side[] = {-7, 7, 0};
        const int ahead = i == 2 ? -4 : 5; // the third is the depth position
        auto& d = out.dug[i];
        for (int r = 0; r <= 5 && !d.vehicles; ++r) for (int u = -r; u <= r && !d.vehicles; ++u) for (int v = -r; v <= r; ++v) {
            if (std::max(std::abs(u), std::abs(v)) != r) continue;
            const int x = L.objGridX - int(std::lround(dx * ahead - dz * side[i])) + u;
            const int z = L.objGridZ - int(std::lround(dz * ahead + dx * side[i])) + v;
            bool good = ClampGrid(x) == x && ClampGrid(z) == z && terrain.isOpenSite(x, z, 120.f);
            for (const auto& t : towns) if (std::hypot(t.gx - x, t.gz - z) < (t.type == 4 ? 6 : 3)) good = false;
            for (int k = 0; k < i; ++k)
                if (out.dug[k].vehicles && std::hypot(out.dug[k].x / 100 - x, out.dug[k].z / 100 - z) < 4) good = false;
            for (int k = 0; k < out.count; ++k)
                if (std::hypot(out.posts[k].x / 100 - x, out.posts[k].z / 100 - z) < 3) good = false;
            if (!good) continue;
            const float ax = float(L.blueGridX - x), az = float(L.blueGridZ - z), l = std::max(1.f, std::hypot(ax, az));
            d.x = x * 100.f; d.z = z * 100.f;
            d.fx = ax / l; d.fz = az / l;
            d.vehicles = counts[i];
            d.tanks = pids[i] >= 35 && pids[i] <= 42;
            strongpoint::digIn(d, dynM->fortified, i);
            break;
        }
    }
    PlanMapTrenches(pb, L, difficulty, gameRoot, out);
    return out;
}

static bool FindNearestTownByMask(const std::vector<TownSite>& towns, const TheaterSlot* theater,
                                  int cx, int cz, int maxDistGrid, uint32_t typeMask, TownSite& out) {
    int bestD2 = maxDistGrid * maxDistGrid;
    bool found = false;
    // Prefer non-cleared sites first; fallback to any site if all nearby were cleared
    for (int pass = 0; pass < 2 && !found; ++pass) {
        for (const auto& t : towns) {
            if ((typeMask & (1u << t.type)) == 0) continue;
            if (pass == 0 && theater && theater->IsSiteCleared(t.gx, t.gz, t.type)) continue;
            int dx = t.gx - cx;
            int dz = t.gz - cz;
            int d2 = dx * dx + dz * dz;
            if (d2 <= bestD2) {
                bestD2 = d2;
                out = t;
                found = true;
            }
        }
    }
    return found;
}

static bool ParseStockBattle(const std::string& path, ParsedBattle& out) {
    out = ParsedBattle{};
    out.raw = ReadTextFile(path);
    if (out.raw.empty()) return false;

    for (size_t pos = 0; pos < out.raw.size();) {
        size_t nl = out.raw.find('\n', pos);
        std::string l = (nl == std::string::npos) ? out.raw.substr(pos) : out.raw.substr(pos, nl - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.lines.push_back(std::move(l));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    char worldBuf[64]{};
    bool hasBf = false;
    long long redSumX = 0, redSumZ = 0;

    for (const auto& l : out.lines) {
        if (!hasBf && std::sscanf(l.c_str(), "BATTLEFIELD: %63s %d %d %d %d %d %d",
                                  worldBuf, &out.bx, &out.bz, &out.a3, &out.tm, &out.wx, &out.vis) == 7) {
            hasBf = true;
            out.world = worldBuf;
            continue;
        }
        if (l.rfind("ENGAGEMENT: RED", 0) == 0) {
            out.redBreakthrough = l.find("MISSION_RED_BREAKTHRU") != std::string::npos;
            continue;
        }
        if (l.rfind("ENGAGEMENT: BLUE", 0) == 0) {
            if (l.find("DEFEND") != std::string::npos || l.find("COUNTER_RECON") != std::string::npos) {
                out.isBlueDefense = true;
            }
            continue;
        }
        if (l.rfind("SUPPORT:", 0) == 0) {
            int spid = 0, sx = 0, sz = 0, sh = 0, sf = 0, stx = 0, stz = 0, sc7 = 0, sc8 = 0;
            int fields = std::sscanf(l.c_str(), "SUPPORT: %d %d %d %d %d %d %d %d %d",
                                     &spid, &sx, &sz, &sh, &sf, &stx, &stz, &sc7, &sc8);
            if (fields >= 1 && !out.firstRedAirPid && IsRedCombatAirSupport(spid)) out.firstRedAirPid = spid;
            if (fields == 9) {
                if (IsBluePlatoonId(spid) && sc8 >= 0 && sc8 < 32) {
                    out.usedBlueSupSlots |= (1u << sc8);
                } else if (!IsBluePlatoonId(spid) && !IsRedCombatAirSupport(spid) && sc8 >= 0 && sc8 < 32) {
                    out.usedRedSupSlots |= (1u << sc8);
                }
                // A mortar section doesn't replace the howitzers or rockets a mission brings.
                if (IsBlueArtySupport(spid) && spid != 106) out.hasBlueArty = true;
                if (IsBlueHeliSupport(spid))      out.hasBlueHeli = true;
                if (spid == 87)                   out.hasBlueRockets = true;
                if (spid == 84 || spid == 106)    out.hasBlueMortars = true;
                if (IsBlueFixedWingSupport(spid)) out.hasBlueFixedWing = true;
                if (IsBlueUavSupport(spid))       out.hasBlueUav = true;
                if (IsRedArtySupport(spid))       out.hasRedArty = true;
            }
            continue;
        }
        char otype[64]{};
        int ox = 0, oz = 0;
        if (std::sscanf(l.c_str(), "OBJECTIVE: BLUE %63s %d %d", otype, &ox, &oz) == 3) {
            out.hasBlueObj = true;
            out.blueObjX = ox;
            out.blueObjZ = oz;
            continue;
        }
        int pid = 0, x = 0, z = 0, hdg = 0, fm = 0, tx = 0, tz = 0, c7 = 0, c8 = 0;
        if (std::sscanf(l.c_str(), "PLATOON: %d %d %d %d %d %d %d %d %d",
                        &pid, &x, &z, &hdg, &fm, &tx, &tz, &c7, &c8) == 9 && x > 0 && z > 0) {
            if (IsBluePlatoonId(pid)) {
                if (c8 >= 0 && c8 < 32) out.usedBlueSlots |= (1u << c8);
                if (!out.hasBlue) {
                    out.hasBlue = true;
                    out.blueX = x; out.blueZ = z; out.blueHdg = hdg;
                }
            } else {
                redSumX += x; redSumZ += z; ++out.redCount;
            }
        }
    }

    if (!hasBf || !out.hasBlue) return false;
    out.redX = (out.redCount > 0) ? int(redSumX / out.redCount) : out.bx;
    out.redZ = (out.redCount > 0) ? int(redSumZ / out.redCount) : out.bz;
    out.valid = true;
    return true;
}

static std::string ShiftLineCoords(const std::string& line, int dx, int dz, int overridePid = -1,
                                   int overrideBfX = -1, int overrideBfZ = -1, int overrideSlot = -1,
                                   int blueHdg = -1, int redHdg = -1) {
    char buf[256];

    char eside[32]{}, mission[64]{};
    int e1 = 0, e2 = 0, eh = 0;
    if (blueHdg >= 0 && std::sscanf(line.c_str(), "ENGAGEMENT: %31s %63s %d %d %d", eside, mission, &e1, &e2, &eh) == 5) {
        std::snprintf(buf, sizeof buf, "ENGAGEMENT: %s %s %d %d %d", eside, mission, e1, e2,
                      std::strcmp(eside, "RED") ? blueHdg : redHdg);
        return buf;
    }

    char wname[64]{};
    int bx = 0, bz = 0, a3 = 0, tm = 0, wx = 0, vis = 0;
    if (std::sscanf(line.c_str(), "BATTLEFIELD: %63s %d %d %d %d %d %d",
                    wname, &bx, &bz, &a3, &tm, &wx, &vis) == 7) {
        int nbx = (overrideBfX > 0) ? ClampGrid(overrideBfX) : ClampGrid(bx + dx);
        int nbz = (overrideBfZ > 0) ? ClampGrid(overrideBfZ) : ClampGrid(bz + dz);
        if (nbx == bx && nbz == bz) return line;
        std::snprintf(buf, sizeof buf, "BATTLEFIELD: %s %d %d %d %d %d %d",
                      wname, nbx, nbz, a3, tm, wx, vis);
        return buf;
    }

    char side[32]{}, otype[64]{};
    int ox = 0, oz = 0;
    if (std::sscanf(line.c_str(), "OBJECTIVE: %31s %63s %d %d", side, otype, &ox, &oz) == 4) {
        if (dx == 0 && dz == 0) return line;
        std::snprintf(buf, sizeof buf, "OBJECTIVE: %s %s %d %d",
                      side, otype, ClampGrid(ox + dx), ClampGrid(oz + dz));
        return buf;
    }

    char kw[32]{};
    int pid = 0, x = 0, z = 0, hdg = 0, fm = 0, tx = 0, tz = 0, c7 = 0, c8 = 0;
    if (std::sscanf(line.c_str(), "%31s %d %d %d %d %d %d %d %d %d",
                    kw, &pid, &x, &z, &hdg, &fm, &tx, &tz, &c7, &c8) == 10 &&
        (std::strcmp(kw, "PLATOON:") == 0 || std::strcmp(kw, "SUPPORT:") == 0)) {
        int outPid = (overridePid >= 0) ? overridePid : pid;
        // The stock generator writes every platoon with one heading that points nowhere useful.
        if (blueHdg >= 0) hdg = IsBluePlatoonId(pid) ? blueHdg : redHdg;
        if (blueHdg < 0 && dx == 0 && dz == 0 && outPid == pid && overrideSlot < 0) return line;
        if (overrideSlot >= 0) c8 = overrideSlot;
        int nx  = (x  > 0) ? ClampGrid(x  + dx) : 0;
        int nz  = (z  > 0) ? ClampGrid(z  + dz) : 0;
        int ntx = (tx > 0) ? ClampGrid(tx + dx) : 0;
        int ntz = (tz > 0) ? ClampGrid(tz + dz) : 0;
        std::snprintf(buf, sizeof buf, "%s %d %d %d %d %d %d %d %d %d",
                      kw, outPid, nx, nz, hdg, fm, ntx, ntz, c7, c8);
        return buf;
    }
    return line;
}

static void FillTheaterSummary(const TheaterSlot& ts, DirectorTheaterSummary& out) {
    out.valid = (ts.valid != 0);
    out.iadsStatus = ts.iadsStatus;
    out.iadsTurns = ts.iadsTurns;
    out.artyDisruptedTurns = ts.artyDisruptedTurns;
    out.fuelDegradedTurns = ts.fuelDegradedTurns;
    out.airbaseControlTurns = ts.airbaseControlTurns;
    out.reconIntelTurns = ts.reconIntelTurns;
    out.lastDefenseBattle = ts.lastDefenseBattle;
    std::snprintf(out.lastAfterAction, sizeof out.lastAfterAction, "%s", ts.lastAfterAction);
}

static int g_fuelBurned = 0;

// After a raid, or in Dynamic mode whenever the enemy's stock is low.
static bool EnemyFuelShort(const TheaterSlot& ts) {
    if (ts.fuelDegradedTurns > 0) return true;
    dynamic::DynamicCampaignSlot slot{};
    return g_cfg.campaignMode == CAMPAIGN_DYNAMIC && dynamic::current(slot) && slot.ledger.isShort(dynamic::Side::Red);
}

static int HardAirPolicyFromTheater(const TheaterSlot& ts) {
    if (ts.iadsStatus == IADS_SUPPRESSED && ts.iadsTurns > 0) return AIR_POLICY_FULL;
    if (ts.iadsStatus == IADS_DEGRADED   && ts.iadsTurns > 0) return AIR_POLICY_HELI_ONLY;
    return AIR_POLICY_DENIED;
}

static int ServiceFixedWingPid(int svc) {
    return (svc == 1) ? 90 : 89; // USMC: AV-8B Harrier II (90); Army Armor/Cav: A-10 (89)
}

static int ServiceHeliPid(int svc, bool hasAirbase) {
    if (svc == 1) return 23;                   // USMC: 2x AH-1W SuperCobra
    if (svc == 3) return hasAirbase ? 22 : 21; // Army Cav: 2x RAH-66 Comanche or OH-58D + 2x AH-64A
    // Keep the same flight when reopening the board. A Longbow leads some attacks,
    // a Kiowa scouts in daylight, usually the two Apaches work alone.
    const auto& air = g_board.air;
    const unsigned roll = air.roll(0, 5);
    if (hasAirbase && roll >= 75) return 18;
    return !air.dark && roll < 20 ? 21 : 17;
}

static const char* AirPolicySupportText(int airPolicy, int svc, bool hasAirbase) {
    if (airPolicy == AIR_POLICY_DENIED) {
        return "No air support, SAMs active";
    }
    if (airPolicy == AIR_POLICY_HELI_ONLY) {
        if (svc == 1) return "AH-1W helicopters. SAMs keep jets away";
        if (svc == 3) return hasAirbase ? "RAH-66 helicopters. SAMs keep jets away" : "OH-58D and AH-64 helicopters. SAMs keep jets away";
        return "Apache helicopters. SAMs keep jets away";
    }
    if (airPolicy == AIR_POLICY_FULL) {
        if (svc == 1) return "AV-8B jets and AH-1W helicopters";
        if (svc == 3) return hasAirbase ? "A-10 jets and RAH-66 helicopters" : "A-10 jets, OH-58D and AH-64 helicopters";
        return "A-10 jets and Apache helicopters";
    }
    return "Assigned fire support";
}

static void ClampShiftForBattle(const ParsedBattle& pb, int objX, int objZ, int& sx, int& sz) {
    int minX = std::min(pb.bx, std::min(pb.blueX, objX));
    int maxX = std::max(pb.bx, std::max(pb.blueX, objX));
    int minZ = std::min(pb.bz, std::min(pb.blueZ, objZ));
    int maxZ = std::max(pb.bz, std::max(pb.blueZ, objZ));
    sx = std::clamp(sx, 80 - minX, 1840 - maxX);
    sz = std::clamp(sz, 80 - minZ, 1840 - maxZ);
}

// SAM status affects NATO support only. Plan enemy patrol exposure from the map.
static void UpdateAirfields(AirSituation& air) {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC) return;
    dynamic::DynamicCampaignSlot slot{};
    if (!dynamic::current(slot) || !slot.worldInitialized) return;
    int fields = 0;
    for (const auto& sec : slot.sectors)
        if (sec.valid && sec.kind == uint8_t(dynamic::SectorKind::Airfield)) ++fields;
    if (!fields) return;
    air.runwayShort = !dynamic::sideControlsAirfield(slot.sectors, dynamic::Side::Red);
    air.natoPatrols = dynamic::sideControlsAirfield(slot.sectors, dynamic::Side::Blue);
}

// ==================== Phase A: Prepare 3-4 Selectable Offers for the Pre-Battle Briefing ====================

static bool PrepareBoardLocked(const std::string& battlePath, const std::string& gameRoot) {
    EnsureTheaterLoadedLocked();

    if (!ParseStockBattle(battlePath, g_parsed)) {
        g_board = DirectorBoardState{};
        return false;
    }

    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    TheaterSlot& ts = g_theaterStore.SyncForCampaign(snap);
    g_theaterStore.Save(TheaterFile().c_str());

    // Anchor objective near battlefield center (bx, bz) rather than far off-map delayed rear-echelon units
    // so the target town/SAM/airfield and 1 km objective ring always sit comfortably inside the 10 km map!
    int objX = g_parsed.hasBlueObj ? g_parsed.blueObjX : g_parsed.bx;
    int objZ = g_parsed.hasBlueObj ? g_parsed.blueObjZ : g_parsed.bz;
    if (!g_parsed.hasBlueObj && g_parsed.redCount > 0) {
        // Nudge slightly (up to 1.6 km) toward OPFOR from battlefield center, keeping >=3.4 km margin from map edge
        int dRx = std::clamp(g_parsed.redX - g_parsed.bx, -16, 16);
        int dRz = std::clamp(g_parsed.redZ - g_parsed.bz, -16, 16);
        objX = ClampGrid(g_parsed.bx + dRx);
        objZ = ClampGrid(g_parsed.bz + dRz);
    }
    // A native defensive objective can be right under the player. Place
    // the optional spoiling raid out toward the enemy instead.
    if (g_parsed.isBlueDefense && std::hypot(objX-g_parsed.blueX,objZ-g_parsed.blueZ)<18) {
        double dx=g_parsed.redX-g_parsed.blueX, dz=g_parsed.redZ-g_parsed.blueZ;
        double length=std::hypot(dx,dz);
        if (length<1) { dx=0; dz=-1; length=1; }
        objX=ClampGrid(g_parsed.blueX+int(std::lround(30*dx/length)));
        objZ=ClampGrid(g_parsed.blueZ+int(std::lround(30*dz/length)));
    }
    const bool lateCampaign = (snap.wins >= 4);
    const int shapeDur = ts.ShapingDuration();
    const bool hasAirbaseCtrl = (ts.airbaseControlTurns > 0);
    const int hardAirPol = HardAirPolicyFromTheater(ts);

    uint32_t seed = static_cast<uint32_t>(snap.wins * 31 + snap.losses * 17 + snap.elapsedHours * 7 +
                                          g_parsed.bx * 13 + g_parsed.bz * 29 + (++g_seqCounter) * 53);

    auto towns = LoadWorldTowns(gameRoot, g_parsed.world);
    auto worldTerr = LoadWorldTerrain(gameRoot, g_parsed.world);
    TownSite nearAirbase{}, nearSam{}, nearFob{}, nearInd{}, nearTown{}, nearMajorTown{}, nearBlueTown{};
    constexpr uint32_t kMajorTownMask = (1u << 1) | (1u << 2) | (1u << 5) | (1u << 8) | (1u << 9);
    constexpr uint32_t kAllTownMask   = kMajorTownMask | (1u << 3);
    bool hasAirbase    = FindNearestTownByMask(towns, &ts, objX, objZ, 130, 1u << 4, nearAirbase);
    bool hasSamSite    = FindNearestTownByMask(towns, &ts, objX, objZ, 110, 1u << 6, nearSam);
    bool hasFobSite    = FindNearestTownByMask(towns, &ts, objX, objZ, 110, 1u << 7, nearFob);
    bool hasIndSite    = FindNearestTownByMask(towns, &ts, objX, objZ, 110, 1u << 8, nearInd);
    bool hasMajorTown  = FindNearestTownByMask(towns, &ts, objX, objZ, 120, kMajorTownMask, nearMajorTown);
    bool hasTown       = hasMajorTown ? true : FindNearestTownByMask(towns, &ts, objX, objZ, 90, kAllTownMask, nearTown);
    if (hasMajorTown) nearTown = nearMajorTown;
    bool hasBlueTown   = FindNearestTownByMask(towns, &ts, g_parsed.blueX, g_parsed.blueZ, 95,
                                               kAllTownMask | (1u << 4) | (1u << 7), nearBlueTown);

    const bool enemyFuelShort = EnemyFuelShort(ts);
    const char* resTankName = enemyFuelShort
        ? "T-72M1"
        : (lateCampaign ? (IsDesertWorld(g_parsed.world) ? "T-80U" : "T-90E") : "T-72M1");
    const char* mlrsName = (lateCampaign || !IsDesertWorld(g_parsed.world)) ? "BM9A52 Smerch" : "BM-24 MLRS";

    g_board = DirectorBoardState{};
    g_board.ready = true;
    if (auto reason = ts.DefenseReason(snap,g_parsed.isBlueDefense,g_parsed.redBreakthrough)) {
        g_board.isDefense = true;
        std::snprintf(g_board.postureReason,sizeof g_board.postureReason,"%s",reason);
        LogPrintf("[DIRECTOR] Defense after %d battles (%s)\n",snap.totalBattles-ts.lastDefenseBattle,reason);
    }
    g_board.serviceBranch = snap.serviceBranch;
    std::snprintf(g_board.world, sizeof g_board.world, "%s", g_parsed.world.c_str());
    FillTheaterSummary(ts, g_board.theater);
    g_board.stockHelos = g_parsed.hasBlueHeli;
    g_board.stockJets = g_parsed.hasBlueFixedWing;
    g_board.stockRockets = g_parsed.hasBlueRockets;
    g_board.stockMortars = g_parsed.hasBlueMortars;
    auto& air = g_board.air;
    air.seed = snap.repairKey ^ (uint32_t(snap.totalBattles) * 0x27d4eb2du);
    air.wing = ts.wing;
    air.fuelShort = enemyFuelShort;
    air.runwayShort = air.natoPatrols = hasAirbaseCtrl;
    air.stockPid = g_parsed.firstRedAirPid;
    air.dark = g_parsed.wx >= 8 && g_parsed.wx <= 10;
    if (g_parsed.wx == 11) air.weather = FlightWeather::Storm;
    else if ((g_parsed.wx == 4 || g_parsed.wx == 5) && !IsDesertWorld(g_parsed.world))
        air.weather = FlightWeather::Overcast;
    UpdateAirfields(air);

    auto addOffer = [&](DirectorOpOffer o) {
        // Never drop mission objectives, SAM sites, FOBs or strongpoints inside dense forest (6/14) or lakes (7)!
        if (worldTerr.valid() && o.landmarkType != 4 && !worldTerr.isOpenSite(o.objGridX, o.objGridZ, 220.f)) {
            int baseX = (o.opKind == 6 || o.opKind == 9) ? g_parsed.blueX : objX;
            int baseZ = (o.opKind == 6 || o.opKind == 9) ? g_parsed.blueZ : objZ;
            int origGx = o.objGridX, origGz = o.objGridZ;
            bool moved = false;
            for (float radM : {220.f, 120.f}) {
                for (int r = 1; r <= 24 && !moved; ++r) {
                    for (int dz = -r; dz <= r && !moved; ++dz) {
                        for (int dx = -r; dx <= r && !moved; ++dx) {
                            if (std::abs(dx) != r && std::abs(dz) != r) continue;
                            int sx = (origGx + dx) - baseX;
                            int sz = (origGz + dz) - baseZ;
                            ClampShiftForBattle(g_parsed, baseX, baseZ, sx, sz);
                            int ngx = ClampGrid(baseX + sx), ngz = ClampGrid(baseZ + sz);
                            if (worldTerr.isOpenSite(ngx, ngz, radM)) {
                                o.shiftX = sx; o.shiftZ = sz;
                                o.objGridX = ngx; o.objGridZ = ngz;
                                o.landmarkGx = ngx; o.landmarkGz = ngz;
                                moved = true;
                            }
                        }
                    }
                }
                if (moved) break;
            }
            if (moved) {
                char oldTag[32], newTag[32];
                std::snprintf(oldTag, sizeof oldTag, "grid %d %d", origGx, origGz);
                std::snprintf(newTag, sizeof newTag, "grid %d %d", o.objGridX, o.objGridZ);
                std::string s(o.summary);
                size_t p = s.find(oldTag);
                if (p != std::string::npos) {
                    s.replace(p, std::strlen(oldTag), newTag);
                    std::snprintf(o.summary, sizeof o.summary, "%s", s.c_str());
                }
                LogPrintf("[DIRECTOR] Relocated %s objective off forest/water: (%d,%d) -> (%d,%d)\n",
                          o.posture, origGx, origGz, o.objGridX, o.objGridZ);
            }
        }
        if (air.weather == FlightWeather::Storm) {
            if (o.difficulty == OP_DIFF_HARD) o.airPolicy = AIR_POLICY_DENIED;
            std::snprintf(o.supportNote, sizeof o.supportNote, "Storm - all combat aircraft grounded");
        } else if (air.weather == FlightWeather::Overcast && o.airPolicy == AIR_POLICY_FULL) {
            o.airPolicy = AIR_POLICY_HELI_ONLY;
            std::snprintf(o.supportNote, sizeof o.supportNote, "Low cloud - helicopters only");
        }
        if (g_board.offerCount < 4) g_board.offers[g_board.offerCount++] = o;
    };

    // Helper: construct SEAD offer (used on both Attack and Defense spoiling raid)
    auto makeSeadOffer = [&]() -> DirectorOpOffer {
        DirectorOpOffer o{};
        o.opKind = 1;
        o.difficulty = OP_DIFF_MEDIUM;
        o.airPolicy = AIR_POLICY_STOCK;
        int sx = hasSamSite ? (nearSam.gx - objX) : 0;
        int sz = hasSamSite ? (nearSam.gz - objZ) : 0;
        ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
        o.shiftX = sx; o.shiftZ = sz;
        o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
        o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ; o.landmarkType = 6;
        o.needsLiveSite = !hasSamSite; o.liveSiteType = 6;
        std::snprintf(o.posture, sizeof o.posture, "SEAD");
        std::snprintf(o.title, sizeof o.title, "Destroy the SA-3 battery");
        std::snprintf(o.landmark, sizeof o.landmark, "SA-3 site");
        std::snprintf(o.hvts, sizeof o.hvts, "SA-3 launchers, P-15 radar, ZPU-23, BMP-2s, %s reserve", resTankName);
        std::snprintf(o.allies, sizeof o.allies, "%s", g_parsed.hasBlueArty ? "Assigned fire support" : "M109A6 artillery");
        std::snprintf(o.supportNote, sizeof o.supportNote, "Assigned fire support and M109A6 artillery");
        std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to clear the skies for %d battles. 60%% of targets lets helicopters in", shapeDur);
        std::snprintf(o.summary, sizeof o.summary,
                      "Destroy the SA-3 battery and radar at grid %d %d so NATO aircraft can support hard assaults.",
                      o.objGridX, o.objGridZ);
        return o;
    };

    // Helper: construct Deep Strike (SRBM/MLRS) offer
    auto makeDeepStrikeOffer = [&]() -> DirectorOpOffer {
        DirectorOpOffer o{};
        o.opKind = 2;
        o.difficulty = OP_DIFF_MEDIUM;
        o.airPolicy = AIR_POLICY_STOCK;
        int sx = hasFobSite ? (nearFob.gx - objX) : 0;
        int sz = hasFobSite ? (nearFob.gz - objZ) : 0;
        ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
        o.shiftX = sx; o.shiftZ = sz;
        o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
        o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ; o.landmarkType = 7;
        o.needsLiveSite = !hasFobSite; o.liveSiteType = 7;
        std::snprintf(o.posture, sizeof o.posture, "DEEP RAID");
        std::snprintf(o.title, sizeof o.title, "Destroy the missile depot");
        std::snprintf(o.landmark, sizeof o.landmark, "Missile depot");
        std::snprintf(o.hvts, sizeof o.hvts, "Missile launchers, %s, BMP-2s, ZPU-23, infantry", mlrsName);
        std::snprintf(o.allies, sizeof o.allies, "%s", g_parsed.hasBlueArty ? "Assigned fire support" : "M270 MLRS");
        std::snprintf(o.supportNote, sizeof o.supportNote, "Assigned fire support and M270 MLRS");
        std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to silence enemy artillery and delay reserves for %d battles", shapeDur);
        std::snprintf(o.summary, sizeof o.summary,
                      "Raid the missile and artillery depot at grid %d %d to stop barrages and slow counterattacks.",
                      o.objGridX, o.objGridZ);
        return o;
    };

    // Helper: construct Fuel & Industrial Interdiction offer
    auto makeFuelRaidOffer = [&]() -> DirectorOpOffer {
        DirectorOpOffer o{};
        o.opKind = 7;
        o.difficulty = OP_DIFF_MEDIUM;
        o.airPolicy = AIR_POLICY_STOCK;
        int sx = hasIndSite ? (nearInd.gx - objX) : 0;
        int sz = hasIndSite ? (nearInd.gz - objZ) : 0;
        ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
        o.shiftX = sx; o.shiftZ = sz;
        o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
        o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ; o.landmarkType = 8;
        o.needsLiveSite = !hasIndSite; o.liveSiteType = 8;
        std::snprintf(o.posture, sizeof o.posture, "INTERDICTION");
        std::snprintf(o.title, sizeof o.title, "Destroy the fuel depot");
        std::snprintf(o.landmark, sizeof o.landmark, "Fuel complex");
        std::snprintf(o.hvts, sizeof o.hvts, "Fuel and supply trucks, ZPU-23, infantry");
        std::snprintf(o.allies, sizeof o.allies, "%s", g_parsed.hasBlueArty ? "Assigned fire support" : "M109A6 artillery");
        std::snprintf(o.supportNote, sizeof o.supportNote, "Assigned fire support and DPICM artillery");
        std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win for weaker enemy armor and fewer flights for %d battles", shapeDur);
        std::snprintf(o.summary, sizeof o.summary,
                      "Destroy the fuel trucks and depot at grid %d %d to starve enemy tank units.",
                      o.objGridX, o.objGridZ);
        return o;
    };

    // [HARD] Decisive Breakthrough (Airfield Seizure / Coalition Spearhead / Urban Strongpoint)
    auto makeAssaultOffer = [&]() -> DirectorOpOffer {
        DirectorOpOffer o{};
        o.difficulty = OP_DIFF_HARD;
        o.airPolicy = hardAirPol;
        o.bonusFrontAdvance = true;

        bool pickCoalition = !hasAirbase && IsEuroOrGulfWorld(g_parsed.world) && ((seed & 1u) != 0);
        if (hasAirbase) {
            o.opKind = 3;
            int sx = nearAirbase.gx - objX, sz = nearAirbase.gz - objZ;
            ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
            o.shiftX = sx; o.shiftZ = sz;
            o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
            o.landmarkGx = nearAirbase.gx; o.landmarkGz = nearAirbase.gz; o.landmarkType = 4;
            std::snprintf(o.posture, sizeof o.posture, "BREAKTHROUGH");
            std::snprintf(o.title, sizeof o.title, "Seize the airfield");
            std::snprintf(o.landmark, sizeof o.landmark, "Airbase");
            std::snprintf(o.hvts, sizeof o.hvts, "Dug-in tanks, SA-3, ZSU-23, SA-13, infantry, %s counterattack", resTankName);
            std::snprintf(o.allies, sizeof o.allies, "%s",
                          hasAirbaseCtrl ? "M270 MLRS and close air support" : "Your task force");
            std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to advance the front and use the airbase for 3 battles");
            std::snprintf(o.summary, sizeof o.summary,
                          "Seize the airbase at grid %d %d. Expect dug-in air defense and a %s reserve.",
                          o.objGridX, o.objGridZ, resTankName);
        } else if (pickCoalition) {
            o.opKind = 5;
            o.useGermanCoalition = (ToLowerStr(g_parsed.world) == "poland" || ToLowerStr(g_parsed.world) == "mold") && ((seed & 2u) != 0);
            int sx = hasSamSite ? (nearSam.gx - objX) : 0;
            int sz = hasSamSite ? (nearSam.gz - objZ) : 0;
            ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
            o.shiftX = sx; o.shiftZ = sz;
            o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
            o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ; o.landmarkType = 6;
            o.needsLiveSite = !hasSamSite; o.liveSiteType = 6;
            std::snprintf(o.posture, sizeof o.posture, "COALITION");
            std::snprintf(o.title, sizeof o.title, "Coalition breakthrough");
            std::snprintf(o.landmark, sizeof o.landmark, "Fortified line");
            std::snprintf(o.hvts, sizeof o.hvts, "Enemy tanks, SA-3 launchers, P-15 radar, %s reserve", resTankName);
            std::snprintf(o.allies, sizeof o.allies, "%s",
                          o.useGermanCoalition ? "Leopard 2A5 and Marder II" : "Challenger II and Warrior II");
            std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to advance the front and suppress the SAMs for 2 battles");
            std::snprintf(o.summary, sizeof o.summary,
                          "Break the fortified line with %s at grid %d %d.",
                          o.useGermanCoalition ? "Leopard 2A5 and Marder II" : "Challenger II and Warrior II",
                          o.objGridX, o.objGridZ);
        } else {
            o.opKind = 4;
            int sx = hasTown ? (nearTown.gx - objX) : 0;
            int sz = hasTown ? (nearTown.gz - objZ) : 0;
            ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
            o.shiftX = sx; o.shiftZ = sz;
            o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
            o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ;
            o.landmarkType = hasTown ? nearTown.type : 7;
            // If no large city/town/oasis is nearby (only a tiny rural village or open ground),
            // fortify the objective with a live TOWN 7 FOB/Strongpoint complex so it's unmistakably fortified in 3D & map!
            if (!hasMajorTown) {
                o.needsLiveSite = true;
                o.liveSiteType = 7;
            }
            std::snprintf(o.posture, sizeof o.posture, "BREAKTHROUGH");
            std::snprintf(o.title, sizeof o.title, "Take the strongpoint");
            std::snprintf(o.landmark, sizeof o.landmark, "%s",
                          hasMajorTown ? TownTypeLabel(nearTown.type) : "Fortified depot");
            std::snprintf(o.hvts, sizeof o.hvts, "Dug-in tanks, BMP-3s, infantry, ZSU-23, SA-13, %s reserve", resTankName);
            std::snprintf(o.allies, sizeof o.allies, "%s", hasAirbaseCtrl ? "M270 MLRS" : "Your task force");
            std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to advance the front");
            std::snprintf(o.summary, sizeof o.summary,
                          "Take the %s at grid %d %d. Expect dug-in infantry and a %s counterattack.",
                          o.landmark, o.objGridX, o.objGridZ, resTankName);
        }
        std::snprintf(o.supportNote, sizeof o.supportNote, "%s", AirPolicySupportText(o.airPolicy, snap.serviceBranch, hasAirbaseCtrl));
        return o;
    };

    // Fortified Berm Line Defense
    auto makeHoldOffer = [&](int difficulty) -> DirectorOpOffer {
        DirectorOpOffer o{};
        o.opKind = 6;
        o.difficulty = difficulty;
        o.airPolicy = difficulty == OP_DIFF_HARD ? hardAirPol : AIR_POLICY_STOCK;
        o.bonusFrontAdvance = true;
        int sx = hasBlueTown ? (nearBlueTown.gx - g_parsed.blueX) : 0;
        int sz = hasBlueTown ? (nearBlueTown.gz - g_parsed.blueZ) : 0;
        ClampShiftForBattle(g_parsed, g_parsed.blueX, g_parsed.blueZ, sx, sz);
        o.shiftX = sx; o.shiftZ = sz;
        o.objGridX = ClampGrid(g_parsed.blueX + sx); o.objGridZ = ClampGrid(g_parsed.blueZ + sz);
        o.needsLiveSite = true; o.liveSiteType = 10;
        o.useGermanCoalition = (ToLowerStr(g_parsed.world) == "poland" || ToLowerStr(g_parsed.world) == "mold");
        std::snprintf(o.posture, sizeof o.posture, "DEFENSE");
        std::snprintf(o.title, sizeof o.title, "Hold the berm line");
        std::snprintf(o.landmark, sizeof o.landmark, "%s",
                      hasBlueTown ? TownTypeLabel(nearBlueTown.type) : "Berm line");
        std::snprintf(o.hvts, sizeof o.hvts, difficulty == OP_DIFF_EASY ? "%s breakthrough" : "%s breakthrough, %s", resTankName, mlrsName);
        std::snprintf(o.allies, sizeof o.allies, "%s",
                      IsEuroOrGulfWorld(g_parsed.world)
                          ? (o.useGermanCoalition ? "Leopard 2A5 and M109A6" : "Challenger II and M109A6")
                          : "M2A3 and M109A6");
        std::snprintf(o.supportNote, sizeof o.supportNote, "%s", AirPolicySupportText(o.airPolicy, snap.serviceBranch, hasAirbaseCtrl));
        std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win to stop the offensive and push back");
        std::snprintf(o.summary, sizeof o.summary,
                      "Hold the berms at grid %d %d against a %s breakthrough and %s fire.",
                      o.objGridX, o.objGridZ, resTankName, mlrsName);
        return o;
    };

    // Every mission kind on the Dynamic map needs its own offer, whatever board the stock battle asks for.
    // A Hold follows the difficulty of the campaign. The snapshot counts down from 0, Hard.
    const bool dynamicMissions = g_cfg.campaignMode == CAMPAIGN_DYNAMIC && snap.valid;
    const int holdLevel = OP_DIFF_HARD - std::clamp(snap.difficulty, 0, 2);

    if (!g_board.isDefense) {
        // ---- ATTACK / MANEUVER TURN: 4 Offers (Easy, SEAD, Depot/Fuel, Hard Breakthrough) ----

        // Slot 0: [EASY] Recon Probe / Convoy Ambush
        if (dynamicMissions) addOffer(makeHoldOffer(holdLevel));
        else {
            DirectorOpOffer o{};
            o.opKind = 8;
            o.difficulty = OP_DIFF_EASY;
            o.airPolicy = AIR_POLICY_STOCK;
            bool snapEasyTown = hasTown && (std::abs(nearTown.gx - objX) <= 65 && std::abs(nearTown.gz - objZ) <= 65);
            int sx = snapEasyTown ? (nearTown.gx - objX) : 0;
            int sz = snapEasyTown ? (nearTown.gz - objZ) : 0;
            ClampShiftForBattle(g_parsed, objX, objZ, sx, sz);
            o.shiftX = sx; o.shiftZ = sz;
            o.objGridX = ClampGrid(objX + sx); o.objGridZ = ClampGrid(objZ + sz);
            o.landmarkGx = o.objGridX; o.landmarkGz = o.objGridZ;
            o.landmarkType = snapEasyTown ? nearTown.type : 0;
            std::snprintf(o.posture, sizeof o.posture, "AMBUSH");
            std::snprintf(o.title, sizeof o.title, "Ambush the supply convoy");
            std::snprintf(o.landmark, sizeof o.landmark, "%s", snapEasyTown ? TownTypeLabel(nearTown.type) : "Supply route");
            std::snprintf(o.hvts, sizeof o.hvts, "Supply and fuel trucks on the move, BRDMs, light escort");
            std::snprintf(o.allies, sizeof o.allies, "Your task force");
            std::snprintf(o.supportNote, sizeof o.supportNote, "Assigned fire support. No enemy aircraft or rockets");
            std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win for a recon UAV and a lighter garrison next battle");
            std::snprintf(o.summary, sizeof o.summary,
                          "Ambush a lightly escorted supply column near grid %d %d.",
                          o.objGridX, o.objGridZ);
            addOffer(o);
        }

        // Slot 1: [MEDIUM] SEAD: SA-3 SAM Site Strike
        addOffer(makeSeadOffer());

        // Slot 2: [MEDIUM] Deep Strike (Arty/MLRS) OR Fuel/Industrial Interdiction
        bool pickFuel = (ts.artyDisruptedTurns > 0 && ts.fuelDegradedTurns == 0) ||
                        (ts.artyDisruptedTurns == 0 && ts.fuelDegradedTurns == 0 && (seed % 3u == 0u));
        addOffer(pickFuel ? makeFuelRaidOffer() : makeDeepStrikeOffer());

        // Slot 3: [HARD] Decisive Breakthrough
        addOffer(makeAssaultOffer());

        // Smart default selection: SEAD if IADS is Active; Hard Breakthrough if IADS is Suppressed/Degraded!
        if (ts.iadsStatus == IADS_ACTIVE) {
            g_board.selectedIdx = 1; // SEAD
        } else {
            g_board.selectedIdx = g_board.offerCount - 1; // Hard Breakthrough!
        }
    } else {
        // ---- DEFENSE TURN: 3 Offers (Easy/Delay, Medium Spoiling Raid, Hard Fortified Defense) ----

        // Slot 0: [EASY] Fighting Delay / Recon Screen
        if (dynamicMissions) addOffer(makeAssaultOffer());
        else {
            DirectorOpOffer o{};
            o.opKind = 9;
            o.difficulty = OP_DIFF_EASY;
            o.airPolicy = AIR_POLICY_STOCK;
            o.objGridX = g_parsed.blueX; o.objGridZ = g_parsed.blueZ;
            std::snprintf(o.posture, sizeof o.posture, "DELAY");
            std::snprintf(o.title, sizeof o.title, "Delay the advance guard");
            std::snprintf(o.landmark, sizeof o.landmark, "%s", hasBlueTown ? TownTypeLabel(nearBlueTown.type) : "Screen line");
            std::snprintf(o.hvts, sizeof o.hvts, "Recon and light mechanized units");
            std::snprintf(o.allies, sizeof o.allies, "Your task force");
            std::snprintf(o.supportNote, sizeof o.supportNote, "Assigned fire support. No enemy aircraft or rockets");
            std::snprintf(o.rewardNote, sizeof o.rewardNote, "Win for a recon UAV next battle");
            std::snprintf(o.summary, sizeof o.summary,
                          "Delay the enemy advance guard around grid %d %d.",
                          o.objGridX, o.objGridZ);
            addOffer(o);
        }

        // Slot 1: [MEDIUM] Spoiling Raid (SEAD if IADS Active, else SRBM/MLRS Depot)
        auto raid=(ts.iadsStatus == IADS_ACTIVE) ? makeSeadOffer() : makeDeepStrikeOffer();
        std::snprintf(raid.posture,sizeof raid.posture,"SPOILING RAID");
        addOffer(raid);

        // Slot 2: Fortified Berm Line Defense
        addOffer(makeHoldOffer(dynamicMissions ? holdLevel : OP_DIFF_HARD));

        g_board.selectedIdx = 2; // Default to Fortified Defense
    }

    // Populate preview g_activeOp with currently selected offer so sidebar reflects it immediately
    if (g_board.offerCount > 0) {
        const DirectorOpOffer& sel = g_board.offers[g_board.selectedIdx];
        g_activeOp = DirectorOpInfo{};
        g_activeOp.active = true;
        g_activeOp.opKind = sel.opKind;
        g_activeOp.difficulty = sel.difficulty;
        g_activeOp.airPolicy = sel.airPolicy;
        std::snprintf(g_activeOp.posture, sizeof g_activeOp.posture, "%s", sel.posture);
        std::snprintf(g_activeOp.title, sizeof g_activeOp.title, "%s", sel.title);
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s", sel.landmark);
        std::snprintf(g_activeOp.hvts, sizeof g_activeOp.hvts, "%s", sel.hvts);
        std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "%s", sel.allies);
    SyncRequisitionSummaryLocked();
        std::snprintf(g_activeOp.supportNote, sizeof g_activeOp.supportNote, "%s", sel.supportNote);
        std::snprintf(g_activeOp.rewardNote, sizeof g_activeOp.rewardNote, "%s", sel.rewardNote);
        std::snprintf(g_activeOp.summary, sizeof g_activeOp.summary, "%s", sel.summary);
        std::snprintf(g_activeOp.world, sizeof g_activeOp.world, "%s", g_parsed.world.c_str());
        g_activeOp.objGridX = sel.objGridX;
        g_activeOp.objGridZ = sel.objGridZ;

        // Initialize weighted Task Force Requisition budget & default balanced preset for the selected offer
        g_board.useStockAllies = false;
        g_board.reqBudget = (sel.opKind == 5) ? 8
                          : (sel.difficulty == OP_DIFF_EASY) ? 3
                          : (sel.difficulty == OP_DIFF_MEDIUM) ? 5 : 7;
        // Default balanced preset applied cleanly via helper below
    }

    // Apply default balanced Task Force preset (0) now that board & activeOp are populated
    if (g_board.offerCount > 0) {
        LeaveCriticalSection(&g_dirLock);
        CampaignDirectorApplyRequisitionPreset(0);
        EnterCriticalSection(&g_dirLock);
    }

    LogPrintf("[DIRECTOR] Prepared %d ops on %s (%s) | IADS=%d(%dt) ARTY=%dt FUEL=%dt AB=%dt | default=#%d (%s)\n",
              g_board.offerCount, g_parsed.world.c_str(), g_board.isDefense ? "DEFEND" : "ATTACK",
              ts.iadsStatus, ts.iadsTurns, ts.artyDisruptedTurns, ts.fuelDegradedTurns, ts.airbaseControlTurns,
              g_board.selectedIdx, g_board.offers[g_board.selectedIdx].title);
    return true;
}

// ==================== Phase B: Synthesize Final battle.txt from Selected Offer + Theater State ====================

static uint64_t HvtMaskForOp(int opKind, char* labelOut, size_t labelCap) {
    if (opKind == 1 || opKind == 5) {
        std::snprintf(labelOut, labelCap, "SA-3 launchers and radar");
        return (1ULL << 24) | (1ULL << 25);
    }
    if (opKind == 2) {
        std::snprintf(labelOut, labelCap, "Missile and rocket launchers");
        return (1ULL << 46) | (1ULL << 47) | (1ULL << 48);
    }
    if (opKind == 7 || opKind == 8) {
        std::snprintf(labelOut, labelCap, "Fuel and supply trucks");
        return (1ULL << 42) | (1ULL << 43);
    }
    labelOut[0] = '\0';
    return 0ULL;
}

// Numbered objectives. Normally the main one and a second site nearby. A hard attack starts
// with the bunkers on the approach, or gets a third site when there are none.
static std::vector<landmarks::Landmark> LoadLandmarks(const std::string& gameRoot, const std::string& world) {
    std::string path;
    if (!(g_cfg.enableMods && VfsResolvePath("World\\" + world + "\\landmarks.txt", path)))
        path = gameRoot + "\\World\\" + world + "\\landmarks.txt";
    return landmarks::loadFile(path);
}

// Every real place a goal can stand on: the landmarks, then the unnamed sites of the map.
static std::vector<objectives::Candidate> PlacesOnMap(const std::vector<landmarks::Landmark>& marks, const std::vector<TownSite>& towns) {
    using namespace objectives;
    std::vector<Candidate> out;
    for (const auto& m : marks) {
        static constexpr struct { const char* kind; int type; } kinds[] = {
            {"city", City}, {"town", Village}, {"crossing", Checkpoint}, {"airbase", Airfield}, {"sam", Sam},
            {"depot", Depot}, {"industrial", Fuel}, {"ridge", Berms}};
        int type = Position;
        for (const auto& k : kinds) if (!std::strcmp(m.kind, k.kind)) type = k.type;
        out.push_back({type, m.gx, m.gz, m.name});
    }
    for (const auto& t : towns) {
        bool named = false;
        for (const auto& m : marks) named |= std::hypot(float(m.gx - t.gx), float(m.gz - t.gz)) < 8;
        if (!named) out.push_back({t.type, t.gx, t.gz, ""});
    }
    return out;
}
static bool MilitarySite(int type) {
    return type == objectives::Airfield || type == objectives::Sam || type == objectives::Depot || type == objectives::Fuel;
}

// A spot beside the start of a battle, `right` and `back` grid squares from it as the player faces.
static std::pair<int, int> BesideStart(const BattleLayoutPreview& L, float right, float back) {
    const float h = L.blueHdgDeg / 57.29577951f, dx = -std::sin(h), dz = -std::cos(h);
    return {L.blueGridX + int(std::lround(-dz * right - dx * back)), L.blueGridZ + int(std::lround(dx * right - dz * back))};
}
// Allies on a hold stand beside the player and a little to the rear, never out in front.
static constexpr float kHoldAllies[3][2] = {{4, 2}, {-4, 2}, {0, 4}};

// The ground of the battle as the game shapes it, hills and all.
struct BattleGround {
    std::vector<int> heights;
    float x0 = 0, z0 = 0;
    float at(float x, float z) const { return heights.empty() ? 0.f : relief::at(heights.data(), x - x0, z - z0); }
};
static BattleGround LoadBattleGround(const std::string& gameRoot, const std::string& world, int boxX, int boxZ) {
    const auto raw = LoadWorldHeights(gameRoot, world);
    const auto types = LoadWorldTerrain(gameRoot, world);
    if (raw.empty() || !types.valid()) return {};
    BattleGround out;
    out.heights.resize(relief::kVerts * relief::kVerts);
    std::vector<int> terrain(relief::kGrid * relief::kGrid * 2);
    const int ox = relief::firstTile(boxX), oz = relief::firstTile(boxZ);
    for (int z = 0; z < relief::kGrid; ++z) for (int x = 0; x < relief::kGrid; ++x) {
        const int from = (oz + z) * 256 + ox + x;
        out.heights[z * relief::kVerts + x] = int(raw[from]) * relief::kStep;
        for (int k = 0; k < 2; ++k) terrain[(z * relief::kGrid + x) * 2 + k] = types.data[from * 2 + k];
    }
    out.x0 = ox * relief::kTileM; out.z0 = oz * relief::kTileM;
    relief::closeEdge(out.heights.data());
    if (g_cfg.terrainRelief > 0)
        relief::shape(out.heights.data(), terrain.data(), out.x0, out.z0, std::min(g_cfg.terrainRelief, 2));
    return out;
}

// Whether the player or an ally at the start of a hold has a clear view of this place over the ground.
// The player also counts from a little way ahead and to the sides.
static bool SeenFromLine(const BattleLayoutPreview& L, const BattleGround& ground, int x, int z, float height = 2.5f) {
    constexpr float eye = 2.5f;
    const float x1 = x * 100.f, z1 = z * 100.f, end = ground.at(x1, z1) + height;
    auto seen = [&](std::pair<int, int> from) {
        const float x0 = from.first * 100.f, z0 = from.second * 100.f, start = ground.at(x0, z0) + eye;
        for (int i = 1; i < 60; ++i) {
            const float t = i / 60.f;
            if (ground.at(x0 + (x1 - x0) * t, z0 + (z1 - z0) * t) > start + (end - start) * t) return false;
        }
        return true;
    };
    static constexpr float kNear[4][2] = {{0, 0}, {0, -2}, {2, 0}, {-2, 0}};
    for (const auto& a : kNear) if (seen(BesideStart(L, a[0], a[1]))) return true;
    for (const auto& a : kHoldAllies) if (seen(BesideStart(L, a[0], a[1]))) return true;
    return false;
}

// Ground for a platoon beside a place ahead of the line: off a runway and out of the buildings. It stands
// behind a rise at any range, because an Abrams hits at 4 km and the battle must not open with a duel.
// Where the ground hides nothing it stands as far off as it can.
static bool FindOutpost(const BattleLayoutPreview& L, const objectives::Candidate& place, const WorldTerrainMap& terrain,
                        const std::vector<TownSite>& towns, const BattleGround& ground, strongpoint::Dug& d,
                        const strongpoint::Dug* other = nullptr, bool* inView = nullptr) {
    float best = 1e9f;
    for (int u = -9; u <= 9; ++u) for (int v = -9; v <= 9; ++v) {
        const int x = place.gx + u, z = place.gz + v;
        const float ring = std::hypot(float(u), float(v)), range = std::hypot(float(x - L.blueGridX), float(z - L.blueGridZ));
        if (ring < (place.type == objectives::Airfield ? 6 : 3) || ring > 9 || range < 20 ||
            std::abs(x - L.bfGridX) > 38 || std::abs(z - L.bfGridZ) > 38 || !FacesLine(L, x, z) ||
            ClampGrid(x) != x || ClampGrid(z) != z || !terrain.isOpenSite(x, z, 120.f)) continue;
        bool clear = true;
        for (const auto& t : towns) clear &= std::hypot(float(t.gx - x), float(t.gz - z)) >= (t.type == 4 ? 6 : 3);
        // A second platoon stands well apart from the first.
        const float apart = other ? std::hypot(x - other->x / 100, z - other->z / 100) : 0;
        if (!clear || (other && apart < 4)) continue;
        // The vehicles stand up to 100 m from the middle, and a crest that only just hides them does not last.
        const bool seen = SeenFromLine(L, ground, x, z);
        const int edges = SeenFromLine(L, ground, x - 1, z) + SeenFromLine(L, ground, x + 1, z) +
                          SeenFromLine(L, ground, x, z - 1) + SeenFromLine(L, ground, x, z + 1);
        const float score = (seen ? 200.f : SeenFromLine(L, ground, x, z, 7) ? 30.f : 0.f) + edges * 25.f - std::min(range, seen ? 60.f : 35.f) * 2 +
                            ring * .5f - std::min(apart, 12.f) * .5f + (other && apart < 5 ? 20.f : 0.f) +
                            (range < 24 ? 60.f : 0.f); // or our own line would wake it at once, openFireRange
        if (score >= best) continue;
        best = score;
        if (inView) *inView = seen;
        d.x = x * 100.f; d.z = z * 100.f;
        d.fx = (L.blueGridX - x) / range; d.fz = (L.blueGridZ - z) / range;
    }
    return best < 1e9f;
}

// On a hold one place ahead of the line is in enemy hands, with a platoon dug in beside it.
// It is an optional second objective. An airfield, SAM site or depot goes before a village.
static void PlanHoldGoals(BattleLayoutPreview& L, const DirectorOpOffer& sel, const dynamic::ActiveMission& mission,
                          const std::string& gameRoot, const std::string& world) {
    using namespace objectives;
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    const TheaterSlot& theater = g_theaterStore.SyncForCampaign(snap);
    const auto terrain = LoadWorldTerrain(gameRoot, world);
    const auto towns = LoadWorldTowns(gameRoot, world);
    const auto marks = LoadLandmarks(gameRoot, world);
    const auto ground = LoadBattleGround(gameRoot, world, L.bfGridX, L.bfGridZ);
    const float dx = -std::sin(L.blueHdgDeg / 57.29577951f), dz = -std::cos(L.blueHdgDeg / 57.29577951f);
    Candidate place;
    strongpoint::Dug d;
    float top = -1e9f;
    for (const auto& c : PlacesOnMap(marks, towns)) {
        const float gx = float(c.gx - L.blueGridX), gz = float(c.gz - L.blueGridZ), range = std::hypot(gx, gz);
        if (std::abs(c.gx - L.bfGridX) > 38 || std::abs(c.gz - L.bfGridZ) > 38 || !FacesLine(L, c.gx, c.gz) ||
            (c.type && theater.IsSiteCleared(c.gx, c.gz, c.type))) continue;
        float score = (c.type == Airfield ? 40.f : MilitarySite(c.type) ? 30.f : 0.f) + (c.name[0] ? 18.f : 0.f) +
                            (gx * dx + gz * dz) / range * 14.f - std::abs(range - 28) * .8f;
        strongpoint::Dug spot;
        bool inView = false;
        if (score <= top || !FindOutpost(L, c, terrain, towns, ground, spot, nullptr, &inView)) continue;
        // Better a lesser place with a hidden garrison than an airfield under the guns from the start.
        if (inView) score -= 60;
        if (score <= top) continue;
        top = score; place = c; d = spot;
    }
    if (top <= -1e9f) return;
    d.pid = sel.difficulty == OP_DIFF_EASY ? 45 : GarrisonTankPid(snap.wins >= 4, IsDesertWorld(world), EnemyFuelShort(theater));
    d.tanks = d.pid != 45;
    d.vehicles = d.pid == 39 || d.pid == 41 ? 4 : 3;
    d.bays = d.vehicles;
    d.nets = sel.difficulty == OP_DIFF_HARD ? d.vehicles : 0;
    L.line.dug[0] = d;
    L.line.dugCount = 1;
    auto& p = L.goals;
    p.count = 2;
    p.hold = true;
    p.goals[0].kind = Kind::Main;
    p.goals[0].gx = L.objGridX; p.goals[0].gz = L.objGridZ;
    p.goals[0].type = L.siteType;
    std::snprintf(p.goals[0].name, sizeof p.goals[0].name, "%s", mission.sectorName[0] ? mission.sectorName : "the line");
    p.goals[1].kind = Kind::Site;
    p.goals[1].gx = place.gx; p.goals[1].gz = place.gz;
    p.goals[1].type = place.type;
    std::snprintf(p.goals[1].name, sizeof p.goals[1].name, "%s", place.name[0] ? place.name : siteName(place.type));
}

static objectives::Plan PlanObjectives(const ParsedBattle& pb, const BattleLayoutPreview& L, const DirectorOpOffer& sel,
                                       const dynamic::ActiveMission* dynM, const std::string& gameRoot) {
    if (L.defending || L.effectiveOpKind == 8) return {};
    using namespace objectives;
    Request r;
    r.blueX = L.blueGridX; r.blueZ = L.blueGridZ;
    r.objX = L.objGridX;   r.objZ = L.objGridZ;
    r.boxX = L.bfGridX;    r.boxZ = L.bfGridZ;
    const bool hard = sel.difficulty >= OP_DIFF_HARD;
    r.bunkers = hard && L.line.count && !L.line.friendly;
    for (int i = 0; r.bunkers && i < L.line.count; ++i) {
        r.bunkerX += strongpoint::cell(L.line.posts[i].x) / L.line.count;
        r.bunkerZ += strongpoint::cell(L.line.posts[i].z) / L.line.count;
    }
    r.extras = hard && !r.bunkers ? 2 : 1;
    r.mainName = dynM && dynM->sectorName[0] ? dynM->sectorName : sel.landmark;
    // Sites that hold the same vehicles as the main targets would confuse their count.
    switch (L.effectiveOpKind) {
        case 1: r.mainType = Sam;      r.avoid = 1u << Sam; break;
        case 2: r.mainType = Depot;    r.avoid = 1u << Depot; break;
        case 3: r.mainType = Airfield; r.avoid = 1u << Airfield; break;
        case 5: r.mainType = L.siteType; r.avoid = 1u << Sam; break;
        case 7: r.mainType = Fuel;     r.avoid = 1u << Fuel | 1u << Depot; break;
        default: r.mainType = L.siteType; break;
    }
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    const TheaterSlot& theater = g_theaterStore.SyncForCampaign(snap);
    const auto terrain = LoadWorldTerrain(gameRoot, pb.world);
    const auto marks = LoadLandmarks(gameRoot, pb.world);
    std::vector<Candidate> sites;
    auto consider = [&](int type, int gx, int gz, const char* name) {
        if (std::hypot(float(gx - r.objX), float(gz - r.objZ)) > 50) return;
        if (ClampGrid(gx) != gx || ClampGrid(gz) != gz || !terrain.isOpenSite(gx, gz, 100.f)) return;
        if (type && theater.IsSiteCleared(gx, gz, type)) return;
        sites.push_back({type, gx, gz, name});
    };
    for (const auto& c : PlacesOnMap(marks, LoadWorldTowns(gameRoot, pb.world))) consider(c.type, c.gx, c.gz, c.name);
    // The LAN orders check needs a battle with an ammunition truck.
    if (campaign_worker::orders()) for (int k = 0; k < 16; ++k)
        consider(Position, r.objX + int(25 * std::cos(k * .3927f)), r.objZ + int(25 * std::sin(k * .3927f)), "");
    return objectives::plan(r, sites);
}

static bool ComputeBattleLayout(const ParsedBattle& pb, const DirectorOpOffer& sel,
                                bool isDefenseBoard, const dynamic::ActiveMission* dynM,
                                const std::string& gameRoot, BattleLayoutPreview& out) {
    out = BattleLayoutPreview{};
    if (!pb.valid) return false;
    int shiftX = sel.shiftX;
    int shiftZ = sel.shiftZ;
    int finalObjX = sel.objGridX;
    int finalObjZ = sel.objGridZ;
    const bool hasDyn = (dynM != nullptr && dynM->gx > 0 && dynM->gz > 0);
    if (hasDyn) {
        int relShiftX = dynM->gx - pb.bx;
        int relShiftZ = dynM->gz - pb.bz;
        ClampShiftForBattle(pb, pb.bx, pb.bz, relShiftX, relShiftZ);
        auto relTerr = LoadWorldTerrain(gameRoot, pb.world);
        int candObjX = ClampGrid(pb.bx + relShiftX);
        int candObjZ = ClampGrid(pb.bz + relShiftZ);
        if (relTerr.valid() && !relTerr.isOpenSite(candObjX, candObjZ, 220.f)) {
            bool moved = false;
            for (int r = 1; r <= 24 && !moved; ++r) {
                for (int dz = -r; dz <= r && !moved; ++dz) {
                    for (int dx = -r; dx <= r && !moved; ++dx) {
                        if (std::abs(dx) != r && std::abs(dz) != r) continue;
                        int nx = ClampGrid(candObjX + dx), nz = ClampGrid(candObjZ + dz);
                        if (relTerr.isOpenSite(nx, nz, 180.f)) {
                            relShiftX = nx - pb.bx;
                            relShiftZ = nz - pb.bz;
                            ClampShiftForBattle(pb, pb.bx, pb.bz, relShiftX, relShiftZ);
                            candObjX = ClampGrid(pb.bx + relShiftX);
                            candObjZ = ClampGrid(pb.bz + relShiftZ);
                            moved = true;
                        }
                    }
                }
            }
        }
        shiftX = relShiftX;
        shiftZ = relShiftZ;
        finalObjX = candObjX;
        finalObjZ = candObjZ;
        if (Defending(sel, dynM)) {
            // Hold the sector itself: a line in the open just ahead of it, between it and the enemy.
            const auto towns = LoadWorldTowns(gameRoot, pb.world);
            const auto heights = LoadWorldHeights(gameRoot, pb.world);
            float tx = float(pb.redX - pb.blueX), tz = float(pb.redZ - pb.blueZ), tl = std::hypot(tx, tz);
            if (tl < 1) { tx = 0; tz = -1; tl = 1; }
            tx /= tl; tz /= tl;
            float best = -1e9f;
            int lineX = finalObjX, lineZ = finalObjZ;
            for (int ahead = 3; ahead <= 8; ++ahead) for (int side = -4; side <= 4; ++side) {
                const int x = finalObjX + int(std::lround(tx * ahead + tz * side));
                const int z = finalObjZ + int(std::lround(tz * ahead - tx * side));
                if (ClampGrid(x) != x || ClampGrid(z) != z) continue;
                float score = HeightAt(heights, x * 100.f, z * 100.f) * .5f - std::abs(ahead - 6) - std::abs(side) * .5f;
                if (!relTerr.isOpenSite(x, z, 180.f)) score -= 30;
                for (const auto& t : towns)
                    if (std::hypot(float(t.gx - x), float(t.gz - z)) < (t.type == 4 ? 7.f : 3.f)) score -= 15;
                if (score > best) { best = score; lineX = x; lineZ = z; }
            }
            shiftX = lineX - pb.blueX;
            shiftZ = lineZ - pb.blueZ;
        }
    }

    const int finalBlueX = ClampGrid(pb.blueX + shiftX);
    const int finalBlueZ = ClampGrid(pb.blueZ + shiftZ);
    const int finalRedX  = ClampGrid(pb.redX + shiftX);
    const int finalRedZ  = ClampGrid(pb.redZ + shiftZ);
    const bool defending = Defending(sel, dynM);
    const bool defensiveOffer = sel.opKind == 6 || sel.opKind == 9;
    int effectiveOpKind = defending == defensiveOffer ? sel.opKind : defending ? 6 : 4;
    // The stock objective may be hundreds of grid squares from the actual sector.
    // Only a seizure at an airfield can earn airbase control.
    if (hasDyn && !defending && (sel.opKind == 3 || sel.opKind == 4 || sel.opKind == 5)) {
        if (dynM->sectorKind == uint8_t(dynamic::SectorKind::Airfield) && dynM->opKind == 3)
            effectiveOpKind = 3;
        else if (sel.opKind == 3)
            effectiveOpKind = 4;
    }
    const bool spoiling = isDefenseBoard && !defending;

    float dirX = float((defending ? finalRedX : finalObjX) - finalBlueX);
    float dirZ = float((defending ? finalRedZ : finalObjZ) - finalBlueZ);
    float dirL = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (dirL < 1.0f) { dirX = 0.0f; dirZ = -1.0f; dirL = 1.0f; }
    dirX /= dirL; dirZ /= dirL;

    const int finalBfX = ClampGrid(defending ? finalBlueX + int(std::lround(dirX * kHoldBox)) : (finalBlueX + finalObjX) / 2);
    const int finalBfZ = ClampGrid(defending ? finalBlueZ + int(std::lround(dirZ * kHoldBox)) : (finalBlueZ + finalObjZ) / 2);
    const int attackHeading = HeadingTo(-dirX, -dirZ);
    const int blueHeading   = HeadingTo(dirX, dirZ);

    out.valid = true;
    out.defending = defending;
    out.spoiling = spoiling;
    out.effectiveOpKind = effectiveOpKind;
    out.shiftX = shiftX;
    out.shiftZ = shiftZ;
    out.bfGridX = finalBfX;
    out.bfGridZ = finalBfZ;
    out.objGridX = finalObjX;
    out.objGridZ = finalObjZ;
    out.blueGridX = finalBlueX;
    out.blueGridZ = finalBlueZ;
    out.blueHdgDeg = blueHeading;
    out.redGridX = finalRedX;
    out.redGridZ = finalRedZ;
    out.attackHdgDeg = attackHeading;
    auto resolveLiveSite = [&]() -> int {
        if (defending) return (effectiveOpKind == 6) ? 10 : 0;
        if (effectiveOpKind == 3) return 0; // existing runway
        if (sel.needsLiveSite && sel.liveSiteType > 0) return sel.liveSiteType;
        if (hasDyn) {
            auto sk = static_cast<dynamic::SectorKind>(dynM->sectorKind);
            if (sk == dynamic::SectorKind::Depot) return 7;    // Fortified Supply Depot right on objective
            if (sk == dynamic::SectorKind::Ridge || sk == dynamic::SectorKind::Crossing)
                return 10; // Fortified enemy hull-down berm line + command tent on ridge/junction
        }
        return 0;
    };
    out.siteType = resolveLiveSite();
    out.line = PlanStrongpoints(pb, out, sel.difficulty, sel.opKind, hasDyn ? dynM : nullptr, gameRoot);
    out.goals = PlanObjectives(pb, out, sel, hasDyn ? dynM : nullptr, gameRoot);
    std::snprintf(out.world, sizeof out.world, "%s", pb.world.c_str());
    if (defending && hasDyn && effectiveOpKind != 8) PlanHoldGoals(out, sel, *dynM, gameRoot, pb.world);
    if (dynM) {
        std::snprintf(out.sectorName, sizeof out.sectorName, "%s", dynM->sectorName);
        std::snprintf(out.enemyFormation, sizeof out.enemyFormation, "%s", dynM->redName);
    }
    return true;
}

// Leaves the mortars and one 155 mm battery. The rest is for sale (dynamic::spending::sellsSupport).
static void KeepBasicSupport(ParsedBattle& b) {
    bool guns = false;
    b.lines.erase(std::remove_if(b.lines.begin(), b.lines.end(), [&](const std::string& l) {
        int pid = 0;
        if (std::sscanf(l.c_str(), "SUPPORT: %d", &pid) != 1) return false;
        if (pid == 85 || pid == 86) return std::exchange(guns, true);
        return pid == 87 || pid == 88 || IsBlueHeliSupport(pid);
    }), b.lines.end());
    b.hasBlueArty = guns;
    b.hasBlueHeli = b.hasBlueRockets = false;
}
// What the player reads about it, with what was bought.
static std::string SupportText(const DirectorOpOffer& o, int bought) {
    using namespace dynamic::spending;
    const bool helos = (bought & AirCover) && g_board.coverAdds(o, true) == 1;
    std::string s = g_board.basicSupport(o);
    if (helos) s += ", attack helicopters";
    if (bought & Rockets) s += ", rocket launchers";
    return s;
}

static bool GenerateEnhancedBattleLocked(const std::string& origPath, const std::string& gameRoot) {
    objectives::planned = {};
    g_pendingSite = DynamicSiteReq{};
    g_bermAxis = {};
    g_hvtUnitMask = 0;
    g_hvtStatus = DirectorHvtStatus{};
    g_loggedHvtAudit = false;
    g_hasActiveOffer = false;

    if (!g_board.ready || !g_parsed.valid) {
        std::string srcPath = origPath;
        if (!FileExistsA(srcPath)) srcPath = gameRoot + "\\Game\\battle.txt";
        if (!PrepareBoardLocked(srcPath, gameRoot)) return false;
    }
    if (!g_board.ready || g_board.offerCount <= 0) return false;

    int selIdx = std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1);
    DirectorOpOffer sel = g_board.offers[selIdx];

    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    TheaterSlot& ts = g_theaterStore.SyncForCampaign(snap);
    const bool lateCampaign = (snap.wins >= 4);
    const bool fuelDegraded = EnemyFuelShort(ts);
    const bool artyDisrupted = (ts.artyDisruptedTurns > 0);
    const bool hasAirbaseCtrl = (ts.airbaseControlTurns > 0);
    const bool hasReconIntel = (ts.reconIntelTurns > 0);

    dynamic::ActiveMission dynMission{};
    const bool hasDynMission = (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) && dynamic::activeMission(dynMission);
    const bool finalBattle = hasDynMission && dynMission.finale;
    if (finalBattle && sel.difficulty == OP_DIFF_HARD) {
        const bool storm = g_board.air.weather == FlightWeather::Storm;
        sel.airPolicy = finalBattleAir(sel.airPolicy, storm);
        std::snprintf(sel.supportNote, sizeof sel.supportNote, "%s", finalBattleSupport(sel.airPolicy, storm));
    }
    g_activeOffer = sel;
    ParsedBattle battle = AimBattle(g_parsed, sel, hasDynMission ? &dynMission : nullptr, gameRoot);
    const bool sold = hasDynMission && dynamic::spending::sellsSupport(sel.difficulty, finalBattle);
    if (sold) KeepBasicSupport(battle);
    BattleLayoutPreview layout{};
    ComputeBattleLayout(battle, sel, g_board.isDefense, hasDynMission ? &dynMission : nullptr, gameRoot, layout);
    const int shiftX     = layout.shiftX;
    const int shiftZ     = layout.shiftZ;
    const int finalObjX  = layout.objGridX;
    const int finalObjZ  = layout.objGridZ;
    if (hasDynMission && dynMission.gx > 0 && dynMission.gz > 0) {
        g_activeOffer.shiftX = shiftX;
        g_activeOffer.shiftZ = shiftZ;
        g_activeOffer.objGridX = finalObjX;
        g_activeOffer.objGridZ = finalObjZ;
        g_activeOffer.landmarkGx = finalObjX;
        g_activeOffer.landmarkGz = finalObjZ;
        LogPrintf("[DIRECTOR] Dynamic sector relocate: %s (front=%d) target=(%d,%d) shift=(%+d,%+d) -> obj=(%d,%d)\n",
                  dynMission.sectorName, dynMission.front, dynMission.gx, dynMission.gz,
                  shiftX, shiftZ, finalObjX, finalObjZ);
    }
    const int finalBlueX = layout.blueGridX;
    const int finalBlueZ = layout.blueGridZ;
    const int finalRedX  = layout.redGridX;
    const int finalRedZ  = layout.redGridZ;
    const bool defending = layout.defending;
    const int effectiveOpKind = layout.effectiveOpKind;
    // Resolve the after-action from the operation actually fought.
    g_activeOffer.opKind = effectiveOpKind;
    if (effectiveOpKind != sel.opKind) {
        g_activeOffer.landmarkType = effectiveOpKind == 3 ? 4 : layout.siteType;
        std::snprintf(g_activeOffer.rewardNote, sizeof g_activeOffer.rewardNote, "%s",
                      effectiveOpKind == 3 ? "Win to use the airbase for 3 battles" : "Win to advance the front");
        std::snprintf(g_activeOffer.hvts, sizeof g_activeOffer.hvts, "%s",
                      effectiveOpKind == 3 ? "Dug-in tanks, SAMs and infantry" : "Armor and mechanized forces");
        std::snprintf(g_activeOffer.summary, sizeof g_activeOffer.summary, "%s", dynMission.title);
    }
    const bool spoiling = layout.spoiling;
    float dirX = float((defending ? finalRedX : finalObjX) - finalBlueX);
    float dirZ = float((defending ? finalRedZ : finalObjZ) - finalBlueZ);
    float dirL = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (dirL < 1.0f) { dirX = 0.0f; dirZ = -1.0f; dirL = 1.0f; }
    dirX /= dirL; dirZ /= dirL;
    // Keep the line and the incoming echelons inside the same 10 km battle box.
    const int finalBfX = layout.bfGridX;
    const int finalBfZ = layout.bfGridZ;
    const auto terrain = defending ? LoadWorldTerrain(gameRoot,battle.world) : WorldTerrainMap{};
    std::vector<std::pair<int,int>> starts;
    if (defending) for (int i = 0; i < layout.line.dugCount; ++i)
        starts.emplace_back(strongpoint::cell(layout.line.dug[i].x), strongpoint::cell(layout.line.dug[i].z));
    // The attack forms up outside the circle of the second objective, and next to it only when nothing else is open.
    // It keeps out of sight of the line where the ground allows it, or the battle opens with long shots at parked tanks.
    const auto attackGround = defending ? LoadBattleGround(gameRoot, battle.world, finalBfX, finalBfZ) : BattleGround{};
    int hiddenStarts = 0, openStarts = 0;
    auto inView = [&](int px,int pz) {
        for (int u : {0,-1,1}) if (SeenFromLine(layout,attackGround,px+u,pz) || SeenFromLine(layout,attackGround,px,pz+u)) return true;
        return false;
    };
    int holdAttack = kHoldAttack;
    if (char text[16]; campaign_worker::wanted() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_ATTACK",text,sizeof text))
        holdAttack = std::clamp(std::atoi(text),30,60);
    auto formUp = [&](int depth,int lateral,int& x,int& z,bool clear,int least,bool hidden) {
        int ax=finalBlueX+int(std::lround(dirX*depth+dirZ*lateral));
        int az=finalBlueZ+int(std::lround(dirZ*depth-dirX*lateral));
        for (int r=0;r<=(hidden ? 8 : 16);++r) for (int u=-r;u<=r;++u) for (int v=-r;v<=r;++v) {
            if (std::max(std::abs(u),std::abs(v))!=r) continue;
            int px=ax+u, pz=az+v;
            if (std::abs(px-finalBfX)>39 || std::abs(pz-finalBfZ)>39 ||
                ClampGrid(px)!=px || ClampGrid(pz)!=pz ||
                (px-finalBlueX)*dirX+(pz-finalBlueZ)*dirZ<21 || std::hypot(px-finalBlueX,pz-finalBlueZ)<least ||
                !terrain.isOpenSite(px,pz,130)) continue;
            bool occupied=false;
            for (auto [sx,sz] : starts)
                if ((px-sx)*(px-sx)+(pz-sz)*(pz-sz)<16) occupied=true;
            if (clear && layout.goals.hold)
                occupied|=std::hypot(px-layout.goals.goals[1].gx,pz-layout.goals.goals[1].gz)<=objectives::radius;
            if (occupied || (hidden && inView(px,pz))) continue;
            ++(hidden || !inView(px,pz) ? hiddenStarts : openStarts);
            starts.emplace_back(px,pz);
            x=px; z=pz;
            return true;
        }
        return false;
    };
    auto approach = [&](int depth,int lateral,int& x,int& z) {
        // Where the map ends or the ground is closed, as far out as it goes.
        const int range=int(std::hypot(depth,lateral));
        if (!attackGround.heights.empty() && formUp(depth,lateral,x,z,true,range-4,true)) return true;
        for (int back=0;back<=24;back+=6)
            for (bool clear : {true,false})
                if (formUp(std::max(depth-back,23),lateral,x,z,clear,std::max(range-back-4,21),false)) return true;
        return false;
    };
    // Open ground for an ally on a hold: its place beside the line, or the nearest further back.
    std::vector<std::pair<int,int>> allySpots;
    auto allySpot = [&](int n) {
        const auto [right,back]=kHoldAllies[n];
        auto spot=BesideStart(layout,right,back);
        for (int k=0;k<20;++k) {
            const auto p=BesideStart(layout,right+(k%4==3 ? -2 : k%4)*(right<0 ? -1.f : 1.f),back+k/4);
            bool open=ClampGrid(p.first)==p.first && ClampGrid(p.second)==p.second && terrain.isOpenSite(p.first,p.second,100);
            for (auto [ox,oz] : allySpots) open&=std::hypot(p.first-ox,p.second-oz)>=3;
            if (open) { spot=p; break; }
        }
        allySpots.push_back(spot);
        return spot;
    };
    const int attackHeading = layout.attackHdgDeg;
    const int blueHeading = layout.blueHdgDeg;

    int reserveTankPid = lateCampaign ? (IsDesertWorld(battle.world) ? 37 : 35) : 41;
    const int garrisonTankPid = GarrisonTankPid(lateCampaign, IsDesertWorld(battle.world), fuelDegraded);
    if (fuelDegraded) reserveTankPid = DowngradeRedMbt(reserveTankPid);
    int mlrsPid = (lateCampaign || !IsDesertWorld(battle.world)) ? 74 : 75;

    // Custom requisitions replace the stock random Blue attachments.
    const bool useCustomRequisition = g_board.ready && !g_board.useStockAllies;
    // The first pid 0 is the player, but its callsign isn't necessarily 0.
    // Avoid reusing it for an attached M1A2 platoon.
    const bool dynamicBattle = g_cfg.campaignMode == CAMPAIGN_DYNAMIC;
    uint32_t usedBlueSlots = useCustomRequisition && !dynamicBattle ? 1u : battle.usedBlueSlots;
    dynamic::BattleManifest manifest{};
    int playerSlot = -1;
    uint32_t usedBlueSupSlots = battle.usedBlueSupSlots;
    uint32_t usedRedSupSlots = battle.usedRedSupSlots;

    auto allocBlueSlot = [&]() -> int {
        static const int kPref[] = {12, 18, 6, 3, 9, 15, 21, 10, 14, 16, 20, 22};
        for (int s : kPref) {
            if ((usedBlueSlots & (1u << s)) == 0) {
                usedBlueSlots |= (1u << s);
                return s;
            }
        }
        return 12;
    };
    auto allocBlueSupSlot = [&]() -> int {
        for (int s = 0; s < 10; ++s) {
            if ((usedBlueSupSlots & (1u << s)) == 0) {
                usedBlueSupSlots |= (1u << s);
                return s;
            }
        }
        return 7;
    };

    std::vector<std::string> injectLines;
    auto addPlt = [&](int pid, int x, int z, int hdg, int form, int tx, int tz, int c7, int c8,
                      const char* order1 = nullptr, const char* order2 = nullptr, const char* order3 = nullptr) {
        if (dynamicBattle && IsBluePlatoonId(pid))
            manifest.add(dynamic::Side::Blue, c8, pid, false);
        char buf[160];
        std::snprintf(buf, sizeof buf, "PLATOON: %d %d %d %d %d %d %d %d %d",
                      pid, ClampGrid(x), ClampGrid(z), hdg, form, ClampGrid(tx), ClampGrid(tz), c7, c8);
        injectLines.push_back(buf);
        if (order1 && order1[0]) injectLines.push_back(order1);
        if (order2 && order2[0]) injectLines.push_back(order2);
        if (order3 && order3[0]) injectLines.push_back(order3);
    };
    bool blueGuns = battle.hasBlueArty;
    bool blueRockets = battle.hasBlueRockets;
    auto addOffMapSupport = [&](int pid, int c7, bool bought = false) {
        if (sold && !bought && pid == 87) pid = 85; // the free battery
        blueRockets |= pid == 87;
        blueGuns |= IsBlueArtySupport(pid);
        char buf[128];
        std::snprintf(buf, sizeof buf, "SUPPORT: %d 0 0 0 0 0 0 %d %d", pid, c7, allocBlueSupSlot());
        injectLines.push_back(buf);
    };
    auto addAirSupport = [&](int pid, int c7) {
        const auto start = helicopter::entry({finalBfX * 100.f, finalBfZ * 100.f},
            {finalBlueX * 100.f, finalBlueZ * 100.f}, {(finalBlueX + dirX) * 100.f, (finalBlueZ + dirZ) * 100.f});
        const int ax = ClampGrid(int(std::lround(start.lead.x / 100)));
        const int az = ClampGrid(int(std::lround(start.lead.z / 100)));
        char buf[160];
        std::snprintf(buf, sizeof buf, "SUPPORT: %d %d %d %d 0 %d %d %d %d",
                      pid, ax, az, blueHeading, ax, az, c7, allocBlueSupSlot());
        injectLines.push_back(buf);
    };
    auto allocRedSupSlot = [&](int first = 4) -> int {
        for (int s = first; s < 10; ++s) {
            if ((usedRedSupSlots & (1u << s)) == 0) {
                usedRedSupSlots |= (1u << s);
                return s;
            }
        }
        return 8;
    };
    auto addRedOffMapSupport = [&](int pid, int skill) {
        char buf[128];
        std::snprintf(buf, sizeof buf, "SUPPORT: %d 0 0 0 0 0 0 %d %d", pid, skill, allocRedSupSlot());
        injectLines.push_back(buf);
    };
    auto addRedAirSupport = [&](int pid) {
        int rx = ClampGrid(finalRedX + int(std::lround(dirX * 18.0f)));
        int rz = ClampGrid(finalRedZ + int(std::lround(dirZ * 18.0f)));
        char buf[160];
        const int heading = HeadingTo(finalBlueX - rx, finalBlueZ - rz);
        std::snprintf(buf, sizeof buf, "SUPPORT: %d %d %d %d 0 %d %d 3 %d",
                      pid, rx, rz, heading, finalBlueX, finalBlueZ, allocRedSupSlot(0));
        injectLines.push_back(buf);
    };

    // On a hold the second wave comes right behind the first, unless its tanks wait for fuel.
    const int delaySec = defending ? (sel.difficulty == OP_DIFF_HARD ? 45 : sel.difficulty == OP_DIFF_MEDIUM ? 60 : 210) + (fuelDegraded ? 120 : 0)
                                   : artyDisrupted ? 420 : (sel.difficulty == OP_DIFF_HARD ? 150 : 210);
    char delayCmd[64];
    std::snprintf(delayCmd, sizeof delayCmd, "ORDER_WPT_SETDELAYTIME: %d", delaySec);
    // Native delay applies on arrival at the selected waypoint. Give the
    // reserve an explicit staging point before the objective. LOGIC_* would
    // replace this route as soon as the engagement AI initializes.
    auto addReserve = [&](int pid,int x,int z,int skill,int slot,int seconds) {
        addPlt(pid,x,z,attackHeading,6,x,z,skill,slot,
               "ORDER_MODE_WAYPT:","ORDER_ADV_MED:","ORDER_TRVL_ASSAULT:");
        injectLines.push_back("ADDWAYPT: "+std::to_string(finalBlueX)+" "+std::to_string(finalBlueZ));
        injectLines.push_back("ORDER_WPT_CURRENT: 1");
        injectLines.push_back("ORDER_WPT_SETDELAYTIME: "+std::to_string(seconds));
    };
    auto clampInMapX = [&](int x) { return ClampGrid(std::clamp(x, finalBfX - 36, finalBfX + 36)); };
    auto clampInMapZ = [&](int z) { return ClampGrid(std::clamp(z, finalBfZ - 36, finalBfZ + 36)); };

    g_bermAxis = {true, defending, finalBlueX * 25600, finalBlueZ * 25600, dirX, dirZ};
    // Live custom site request (built in Hook_PostObjectsLoad).
    // Guarantees Depot sectors always have a real 3D fortified supply depot (TOWN 7),
    // Defense sectors get friendly hull-down berms (TOWN 10) at player start, and
    // Ridge/Junction assaults get enemy-held fortified berms (TOWN 10) at the objective!
    if (layout.siteType > 0) {
        if (layout.siteType == 10 && defending) {
            float facing = std::atan2(dirZ, dirX);
            g_pendingSite = {true, 10, finalBlueX * 25600, finalBlueZ * 25600, facing};
        } else if (layout.siteType == 10) {
            float facing = std::atan2(-dirZ, -dirX); // Enemy berms face toward approaching BLUE!
            g_pendingSite = {true, 10, finalObjX * 25600, finalObjZ * 25600, facing};
        } else {
            g_pendingSite = {true, layout.siteType, finalObjX * 25600, finalObjZ * 25600, 0.0f};
        }
    }

    // ---- Inject Operation-Specific Forces ----
    const int support = hasDynMission ? g_board.support : 0;
    const bool airCover = support & dynamic::spending::AirCover;
    const auto flight = g_board.air.plan(sel.difficulty, hasDynMission ? dynMission.sectorIdx : sel.opKind,
                                         hasDynMission && defending, airCover);
    if (effectiveOpKind == 1) {
        // SEAD: SA-3 SAM Site Strike
        addPlt(70,  finalObjX,     finalObjZ,     attackHeading, 8, finalObjX,     finalObjZ,     2, 21);
        addPlt(71,  finalObjX - 1, finalObjZ + 1, attackHeading, 9, finalObjX - 1, finalObjZ + 1, 2, 20);
        addPlt(105, finalObjX + 3, finalObjZ + 3, attackHeading, 9, finalObjX + 3, finalObjZ + 3, 2, 19);
        addPlt(45,  finalObjX - 3, finalObjZ + 2, attackHeading, 6, finalObjX - 3, finalObjZ + 2, 2, 18, "LOGIC: LOGIC_MAIN_DEFENSE");
        if (lateCampaign) {
            addPlt(56, finalObjX - 3, finalObjZ - 2, attackHeading, 8, finalObjX - 3, finalObjZ - 2, 2, 16, "LOGIC: LOGIC_OUTPOST");
        }
        if (!artyDisrupted) {
            int resX = clampInMapX(finalObjX + int(std::lround(dirX * 11.0f)));
            int resZ = clampInMapZ(finalObjZ + int(std::lround(dirZ * 11.0f)));
            addPlt(reserveTankPid, resX, resZ, attackHeading, 6, finalObjX, finalObjZ, 2, 17,
                   "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", delayCmd);
        }
        if (!battle.hasBlueArty) addOffMapSupport(85, 2); // M109A6 HE
    } else if (effectiveOpKind == 2) {
        // Deep Strike: SRBM TEL & MLRS Depot Raid
        addPlt(67,      finalObjX - 2, finalObjZ - 2, attackHeading, 9, finalObjX - 2, finalObjZ - 2, 2, 21);
        addPlt(mlrsPid, finalObjX + 2, finalObjZ - 2, attackHeading, 9, finalObjX + 2, finalObjZ - 2, 2, 20);
        addPlt(105,     finalObjX,     finalObjZ + 3, attackHeading, 9, finalObjX,     finalObjZ + 3, 2, 19);
        addPlt(98,      finalObjX - 2, finalObjZ + 2, attackHeading, 9, finalObjX - 2, finalObjZ + 2, 2, 18, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(45,      finalObjX + 3, finalObjZ + 1, attackHeading, 6, finalObjX + 3, finalObjZ + 1, 2, 17, "LOGIC: LOGIC_OUTPOST");
        if (!battle.hasBlueArty) addOffMapSupport(87, 2); // M270 MLRS (verified P[87])
    } else if (effectiveOpKind == 7) {
        // Fuel & Industrial Hub Raid
        addPlt(69,  finalObjX - 2, finalObjZ - 1, attackHeading, 9, finalObjX - 2, finalObjZ - 1, 2, 21); // ZIL Fuelers
        addPlt(68,  finalObjX + 2, finalObjZ - 1, attackHeading, 9, finalObjX + 2, finalObjZ - 1, 2, 20); // ZIL Trucks
        addPlt(105, finalObjX,     finalObjZ + 3, attackHeading, 9, finalObjX,     finalObjZ + 3, 2, 19);
        addPlt(98,  finalObjX - 1, finalObjZ + 2, attackHeading, 9, finalObjX - 1, finalObjZ + 2, 2, 18, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(45,  finalObjX + 4, finalObjZ - 2, attackHeading, 6, finalObjX + 4, finalObjZ - 2, 2, 17, "LOGIC: LOGIC_OUTPOST");
        if (!battle.hasBlueArty) addOffMapSupport(86, 2); // M109A6 DPICM
    } else if (effectiveOpKind == 8) {
        // Easy: Convoy Ambush & Recon Probe (moving convoy along perpendicular/flank vector!)
        int destX = clampInMapX(finalObjX - int(std::lround(dirZ * 14.0f)));
        int destZ = clampInMapZ(finalObjZ + int(std::lround(dirX * 14.0f)));
        addPlt(69, finalObjX - 1, finalObjZ,     180, 0, destX, destZ, 2, 21); // ZIL Fuelers moving across sector
        addPlt(68, finalObjX + 2, finalObjZ + 1, 180, 0, destX, destZ, 2, 20); // ZIL Trucks
        addPlt(60, finalObjX + 3, finalObjZ - 2, 180, 6, finalObjX, finalObjZ, 2, 19, "LOGIC: LOGIC_OUTPOST");
    } else if (effectiveOpKind == 3) {
        // Hard: Airfield Assault & Seizure — Dug-in tanks + SA-3 + 2S6/ZPU-23 + Infantry + Counterattack
        addPlt(garrisonTankPid, finalObjX - 2, finalObjZ - 2, attackHeading, 6, finalObjX - 2, finalObjZ - 2, 2, 22, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(70,  finalObjX + 3, finalObjZ - 3, attackHeading, 8, finalObjX + 3, finalObjZ - 3, 2, 21);
        addPlt(56,  finalObjX - 3, finalObjZ + 2, attackHeading, 8, finalObjX - 3, finalObjZ + 2, 2, 20, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(98,  finalObjX + 1, finalObjZ + 1, attackHeading, 9, finalObjX + 1, finalObjZ + 1, 2, 19, "LOGIC: LOGIC_MAIN_DEFENSE");
        int resX = clampInMapX(finalObjX + int(std::lround(dirX * 11.0f)));
        int resZ = clampInMapZ(finalObjZ + int(std::lround(dirZ * 11.0f)));
        addPlt(reserveTankPid, resX, resZ, attackHeading, 6, finalObjX, finalObjZ, 2, 18,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", delayCmd);
        if (hasAirbaseCtrl && !battle.hasBlueArty) addOffMapSupport(87, 2);
    } else if (effectiveOpKind == 4) {
        // Hard: Urban / Strongpoint Assault — Dug-in Tank + BMP-3 + 2x Inf + AD right on the town + Counterattack
        addPlt(garrisonTankPid, finalObjX - 2, finalObjZ - 2, attackHeading, 6, finalObjX - 2, finalObjZ - 2, 2, 21, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(98,  finalObjX - 2, finalObjZ + 1, attackHeading, 9, finalObjX - 2, finalObjZ + 1, 2, 20, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(98,  finalObjX + 2, finalObjZ - 1, attackHeading, 9, finalObjX + 2, finalObjZ - 1, 2, 19, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(56,  finalObjX + 3, finalObjZ + 2, attackHeading, 8, finalObjX + 3, finalObjZ + 2, 2, 18, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(43,  finalObjX - 3, finalObjZ + 3, attackHeading, 6, finalObjX - 3, finalObjZ + 3, 2, 17, "LOGIC: LOGIC_OUTPOST");
        int resX = clampInMapX(finalObjX + int(std::lround(dirX * 11.0f)));
        int resZ = clampInMapZ(finalObjZ + int(std::lround(dirZ * 11.0f)));
        addPlt(reserveTankPid, resX, resZ, attackHeading, 6, finalObjX, finalObjZ, 2, 16,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", delayCmd);
        if (hasAirbaseCtrl && !battle.hasBlueArty) addOffMapSupport(87, 2);
    } else if (effectiveOpKind == 5) {
        // Hard: Coalition Armor Spearhead
        if (!useCustomRequisition) {
            int allyTank = sel.useGermanCoalition ? 33 : 31;
            int allyIfv  = sel.useGermanCoalition ? 34 : 32;
            addPlt(allyTank, finalBlueX + 4, finalBlueZ - 3, blueHeading, 0, finalBlueX + 4, finalBlueZ - 3, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
            addPlt(allyIfv,  finalBlueX - 4, finalBlueZ - 3, blueHeading, 0, finalBlueX - 4, finalBlueZ - 3, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        }
        addPlt(garrisonTankPid, finalObjX - 2, finalObjZ - 2, attackHeading, 6, finalObjX - 2, finalObjZ - 2, 2, 22, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(70, finalObjX + 2, finalObjZ - 2, attackHeading, 8, finalObjX + 2, finalObjZ - 2, 2, 21);
        addPlt(71, finalObjX - 2, finalObjZ + 1, attackHeading, 9, finalObjX - 2, finalObjZ + 1, 2, 20);
        int resX = clampInMapX(finalObjX + int(std::lround(dirX * 11.0f)));
        int resZ = clampInMapZ(finalObjZ + int(std::lround(dirZ * 11.0f)));
        addPlt(reserveTankPid, resX, resZ, attackHeading, 6, finalObjX, finalObjZ, 2, 19,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", delayCmd);
    } else if (effectiveOpKind == 6) {
        // Hard: Fortified Position Defense — Clamp OPFOR breakthrough & MLRS cleanly inside map bounds
        if (!useCustomRequisition) {
            int allyPid = IsEuroOrGulfWorld(battle.world) ? (sel.useGermanCoalition ? 33 : 31) : 2;
            const auto [x, z] = allySpot(0);
            addPlt(allyPid, x, z, blueHeading, 6, x, z, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        }
        int ax,az;
        if (approach(43,5,ax,az))
            addReserve(reserveTankPid,ax,az,2,20,delaySec+(hasDynMission ? 30 : 90));
        if (!artyDisrupted && approach(48,-6,ax,az))
            addPlt(mlrsPid,ax,az,attackHeading,9,ax,az,2,21);
        if (!battle.hasBlueArty) addOffMapSupport(85, 2);
    }
    if ((finalBattle || sold) && !blueGuns) addOffMapSupport(85, 2);
    if ((support & dynamic::spending::Rockets) && !blueRockets) addOffMapSupport(87, 2, true);

    // The other objectives. Each has its own garrison, and from Medium a platoon that comes
    // to its aid later, so a quick push meets fewer defenders.
    objectives::planned = layout.goals;
    objectives::planned.push = layout.goals.hold && hasDynMission && sel.difficulty >= OP_DIFF_MEDIUM;
    std::vector<std::pair<int, int>> placedInf;
    int siteCount = 0;
    for (int i = 0; i < layout.goals.count; ++i) {
        const auto& g = layout.goals.goals[i];
        if (g.kind != objectives::Kind::Site) continue;
        const int slot = objectives::callsign + objectives::perSite * siteCount++;
        placedInf.emplace_back(g.gx, g.gz);
        if (layout.goals.hold) {
            // The dug-in platoon is placed below. A SAM site or a depot has its own vehicles as well.
            const int own = g.type == objectives::Sam ? 70 : g.type == objectives::Depot ? 67 : g.type == objectives::Fuel ? 69 : 0;
            if (own) addPlt(own, g.gx, g.gz, attackHeading, 9, g.gx, g.gz, sel.difficulty == OP_DIFF_EASY ? 1 : 2, slot + 1);
            continue;
        }
        const int hdg = HeadingTo(float(finalObjX - g.gx), float(finalObjZ - g.gz));
        const bool easy = sel.difficulty == OP_DIFF_EASY, hard = sel.difficulty == OP_DIFF_HARD;
        const int armor = hard ? garrisonTankPid : 45;
        int pids[2] = {easy ? 45 : garrisonTankPid, easy ? 0 : hard ? 45 : 98};
        if (g.plain)                             { pids[0] = armor; pids[1] = 98; }
        else if (g.type == objectives::Sam)      { pids[0] = 70; pids[1] = armor; }
        else if (g.type == objectives::Depot)    { pids[0] = 67; pids[1] = armor; }
        else if (g.type == objectives::Fuel)     { pids[0] = 69; pids[1] = armor; }
        else if (g.type == objectives::Airfield) { pids[0] = 56; pids[1] = armor; }
        else if (g.type == objectives::City || g.type == objectives::Village || g.type == objectives::Checkpoint) {
            pids[0] = armor; pids[1] = 98;
        }
        // The combat platoon stands on the side of the main objective.
        const float gx = float(finalObjX - g.gx), gz = float(finalObjZ - g.gz), gl = std::max(1.f, std::hypot(gx, gz));
        const bool soft = pids[0] >= 56;
        for (int k = 0; k < 2; ++k) {
            if (!pids[k]) continue;
            const float ahead = (k == 1) == soft ? 4.f : -1.f, side = k ? 2.f : -2.f;
            const int x = g.gx + int(std::lround(gx / gl * ahead + gz / gl * side));
            const int z = g.gz + int(std::lround(gz / gl * ahead - gx / gl * side));
            addPlt(pids[k], x, z, hdg, pids[k] >= 56 ? 9 : 6, x, z, easy ? 1 : 2, slot + k,
                   pids[k] >= 60 && pids[k] != 98 ? nullptr : "LOGIC: LOGIC_MAIN_DEFENSE");
        }
        if (easy) continue;
        const auto ground = LoadWorldTerrain(gameRoot, battle.world);
        const float away = std::atan2(-gz, -gx);
        for (int k = 0; k < 16; ++k) {
            const float a = away + (k % 2 ? -1 : 1) * ((k + 1) / 2) * .3926991f;
            const int x = g.gx + int(std::lround(std::cos(a) * 15)), z = g.gz + int(std::lround(std::sin(a) * 15));
            if (std::abs(x - finalBfX) > 39 || std::abs(z - finalBfZ) > 39 || ClampGrid(x) != x || ClampGrid(z) != z ||
                std::hypot(float(x - finalObjX), float(z - finalObjZ)) < 14 ||
                std::hypot(float(x - finalBlueX), float(z - finalBlueZ)) < 22 || !ground.isOpenSite(x, z, 130)) continue;
            addPlt(hard ? reserveTankPid : 45, x, z, HeadingTo(float(g.gx - x), float(g.gz - z)), 6, x, z, 2, slot + 2,
                   "ORDER_MODE_WAYPT:", "ORDER_ADV_MED:", "ORDER_TRVL_ASSAULT:");
            injectLines.push_back("ADDWAYPT: " + std::to_string(g.gx) + " " + std::to_string(g.gz));
            injectLines.push_back("ORDER_WPT_CURRENT: 1");
            injectLines.push_back("ORDER_WPT_SETDELAYTIME: " + std::to_string(hard ? 420 : 600));
            break;
        }
    }
    // An ammunition truck waits in the rear for the push past the main objective.
    if (hasDynMission && layout.goals.sites()) {
        const int x = clampInMapX(finalBlueX - int(std::lround(dirX * resupply::rearGrid)));
        const int z = clampInMapZ(finalBlueZ - int(std::lround(dirZ * resupply::rearGrid)));
        addPlt(resupply::platoon, x, z, blueHeading, 9, x, z, 1, allocBlueSlot(), "ORDER_HALT:");
    }
    for (int i = 0; i < layout.goals.count; ++i) {
        const auto& g = layout.goals.goals[i];
        LogPrintf("[OBJECTIVES] %d %s: %s type=%d grid(%d,%d)\n", i + 1, g.kind == objectives::Kind::Main ? "main" :
                  g.kind == objectives::Kind::Bunkers ? "bunkers" : "site", g.name, g.type, g.gx, g.gz);
    }

    // Garrison nearby villages, towns, depots, oases and urban blocks inside the 10 km battle box
    // with dispersed RED infantry platoons (PID 98) so built-up terrain feels alive and contested.
    // Uses dedicated slots 12..15 (clear of Dynamic OOB 0..6 and op-specific attachments 16..22).
    // Never drains undeployed tanks from the enemy regiment (counted as battlefield/garrison totals).
    if (effectiveOpKind != 8) { // skip extra static garrisons on pure moving convoy ambush
        int maxInf = MaxGarrisons(sel.difficulty);
        const auto boxTowns = LoadWorldTowns(gameRoot, battle.world);
        for (int i = 0; i < layout.line.trenchCount; ++i) {
            const auto& t = layout.line.trenches[i];
            placedInf.emplace_back(strongpoint::cell(t.x), strongpoint::cell(t.z));
            maxInf -= !t.friendly;
        }
        // Prefer villages/towns closer to the objective (and inside the 10 km box), never on top of player start.
        // On a hold the airfields, SAM sites and depots go first: none of them stands empty before the line.
        struct InfCand { int distObj, gx, gz, type; };
        const TheaterSlot& theaterNow = g_theaterStore.SyncForCampaign(snap);
        std::vector<InfCand> cands;
        for (const auto& tw : boxTowns) {
            if (tw.type == 6 && !defending) continue; // SAM sites already have dedicated defenders
            if (MilitarySite(tw.type) && theaterNow.IsSiteCleared(tw.gx, tw.gz, tw.type)) continue;
            if (std::abs(tw.gx - finalBfX) > 36 || std::abs(tw.gz - finalBfZ) > 36) continue;
            const int dBlue2 = (tw.gx - finalBlueX) * (tw.gx - finalBlueX) + (tw.gz - finalBlueZ) * (tw.gz - finalBlueZ);
            if (dBlue2 < 12 * 12) continue; // keep >= 1.2 km clear of player spawn
            if (!(defending && MilitarySite(tw.type) ? FacesLine(layout, tw.gx, tw.gz) : EnemySide(layout, tw.gx, tw.gz))) continue;
            const int dObj2 = (tw.gx - finalObjX) * (tw.gx - finalObjX) + (tw.gz - finalObjZ) * (tw.gz - finalObjZ);
            if (dObj2 < 3 * 3) continue; // objective center already has its own primary garrison
            cands.push_back({dObj2, tw.gx, tw.gz, tw.type});
        }
        std::sort(cands.begin(), cands.end(), [&](const InfCand& a, const InfCand& b) {
            const bool first = defending && MilitarySite(a.type), second = defending && MilitarySite(b.type);
            return first != second ? first : a.distObj < b.distObj;
        });
        int infAdded = 0;
        for (const auto& c : cands) {
            if (infAdded >= maxInf) break;
            bool tooClose = false;
            for (const auto& p : placedInf) {
                int dx = c.gx - p.first, dz = c.gz - p.second;
                if (dx * dx + dz * dz < 4 * 4) { tooClose = true; break; } // >= 400m spacing across multi-block cities
            }
            if (tooClose) continue;
            const int slot = 12 + infAdded;
            addPlt(98, c.gx, c.gz, attackHeading, 9, c.gx, c.gz,
                   sel.difficulty == OP_DIFF_HARD ? 2 : 1, slot, "LOGIC: LOGIC_MAIN_DEFENSE");
            placedInf.emplace_back(c.gx, c.gz);
            ++infAdded;
        }
        if (infAdded > 0) {
            LogPrintf("[DIRECTOR] Garrisoned %d village/town sector(s) with RED infantry (PID 98, slots 12..%d)\n",
                      infAdded, 11 + infAdded);
        }
    }

    // The attack on a hold is bigger than the formation on the map: two tank platoons
    // with the first wave and more that come round a flank.
    const int openFlank = ((finalBlueX * 7 + finalBlueZ + (hasDynMission ? dynMission.missionIdx : 0)) & 1) ? 1 : -1;
    auto flank = [&](int n, int& x, int& z) {
        const int side = n % 2 ? -openFlank : openFlank;
        return approach(holdAttack * 3 / 4, side * (holdAttack * 2 / 3), x, z);
    };
    int flankers = 0;
    if (defending && hasDynMission) {
        int extra = strongpoint::echelon(sel.difficulty);
        if (char text[16]; campaign_worker::wanted() && GetEnvironmentVariableA("M1TP2_CAMPAIGN_EXTRA",text,sizeof text))
            extra = std::clamp(std::atoi(text),0,6);
        static constexpr int kSlots[] = {16, 17, 18, 19, 11, 10};
        for (int i = 0; i < extra; ++i) {
            const int pid = i == 2 ? 51 : reserveTankPid; // BTR-90s: wheels, missiles and a squad each
            int ax, az;
            if (i < 2) {
                if (approach(holdAttack + 1, i * openFlank * 13, ax, az))
                    addPlt(pid, ax, az, attackHeading, 6, finalBlueX, finalBlueZ, 2, kSlots[i], "LOGIC: LOGIC_TANK_ASSAULT");
            } else if (flank(flankers, ax, az)) {
                if (i == 2) {
                    // No staging. They race wide of the line and turn in from its side.
                    addPlt(pid, ax, az, attackHeading, 0, ax, az, 2, kSlots[i],
                           "ORDER_MODE_WAYPT:", "ORDER_ADV_FAST:", "ORDER_TRVL_ENGAGE:");
                    const float side = (ax - finalBlueX) * dirZ - (az - finalBlueZ) * dirX > 0 ? 1.f : -1.f;
                    const int wx = ClampGrid(finalBlueX + int(std::lround(dirX * 5 + dirZ * side * 19)));
                    const int wz = ClampGrid(finalBlueZ + int(std::lround(dirZ * 5 - dirX * side * 19)));
                    if (terrain.isOpenSite(wx, wz, 100))
                        injectLines.push_back("ADDWAYPT: " + std::to_string(wx) + " " + std::to_string(wz));
                    injectLines.push_back("ADDWAYPT: " + std::to_string(finalBlueX) + " " + std::to_string(finalBlueZ));
                    injectLines.push_back("ORDER_WPT_CURRENT: 1");
                } else {
                    addReserve(pid, ax, az, 2, kSlots[i], delaySec + (i - 3) * 30);
                }
                ++flankers;
            }
        }
        // Scouts in BRDMs race ahead of the tanks, straight at the line.
        if (int ax, az; sel.difficulty > OP_DIFF_EASY && approach(holdAttack, -openFlank * 7, ax, az)) {
            addPlt(60, ax, az, attackHeading, 6, ax, az, 2, 22, "ORDER_MODE_WAYPT:", "ORDER_ADV_FAST:", "ORDER_TRVL_ENGAGE:");
            injectLines.push_back("ADDWAYPT: " + std::to_string(finalBlueX) + " " + std::to_string(finalBlueZ));
            injectLines.push_back("ORDER_WPT_CURRENT: 1");
        }
        LogPrintf("[DIRECTOR] Hold: %d extra platoon(s), %d on a flank\n", extra, flankers);
    }

    // Dug-in line on the approach. Each crew has its own PLATOON line and spawns at the exact
    // planned position through strongpoint::beginSpawn, which reads them back in this order.
    strongpoint::planned = layout.line;
    if (defending) {
        auto& guns = strongpoint::planned.guns;
        guns = strongpoint::barrage(sel.difficulty, artyDisrupted);
        guns.x = finalBlueX * 100.f; guns.z = finalBlueZ * 100.f;
        guns.fx = dirX; guns.fz = dirZ;
        strongpoint::planned.assault = sel.difficulty >= OP_DIFF_MEDIUM;
    }
    strongpoint::planned.prep = support & dynamic::spending::Barrage ? strongpoint::preparation() : strongpoint::Barrage{};
    if (support) LogPrintf("[DIRECTOR] Bought support: barrage=%d air cover=%d rockets=%d\n",
                           support & dynamic::spending::Barrage ? 1 : 0, airCover ? 1 : 0, support & dynamic::spending::Rockets ? 1 : 0);
    const int lineSlot = layout.line.friendly ? allocBlueSlot() : 0;
    for (int i = 0; i < layout.line.count; ++i) {
        const auto& post = layout.line.posts[i];
        const int gx = strongpoint::cell(post.x), gz = strongpoint::cell(post.z);
        for (int crew = 0; crew < 1 + post.bunkers(); ++crew)
            addPlt(layout.line.friendly ? strongpoint::friendlyRifles : strongpoint::riflePlatoon, gx, gz, post.heading(), 9,
                   gx, gz, layout.line.friendly || sel.difficulty == OP_DIFF_HARD ? 2 : 1,
                   layout.line.friendly ? lineSlot : strongpoint::callsign + i, "ORDER_HALT:", "ORDER_FIRE:");
    }
    for (int i = 0; i < layout.line.trenchCount; ++i) {
        const auto& t = layout.line.trenches[i];
        const int gx = strongpoint::cell(t.x), gz = strongpoint::cell(t.z);
        addPlt(t.friendly ? strongpoint::friendlyRifles : strongpoint::riflePlatoon, gx, gz, HeadingTo(t.fx, t.fz), 9, gx, gz,
               t.friendly || sel.difficulty == OP_DIFF_HARD ? 2 : 1, t.friendly ? lineSlot : 15 - i, "ORDER_HALT:", "ORDER_FIRE:");
    }
    // The outpost stands apart from the attack: it neither joins it nor keeps the objective contested.
    if (defending && layout.line.dugCount) {
        const auto& d = layout.line.dug[0];
        const int gx = strongpoint::cell(d.x), gz = strongpoint::cell(d.z);
        addPlt(d.pid, gx, gz, HeadingTo(d.fx, d.fz), 6, gx, gz, sel.difficulty == OP_DIFF_EASY ? 1 : 2,
               objectives::callsign, "LOGIC: LOGIC_MAIN_DEFENSE");
        // Infantry in the place itself, from Medium a BMP platoon on its other side, on Hard riflemen with the tanks too.
        const auto& site = layout.goals.goals[1];
        const int heading = HeadingTo(d.fx, d.fz), skill = sel.difficulty == OP_DIFF_EASY ? 1 : 2;
        addPlt(98, site.gx, site.gz, heading, 9, site.gx, site.gz, skill, objectives::callsign + 2, "LOGIC: LOGIC_MAIN_DEFENSE");
        int bx = 0, bz = 0;
        if (sel.difficulty != OP_DIFF_EASY) {
            const auto towns = LoadWorldTowns(gameRoot, battle.world);
            const auto ground = LoadWorldTerrain(gameRoot, battle.world);
            const auto hills = LoadBattleGround(gameRoot, battle.world, layout.bfGridX, layout.bfGridZ);
            strongpoint::Dug post;
            bool open = false;
            // Without cover they would only draw our fire from the first minute and wake the rest.
            if (FindOutpost(layout, {site.type, site.gx, site.gz, site.name}, ground, towns, hills, post, &d, &open) && !open) {
                bx = strongpoint::cell(post.x); bz = strongpoint::cell(post.z);
            }
            if (bx) addPlt(45, bx, bz, HeadingTo(float(finalBlueX - bx), float(finalBlueZ - bz)), 6, bx, bz, skill,
                           objectives::callsign + 3, "LOGIC: LOGIC_MAIN_DEFENSE");
        }
        if (sel.difficulty == OP_DIFF_HARD)
            addPlt(98, gx, gz, heading, 9, gx, gz, skill, objectives::callsign + 4, "LOGIC: LOGIC_MAIN_DEFENSE");
        LogPrintf("[DIRECTOR] %s is enemy held: platoon %d dug in at grid(%d,%d), infantry in the place, BMPs at (%d,%d)\n",
                  site.name, d.pid, gx, gz, bx, bz);
    }
    if (layout.line.trenchCount) LogPrintf("[STRONGPOINT] Manned %d map trench(es)\n", layout.line.trenchCount);
    if (layout.line.count)
        LogPrintf("[STRONGPOINT] Planned %d position(s), level %d, first at (%.0f,%.0f)\n", layout.line.count,
                  layout.line.level, layout.line.posts[0].x, layout.line.posts[0].z);

    // Inject Weighted Requisition Blue Attachments (replacing stock's random Blue platoon rolls cleanly!)
    if (useCustomRequisition && g_board.reqCount > 0) {
        static constexpr int kFlankOff[3][2] = {{4, -2}, {-4, -2}, {0, -4}};
        int form = defending ? 6 : 0; // line/defense vs column/wedge
        for (int ri = 0; ri < g_board.reqCount && ri < MaxAttached(sel, hasDynMission ? &dynMission : nullptr); ++ri) {
            int pid = g_board.reqPids[ri];
            if (pid <= 0) continue;
            int ax = clampInMapX(finalBlueX + kFlankOff[ri][0]);
            int az = clampInMapZ(finalBlueZ + kFlankOff[ri][1]);
            if (defending) std::tie(ax, az) = allySpot(ri);
            addPlt(pid, ax, az, blueHeading, form, ax, az, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        }
    }

    // ---- Apply Interconnected Theater Support Modifiers ----
    if (sel.difficulty == OP_DIFF_HARD) {
        int fwPid   = ServiceFixedWingPid(snap.serviceBranch);
        int heliPid = ServiceHeliPid(snap.serviceBranch, hasAirbaseCtrl);
        if (sel.airPolicy == AIR_POLICY_FULL) {
            // Friendly support is independent of the enemy flight.
            if (!battle.hasBlueFixedWing) addAirSupport(fwPid, 2);
            if (!battle.hasBlueHeli && !sold) addAirSupport(heliPid, 1);
        } else if (sel.airPolicy == AIR_POLICY_HELI_ONLY) {
            // Partial SEAD (>=60% HVT kills): Attack Helos ONLY (fixed-wing stripped below)
            if (!battle.hasBlueHeli && !sold) addAirSupport(heliPid, 1);
        }
    }
    if (airCover) {
        const int adds = g_board.coverAdds(sel, sold);
        if (adds == 1) addAirSupport(ServiceHeliPid(snap.serviceBranch, hasAirbaseCtrl), 1);
        if (adds == 2) addAirSupport(ServiceFixedWingPid(snap.serviceBranch), 2);
    }
    if (flight.pid) for (int i = 0; i < flight.flights; ++i) addRedAirSupport(flight.pid);
    const bool reconBought = hasDynMission && dynMission.intel >= dynamic::spending::kReconIntel;
    if ((hasReconIntel || reconBought) && !battle.hasBlueUav) {
        addAirSupport(20, 2); // Friendly Recon UAV (on-map entry from friendly edge)
    }

    // Inject real OPFOR off-map artillery support when enemy artillery is NOT disrupted!
    // Gives Medium/Hard battles genuine Soviet fire support (forcing shoot-and-scoot),
    // and makes winning a Deep Strike raid to disrupt OPFOR artillery feel truly impactful.
    int injectedRedArty = 0;
    if (!artyDisrupted && sel.difficulty >= OP_DIFF_MEDIUM && !battle.hasRedArty) {
        addRedOffMapSupport(92, 2); // 2S19 152mm HE battery
        ++injectedRedArty;
        if (sel.difficulty == OP_DIFF_HARD) {
            if (effectiveOpKind == 6) {
                addRedOffMapSupport(95, 2); // BM-21 / BM-30 MLRS supporting OPFOR breakthrough
                ++injectedRedArty;
            } else if (effectiveOpKind == 3 || effectiveOpKind == 4 || effectiveOpKind == 5) {
                addRedOffMapSupport(93, 2); // 2S19 152mm DPICM protecting fortified strongpoints
                ++injectedRedArty;
            }
        }
    }

    // ---- Reassemble battle.txt with Difficulty & Theater Filters ----
    std::string out;
    out.reserve(battle.raw.size() + 2048);
    bool injectedObj = false;
    bool injectedPlt = false;
    const bool replaceBlueObj = (sel.opKind >= 1 && sel.opKind <= 9); // All targeted ops get a crisp 1 km objective right on target!

    int keptRedPlatoons = 0, placedAttackers = 0;
    int trimmedRedTanks = 0;
    // Cap stock OPFOR maneuver platoons by difficulty so injected HVT/garrison forces + stock waves stay balanced
    // and keep the 512-object engine pool healthy (avoids 54+ OPFOR death-balls on Medium shaping raids).
    int maxStockRedPlt = MaxRedPlatoons(sel.difficulty, sel.opKind);
    int dynRedPids[8]{}, dynRedOwn[8]{}, dynRedCounts[8]{}, dynRedCount = 0;
    char dynRedName[32]{};
    if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
        int pf = hasDynMission ? int(dynMission.front) : 0;
        int explicitRed = hasDynMission ? int(dynMission.redFormation) : -1;
        if (!hasDynMission) {
            CampaignSnapshot dynSnap{};
            CampaignGetSnapshot(dynSnap);
            if (dynSnap.valid) pf = dynSnap.playerFront;
        }
        dynRedCount = PlanEnemyPlatoons(pf, std::min(maxStockRedPlt, 8), dynRedPids, dynRedCounts, fuelDegraded,
                                        dynRedName, sizeof dynRedName, explicitRed, dynRedOwn);
        if (dynRedCount > 0) {
            maxStockRedPlt = dynRedCount;
            LogPrintf("[DIRECTOR] Dynamic OOB: %s (front %d) supplies %d combat platoon(s)\n",
                      dynRedName, pf, dynRedCount);
        }
        // The outpost belongs to the attacking unit, which feels every vehicle lost there.
        if (defending && layout.line.dugCount) {
            const int pid = layout.line.dug[0].pid;
            int pool = PlatoonUnit(pid);
            dynamic::DynamicCampaignSlot war{};
            if (explicitRed >= 0 && explicitRed < dynamic::kMaxFormations && dynamic::current(war)) {
                dynamic::BattleLoss attacking{};
                for (int i = 0; i < dynRedCount; ++i) attacking.add(PlatoonUnit(dynRedOwn[i]), dynRedCounts[i]);
                pool = dynamic::outpostPool(war.formations[explicitRed], attacking, pool);
            }
            manifest.add(dynamic::Side::Red, objectives::callsign, pid, pool >= 0, 0, pool);
            LogPrintf("[DIRECTOR] Outpost platoon %d comes from unit type %d of the attackers\n", pid, pool);
        }
    }
    const int fuelTrimQuota = (fuelDegraded && sel.difficulty == OP_DIFF_HARD) ? 1 : 0;
    int reconTrimQuota = hasReconIntel ? 1 : 0;
    bool skippingOrderLines = false;
    int stockAllies = 0;

    for (const auto& origLine : battle.lines) {
        if ((g_board.isDefense || defending) && origLine.rfind("OBJECTIVE: RED",0)==0) continue;
        // Replace any stock OBJECTIVE: BLUE line on targeted ops so the 1 km objective always matches the chosen landmark
        if (replaceBlueObj && origLine.rfind("OBJECTIVE: BLUE", 0) == 0) {
            continue;
        }
        // Check if this line is a follow-up LOGIC:/ORDER_* directive for a skipped platoon
        bool isFollowUp = (origLine.rfind("LOGIC:", 0) == 0 || origLine.rfind("ORDER_", 0) == 0 || origLine.rfind("ADDWAYPT:",0)==0);
        if (isFollowUp) {
            if (skippingOrderLines) continue;
            // Preserve two distinct staggered waves instead of collapsing Wave 1 & Wave 2 to the same timestamp!
            int stockDelay = 0;
            if (sel.difficulty >= OP_DIFF_MEDIUM && !artyDisrupted &&
                std::sscanf(origLine.c_str(), "ORDER_WPT_SETDELAYTIME: %d", &stockDelay) == 1) {
                const int wave1Cap = (sel.difficulty == OP_DIFF_HARD) ? 150 : 210;
                const int wave2Cap = (sel.difficulty == OP_DIFF_HARD) ? 300 : 360;
                const int lateThresh = (sel.difficulty == OP_DIFF_HARD) ? 360 : 420;
                int newDelay = stockDelay;
                if (stockDelay > lateThresh) {
                    newDelay = wave2Cap;
                } else if (stockDelay > wave1Cap) {
                    newDelay = wave1Cap;
                }
                if (newDelay != stockDelay) {
                    char dbuf[64];
                    std::snprintf(dbuf, sizeof dbuf, "ORDER_WPT_SETDELAYTIME: %d\r\n", newDelay);
                    out += dbuf;
                    continue;
                }
            }
            out += origLine + "\r\n";
            continue;
        }
        skippingOrderLines = false;

        // Filter SUPPORT: lines according to Difficulty & Theater State
        if (origLine.rfind("SUPPORT:", 0) == 0) {
            int spid = 0;
            if (std::sscanf(origLine.c_str(), "SUPPORT: %d", &spid) == 1) {
                // 3-tier IADS Air Lockout (Hard missions only!)
                if (sel.difficulty == OP_DIFF_HARD) {
                    if (sel.airPolicy == AIR_POLICY_DENIED && (IsBlueHeliSupport(spid) || IsBlueFixedWingSupport(spid))) {
                        continue; // Strip ALL friendly air on Hard when IADS is ACTIVE
                    }
                    if (sel.airPolicy == AIR_POLICY_HELI_ONLY && IsBlueFixedWingSupport(spid)) {
                        continue; // Strip Fixed-Wing CAS on Hard when IADS is only DEGRADED (Heli-Only)
                    }
                }
                // The planned flight is placed relative to the relocated objective.
                if (IsRedCombatAirSupport(spid)) continue;
                if (g_board.air.weather != FlightWeather::Normal && IsBlueFixedWingSupport(spid)) continue;
                if (g_board.air.weather == FlightWeather::Storm && IsBlueHeliSupport(spid)) continue;
                if (IsRedArtySupport(spid)) {
                    if (sel.difficulty == OP_DIFF_EASY || artyDisrupted) continue;
                }
            }
        }

        // Filter/Scale PLATOON: lines (strip stock random extra Blue platoons when requisition is active)
        int overridePid = -1;
        int overrideSlot = -1;
        if (origLine.rfind("PLATOON:", 0) == 0) {
            int pid = 0, px = 0, pz = 0, phdg = 0, pform = 0, ptx = 0, ptz = 0, pc7 = 0, pslot = 0;
            int nRead = std::sscanf(origLine.c_str(), "PLATOON: %d %d %d %d %d %d %d %d %d",
                                    &pid, &px, &pz, &phdg, &pform, &ptx, &ptz, &pc7, &pslot);
            if (nRead >= 1 && IsBluePlatoonId(pid)) {
                // Keep player's own platoon (pid==0 or slot==0); strip stock random attached Blue platoons
                if (useCustomRequisition && pid != 0 && pslot != 0) {
                    skippingOrderLines = true;
                    continue;
                }
                // The tank platoon added on a hold counts as one of the attached ones.
                if (pid != 0 && pslot != 0 && defending && effectiveOpKind == 6 &&
                    ++stockAllies >= MaxAttached(sel, hasDynMission ? &dynMission : nullptr, true)) {
                    skippingOrderLines = true;
                    continue;
                }
                if (dynamicBattle && nRead == 9) {
                    if (pid == 0 && playerSlot < 0) playerSlot = pslot;
                    else manifest.add(dynamic::Side::Blue, pslot, pid, false);
                }
                if (defending && nRead==9 && pid==0) {
                    char player[128];
                    std::snprintf(player,sizeof player,"PLATOON: 0 %d %d %d %d %d %d %d %d\r\n",
                                  finalBlueX,finalBlueZ,blueHeading,pform,finalBlueX,finalBlueZ,pc7,pslot);
                    out+=player;
                    skippingOrderLines=true;
                    out+="ORDER_MODE_WAYPT:\r\n";
                    // Stay in the revetments until the player gives an order.
                    if (layout.line.ownBays() && layout.line.count) out+="ORDER_HALT:\r\nORDER_FIRE:\r\n";
                    continue;
                }
            } else if (nRead >= 1 && !IsBluePlatoonId(pid)) {
                if (keptRedPlatoons >= maxStockRedPlt) {
                    skippingOrderLines = true;
                    continue;
                }
                if (dynRedCount > 0 && keptRedPlatoons < dynRedCount) {
                    overridePid = dynRedPids[keptRedPlatoons];
                    // Stock RED repeats callsign 0. Give OOB platoons unique
                    // callsigns 0..6, clear of independent garrisons/reserves (16..22).
                    if (nRead == 9) overrideSlot = keptRedPlatoons;
                    keptRedPlatoons++;
                } else if (sel.difficulty == OP_DIFF_EASY) {
                    overridePid = LightenRedForEasy(pid);
                    keptRedPlatoons++;
                } else {
                    if (reconTrimQuota > 0 && (pid == 43 || pid == 45 || pid == 58 || pid == 59 || pid == 60)) {
                        --reconTrimQuota;
                        skippingOrderLines = true;
                        continue;
                    }
                    if (fuelDegraded) {
                        bool isRedTank = (pid >= 35 && pid <= 42);
                        if (isRedTank && trimmedRedTanks < fuelTrimQuota) {
                            ++trimmedRedTanks;
                            skippingOrderLines = true;
                            continue;
                        }
                        overridePid = DowngradeRedMbt(pid);
                    }
                    keptRedPlatoons++;
                }
                if (defending && nRead==9) {
                    // Replace the old outpost and reserve routes as a unit,
                    // otherwise the attackers still sit on the old objective.
                    skippingOrderLines=true;
                    // Don't turn stationary AAA, artillery or supply units into assault columns.
                    int role=overridePid<0 ? pid : overridePid;
                    if (role<35 || role>60 || (role>=55 && role<=57)) role=45;
                    const int index=keptRedPlatoons-1;
                    constexpr int lane[]={0,-9,9,-15,15,-5,5};
                    int ax,az;
                    const bool delayed=placedAttackers>=3;
                    // The first of the late platoons comes round the open flank.
                    const bool wide=placedAttackers==3 && sel.difficulty>=OP_DIFF_MEDIUM && flank(flankers,ax,az);
                    if (wide) ++flankers;
                    if (!wide && !approach(holdAttack+std::min(index*2,8),lane[index],ax,az)) continue;
                    ++placedAttackers;
                    const char* logic=role<=42 ? "LOGIC: LOGIC_TANK_ASSAULT" :
                                      role>=58 && role<=60 ? "LOGIC: LOGIC_RECON" : "LOGIC: LOGIC_MECH_ASSAULT";
                    const int slot = overrideSlot >= 0 ? overrideSlot : pslot;
                    if (delayed) addReserve(role,ax,az,pc7,slot,delaySec);
                    else addPlt(role,ax,az,attackHeading,6,finalBlueX,finalBlueZ,pc7,slot,logic);
                    // Only a placed, unchanged platoon came from the OOB.
                    // A substitute BMP assault column is independent.
                    if (overrideSlot >= 0)
                        manifest.add(dynamic::Side::Red, slot, role, role == overridePid, dynRedCounts[index],
                                     PlatoonUnit(dynRedOwn[index]));
                    continue;
                }
                if (overrideSlot >= 0)
                    manifest.add(dynamic::Side::Red, overrideSlot, overridePid, true, dynRedCounts[overrideSlot],
                                 PlatoonUnit(dynRedOwn[overrideSlot]));
                // Part of a dug-in formation fights from its position. The rest counterattacks.
                if (!defending && overrideSlot >= 0 && overrideSlot < layout.line.dugCount && layout.line.dug[overrideSlot].vehicles) {
                    const auto& d = layout.line.dug[overrideSlot];
                    const int hx = strongpoint::cell(d.x), hz = strongpoint::cell(d.z);
                    char held[128];
                    std::snprintf(held, sizeof held, "PLATOON: %d %d %d %d 6 %d %d %d %d\r\nLOGIC: LOGIC_MAIN_DEFENSE\r\n",
                                  overridePid, hx, hz, HeadingTo(d.fx, d.fz), hx, hz, pc7, overrideSlot);
                    out += held;
                    skippingOrderLines = true;
                    continue;
                }
            }
        }

        std::string line = ShiftLineCoords(origLine, shiftX, shiftZ, overridePid, finalBfX, finalBfZ, overrideSlot, blueHeading, attackHeading);

        if ((g_board.isDefense || defending) && line.rfind("ENGAGEMENT: RED",0)==0) {
            if (defending) {
                out += "ENGAGEMENT: RED MISSION_RED_BREAKTHRU 0 0 "+std::to_string(attackHeading)+"\r\n";
                out += "OBJECTIVE: RED OBJECTIVE_ONEKRADIUS "+std::to_string(finalObjX)+" "+std::to_string(finalObjZ)+"\r\n";
            } else {
                out += "ENGAGEMENT: RED MISSION_RED_DEFEND_POS 0 0 "+std::to_string(attackHeading)+"\r\n";
            }
            continue;
        }
        if (replaceBlueObj && !injectedObj && line.rfind("ENGAGEMENT: BLUE", 0) == 0) {
            if (defending || spoiling) {
                const char* mission=spoiling ? "DELIBERATE" : sel.opKind==6 ? "DEFEND_POS" : "DEFEND_SECTOR";
                line=std::string("ENGAGEMENT: BLUE MISSION_BLUE_")+mission+" 0 0 "+std::to_string((attackHeading+180)%360);
            }
            // For targeted offensive site-clearing raids (SEAD/Deep Strike/Fuel/Airfield/Strongpoint),
            // upgrade MISSION_BLUE_CONTACT -> MISSION_BLUE_DELIBERATE so M1TP2's victory check (0x40EDDB)
            // enforces redInObj == 0 (cannot declare early victory while SA-3s/HVTs are still alive inside the 1km objective!).
            bool requireClearObj = !defending && (effectiveOpKind == 1 || effectiveOpKind == 2 || effectiveOpKind == 3 ||
                                                  effectiveOpKind == 4 || effectiveOpKind == 7);
            if (requireClearObj) {
                size_t p = line.find("MISSION_BLUE_CONTACT");
                if (p != std::string::npos) {
                    line.replace(p, std::strlen("MISSION_BLUE_CONTACT"), "MISSION_BLUE_DELIBERATE");
                }
            }
            out += line + "\r\n";
            char obuf[128];
            std::snprintf(obuf, sizeof obuf, "OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS %d %d\r\n", finalObjX, finalObjZ);
            out += obuf;
            injectedObj = true;
            continue;
        }

        if (!injectedPlt && line.rfind("START:", 0) == 0) {
            for (const auto& il : injectLines) out += il + "\r\n";
            injectedPlt = true;
        }
        out += line + "\r\n";
    }
    if (!injectedPlt) {
        for (const auto& il : injectLines) out += il + "\r\n";
    }

    std::string outPath = gameRoot + "\\Game\\m1tp2_director_battle.txt";
    if (defending && !placedAttackers) return false;
    if (defending) LogPrintf("[DIRECTOR] Hold: the attack forms up %d m out, %d platoon(s) out of sight and %d in view\n",
                             holdAttack * 100, hiddenStarts, openStarts);
    if (!WriteTextFile(outPath, out)) return false;
    // tools/run_campaign.py can play a kept battle file of the same mission again.
    if (campaign_worker::wanted() && CopyFileA(".campaign-battle", outPath.c_str(), FALSE))
        LogPrintf("[AUTOPILOT] Kept battle file in place\n");
    g_hasActiveOffer = true;
    g_groundManifest = manifest;
    g_playerPlatoonSlot = playerSlot;
    g_activeFlight = flight;
    g_airLosses = {};
    g_seenAircraft = 0;
    LogPrintf("[DIRECTOR] Air assignment: enemy=%s pid=%d x%d NATO policy=%d weather=%d fuelShort=%d runwayShort=%d patrols=%d wing=%d/%d\n",
              flight.name(), flight.pid, flight.flights, sel.airPolicy, int(g_board.air.weather), g_board.air.fuelShort,
              g_board.air.runwayShort, g_board.air.natoPatrols, ts.wing.helicopters, ts.wing.jets);
    g_activeDefenseBoard = g_board.isDefense;

    // Update active operation info & HVT tracking mask
    g_activeOp = DirectorOpInfo{};
    g_activeOp.active = true;
    g_activeOp.opKind = effectiveOpKind;
    g_activeOp.difficulty = sel.difficulty;
    g_activeOp.airPolicy = sel.airPolicy;
    std::snprintf(g_activeOp.posture, sizeof g_activeOp.posture, "%s",
                  hasDynMission ? (dynMission.opKind == 2 ? "DEFENSE"
                                  : dynMission.opKind == 1 ? "RAID"
                                  : dynMission.opKind == 3 ? "SEIZE" : "ASSAULT")
                                : sel.posture);
    std::snprintf(g_activeOp.title, sizeof g_activeOp.title, "%s",
                  hasDynMission && dynMission.title[0] ? dynMission.title : sel.title);
    std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s",
                  hasDynMission && dynMission.sectorName[0] ? dynMission.sectorName : sel.landmark);
    std::snprintf(g_activeOp.hvts, sizeof g_activeOp.hvts, "%s", g_activeOffer.hvts);
    std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "%s", sel.allies);
    SyncRequisitionSummaryLocked();
    std::snprintf(g_activeOp.supportNote, sizeof g_activeOp.supportNote, "%s", sold ? SupportText(sel, support).c_str() :
                  (defending && effectiveOpKind != sel.opKind) ? "Assigned fire support and M109A6 artillery" : sel.supportNote);
    std::snprintf(g_activeOp.rewardNote, sizeof g_activeOp.rewardNote, "%s", g_activeOffer.rewardNote);
    std::snprintf(g_activeOp.summary, sizeof g_activeOp.summary, "%s", g_activeOffer.summary);
    std::snprintf(g_activeOp.world, sizeof g_activeOp.world, "%s", battle.world.c_str());
    g_activeOp.objGridX = finalObjX;
    g_activeOp.objGridZ = finalObjZ;

    g_hvtStatus = DirectorHvtStatus{};
    g_hvtUnitMask = HvtMaskForOp(effectiveOpKind, g_hvtStatus.label, sizeof g_hvtStatus.label);
    g_hvtStatus.active = (g_hvtUnitMask != 0);

    g_cachedRedirect = outPath;
    g_battleDirty = false;
    LogPrintf("[DIRECTOR] Built Op #%d (eff=%d def=%d) [%s] (%s) diff=%d airPol=%d redArty=%d on %s grid(%d,%d) [shift %+d,%+d] liveSite=%d -> %s\n",
              sel.opKind, effectiveOpKind, defending ? 1 : 0, sel.posture, g_activeOp.title, sel.difficulty, sel.airPolicy,
              injectedRedArty, battle.world.c_str(), finalObjX, finalObjZ, shiftX, shiftZ,
              g_pendingSite.valid ? g_pendingSite.type : 0, outPath.c_str());
    return true;
}

static bool ValidObjPtr(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000u && v < 0x80000000u;
}

static char g_customOpsOrdersBuf[4096] = {};

static void* __cdecl Hook_RenderOpsOrdersSurface(const char* stockText) {
    const char* textToUse = stockText;
    if (!g_lanOrders.empty() || (g_cfg.campaignMode == CAMPAIGN_DYNAMIC && CampaignIsActive() && !NetLanSessionActive())) {
        const char* custom = g_lanOrders.empty() ? CampaignDirectorBuildOpsOrdersText(stockText) : g_lanOrders.c_str();
        if (custom && custom[0]) {
            size_t len = std::strlen(custom) + 1;
            char* heapCopy = reinterpret_cast<char*>(reinterpret_cast<TrackedAllocFn>(addr::TrackedAlloc)(len));
            if (heapCopy) {
                std::memcpy(heapCopy, custom, len);
                char* oldPtr = mem<char*>(kVaOpsOrdersTextPtr);
                if (oldPtr) {
                    reinterpret_cast<CrtFreeFn>(addr::CrtFree)(oldPtr);
                }
                mem<char*>(kVaOpsOrdersTextPtr) = heapCopy;
                textToUse = heapCopy;
            } else {
                textToUse = custom;
            }
        }
    }
    return reinterpret_cast<RenderOpsOrdersFn>(addr::RenderOpsOrdersSurface)(textToUse);
}

} // namespace

// ==================== Public API ====================

void CampaignDirectorInstallHooks() {
    if (g_hooksInstalled) return;
    static const uint8_t kExpAddTown[5]   = {0xE8, 0xF0, 0x95, 0x03, 0x00};
    static const uint8_t kExpPostLoad[5]  = {0xE8, 0xC9, 0x98, 0x03, 0x00};
    bool ok1 = PatchRelCall(kVaCallAddTown, kExpAddTown, reinterpret_cast<void*>(&Hook_AddTown));
    bool ok2 = PatchRelCall(kVaCallPostObjectsLoad, kExpPostLoad, reinterpret_cast<void*>(&Hook_PostObjectsLoad));
    bool ok3 = InstallCallVerified(addr::CallRenderOpsOrders, addr::RenderOpsOrdersSurface,
                                   reinterpret_cast<void*>(&Hook_RenderOpsOrdersSurface));
    g_hooksInstalled = ok1 && ok2;
    LogPrintf("[DIRECTOR] Custom landmark & briefing hooks (AddTown=%s, PostObjectsLoad=%s, OpsOrders=%s) installed.\n",
              ok1 ? "OK" : "SKIP", ok2 ? "OK" : "SKIP", ok3 ? "OK" : "SKIP");
}

void CampaignDirectorOnBattleWrite() {
    // Stock writes a split battle for each machine, including on a retry.
    if (NetLanSessionActive() && !g_lanOrders.empty()) return;
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    g_groundManifest = {};
    g_playerPlatoonSlot = -1;
    objectives::planned = {};
    g_battleDirty = true;
    g_cachedRedirect.clear();
    g_parsed = ParsedBattle{};
    g_board = DirectorBoardState{};
    g_activeOp = DirectorOpInfo{};
    g_pendingSite = DynamicSiteReq{};
    g_bermAxis = {};
    g_hvtUnitMask = 0;
    g_hvtStatus = DirectorHvtStatus{};
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorOnBriefingEnter() {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !CampaignIsActive()) return;
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    const std::string& root = GetGameRoot();
    std::string bpath = root + "\\Game\\battle.txt";
    if (!FileExistsA(bpath)) bpath = "Game\\battle.txt";
    PrepareBoardLocked(bpath, root);
    LeaveCriticalSection(&g_dirLock);
}

std::string CampaignDirectorMaybeRedirectRead(const std::string& origPath, const std::string& gameRoot) {
    if (NetLanSessionActive()) return g_lanOrders.empty() ? std::string{} : g_cachedRedirect;
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !CampaignIsActive()) return {};
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    std::string res;
    if (!g_battleDirty) {
        res = g_cachedRedirect;
    } else {
        if (GenerateEnhancedBattleLocked(origPath, gameRoot)) {
            res = g_cachedRedirect;
        }
    }
    LeaveCriticalSection(&g_dirLock);
    return res;
}

int CampaignDirectorFuelBurned() { return std::exchange(g_fuelBurned, 0); }

int CampaignDirectorOnBattleFinished(bool won, bool playerKia) {
    g_fuelBurned = 0;
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !CampaignIsActive()) return 0;
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    EnsureTheaterLoadedLocked();

    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    TheaterSlot& ts = g_theaterStore.SyncForCampaign(snap);

    int bonusAdvance = 0;
    if (g_hasActiveOffer) {
        const DirectorOpOffer op = g_activeOffer;
        const bool hvtCleared = (g_hvtStatus.total > 0 && g_hvtStatus.destroyed * 100 >= g_hvtStatus.total * 60);
        const int shapeDur = ts.ShapingDuration();

        if (op.opKind==6 || op.opKind==9 || (g_activeDefenseBoard && won && !playerKia))
            ts.lastDefenseBattle = snap.totalBattles;

        // Decay existing timers before applying this battle's new outcomes
        ts.wing.finish(g_activeFlight, g_airLosses, EnemyFuelShort(ts));
        LogPrintf("[DIRECTOR] Air debrief: pid=%d observed=%d destroyed=%d wing=%d/%d refit=%d\n",
                  g_activeFlight.pid, g_seenAircraft,
                  g_airLosses.confirmed(g_activeFlight),
                  ts.wing.helicopters, ts.wing.jets, ts.wing.refit);
        ts.TickDecay();

        if (op.opKind == 1) {
            // SEAD: Full win -> Full Air (A-10 + Helis); Partial >=60% HVT kills -> Heli-Only!
            if (won && !playerKia) {
                ts.iadsStatus = IADS_SUPPRESSED;
                ts.iadsTurns = shapeDur;
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 6, 4);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "SAMs suppressed for %d battles. NATO jets and helicopters can support hard missions.",
                              shapeDur);
            } else if (hvtCleared) {
                ts.iadsStatus = IADS_DEGRADED;
                ts.iadsTurns = 2;
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 6, 3);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "%d of %d SAM targets destroyed. NATO helicopters can support hard missions for 2 battles.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "The SA-3 battery is still active. No air support on hard missions.");
            }
        } else if (op.opKind == 2) {
            // Deep Strike: SRBM & MLRS Depot
            if (won && !playerKia) {
                ts.artyDisruptedTurns = shapeDur;
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 7, 4);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Enemy artillery silenced and reserves delayed for %d battles.", shapeDur);
            } else if (hvtCleared) {
                ts.artyDisruptedTurns = 1;
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "%d of %d launchers destroyed. Enemy artillery silenced for one battle.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "The raid failed. Enemy rockets and artillery can still fire.");
            }
        } else if (op.opKind == 7) {
            // Fuel & Industrial Interdiction
            if (won && !playerKia) {
                ts.fuelDegradedTurns = shapeDur;
                g_fuelBurned = dynamic::fuel::kRaid;
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 8, 4);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Fuel depot destroyed. Weaker enemy armor and fewer flights for %d battles.", shapeDur);
            } else if (hvtCleared) {
                ts.fuelDegradedTurns = 1;
                g_fuelBurned = dynamic::fuel::kPartRaid;
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "%d of %d trucks destroyed. Weaker enemy armor and fewer flights for one battle.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "The raid failed. Enemy fuel supplies are intact.");
            }
        } else if (op.opKind == 8 || op.opKind == 9) {
            // Easy Recon / Delay Screen
            if (won && !playerKia) {
                ts.reconIntelTurns = 1;
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Recon succeeded. You get a UAV and face a lighter outpost next battle.");
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Recon failed. No intel gained.");
            }
        } else if (op.opKind == 3) {
            // Hard: Airfield Assault & Seizure
            if (won && !playerKia) {
                ts.airbaseControlTurns = 3;
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 4, 6);
                bonusAdvance = 1;
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Airfield seized. The front advances and NATO can use the airbase for 3 battles.");
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "The assault failed. The enemy still holds the airfield.");
            }
        } else if (op.opKind == 5) {
            // Hard: Coalition Armor Spearhead
            if (won && !playerKia) {
                bonusAdvance = 1;
                if (ts.iadsStatus < IADS_SUPPRESSED) {
                    ts.iadsStatus = IADS_SUPPRESSED;
                    ts.iadsTurns = 2;
                }
                ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, 6, 4);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "Breakthrough. The front advances and the SAMs are suppressed.");
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "The assault stalled. The enemy line held.");
            }
        } else if (op.opKind == 4 || op.opKind == 6) {
            // Hard: Strongpoint Assault or Fortified Defense
            if (won && !playerKia) {
                bonusAdvance = 1;
                if (op.landmarkType > 0) ts.MarkSiteCleared(op.landmarkGx, op.landmarkGz, op.landmarkType, 4);
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "%s The front advances.",
                              op.opKind == 6 ? "The position held." : "Position taken.");
            } else {
                std::snprintf(ts.lastAfterAction, sizeof ts.lastAfterAction,
                              "%s The enemy keeps the initiative.",
                              op.opKind == 6 ? "The position was lost." : "The assault failed.");
            }
        }

        // Extra objectives keep their effect, whatever became of the main one.
        const auto& goals = objectives::planned;
        for (int i = 0; i < goals.count; ++i) {
            const auto& g = goals.goals[i];
            if (g.kind != objectives::Kind::Site || !objectives::now.done[i]) continue;
            if (g.type == objectives::Sam) {
                ts.iadsStatus = IADS_SUPPRESSED;
                ts.iadsTurns = std::max(ts.iadsTurns, 2);
            } else if (g.type == objectives::Depot) ts.artyDisruptedTurns = std::max(ts.artyDisruptedTurns, 2);
            else if (g.type == objectives::Fuel) ts.fuelDegradedTurns = std::max(ts.fuelDegradedTurns, 2);
            else if (g.type == objectives::Airfield) ts.airbaseControlTurns = std::max(ts.airbaseControlTurns, 2);
            ts.MarkSiteCleared(g.gx, g.gz, g.type, 4);
        }

        g_theaterStore.Save(TheaterFile().c_str());
        LogPrintf("[DIRECTOR] PostBattle won=%d kia=%d hvt=%d/%d -> bonusAdv=%d | %s\n",
                  won ? 1 : 0, playerKia ? 1 : 0, g_hvtStatus.destroyed, g_hvtStatus.total,
                  bonusAdvance, ts.lastAfterAction);
    }

    g_hasActiveOffer = false;
    g_hvtUnitMask = 0;
    LeaveCriticalSection(&g_dirLock);
    return bonusAdvance;
}

// Observe confirmed kills while the objects exist and once more at debrief.
// A flight leaving the map or never receiving a call is not a casualty.
static int CaptureAirLossesLocked() {
    if (!g_hasActiveOffer || !g_activeFlight.pid) return 0;
    int present = 0;
    for (int i = 0, n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512); i < n; ++i) {
        auto obj = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!ValidObjPtr(reinterpret_cast<void*>(obj))) continue;
        int type = mem<int>(obj + 0x38);
        if (type != (g_activeFlight.jets() ? 14 : 9)) continue;
        int unit = mem<int>(obj + 0x74);
        if (unit != (g_activeFlight.jets() ? 70 : g_activeFlight.pid + 5)) continue;
        auto td = mem<uint32_t>(obj + 0x288);
        if (!ValidObjPtr(reinterpret_cast<void*>(td))) continue;
        auto flags = mem<uint32_t>(td + 0x30);
        if ((flags & 0xc000u) != 0x4000u) continue;
        ++present;
        g_airLosses.record(type, unit, flags, mem<uint32_t>(obj));
    }
    if (present > g_seenAircraft) {
        g_seenAircraft = present;
        LogPrintf("[DIRECTOR] Enemy aircraft observed: pid=%d count=%d\n", g_activeFlight.pid, present);
    }
    return g_airLosses.confirmed(g_activeFlight);
}

dynamic::BattleManifest CampaignDirectorBattleManifest(int playerTanks) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    dynamic::BattleManifest result{};
    if (g_hasActiveOffer) {
        result = g_groundManifest;
        // Deployment can change after synthesis. Use the actual spawn mask.
        if (playerTanks > 0)
            result.add(dynamic::Side::Blue, g_playerPlatoonSlot, 0, true, playerTanks);
    }
    LeaveCriticalSection(&g_dirLock);
    return result;
}

int CampaignDirectorCaptureAirLosses() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    int confirmed = CaptureAirLossesLocked();
    LeaveCriticalSection(&g_dirLock);
    return confirmed;
}

void CampaignDirectorTick3D() {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !g_stats.inGlide3D || !CampaignIsActive()) return;
    uint32_t nowMs = GetTickCount();
    if (nowMs - g_lastHvtTickMs < 500u) return;
    g_lastHvtTickMs = nowMs;

    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    CaptureAirLossesLocked();
    if (g_hvtUnitMask == 0) {
        LeaveCriticalSection(&g_dirLock);
        return;
    }

    int count = mem<int32_t>(addr::g_ObjectCount);
    if (count < 0 || count > 512) count = 512;
    const uint32_t playerSide = mem<uint32_t>(addr::g_PlayerSide);
    const uint32_t* slots = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(addr::g_ObjectSlots));

    int foundTotal = 0;
    int foundAlive = 0;
    for (int i = 0; i < count; ++i) {
        const uint8_t* obj = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(slots[i]));
        if (!ValidObjPtr(obj)) continue;
        int32_t objType = *reinterpret_cast<const int32_t*>(obj + 0x38);
        if (objType != 1) continue; // vehicle only
        int32_t unitType = *reinterpret_cast<const int32_t*>(obj + 0x74);
        if (unitType < 0 || unitType >= 64) continue;
        if ((g_hvtUnitMask & (1ULL << static_cast<uint32_t>(unitType))) == 0) continue;

        const uint8_t* td = *reinterpret_cast<const uint8_t* const*>(obj + 0x288);
        if (!ValidObjPtr(td)) continue;
        uint32_t sideBits = *reinterpret_cast<const uint32_t*>(td + 0x30) & 0xC000u;
        if (sideBits == playerSide) continue; // enemy HVTs only

        ++foundTotal;
        bool isAlive = (*reinterpret_cast<const uint8_t*>(td + 0x30) != 0);
        if (isAlive) {
            ++foundAlive;
        }
        if (!g_loggedHvtAudit) {
            float hx = *reinterpret_cast<const int32_t*>(obj + 0x40) / 256.0f;
            float hy = *reinterpret_cast<const int32_t*>(obj + 0x44) / 256.0f;
            float hz = *reinterpret_cast<const int32_t*>(obj + 0x48) / 256.0f;
            int32_t modelId = *reinterpret_cast<const int32_t*>(obj + 0x3C);
            uint32_t flags = *reinterpret_cast<const uint32_t*>(td + 0x30);
            LogPrintf("[DIRECTOR] HVT #%d: unit=%d pos=(%.0f,%.1f,%.0f)m grid(%.1f,%.1f) model=%d flags=0x%08X alive=%d\n",
                      foundTotal, unitType, hx, hy, hz, hx / 100.0f, hz / 100.0f, modelId, flags, isAlive ? 1 : 0);
        }
    }
    if (!g_loggedHvtAudit && foundTotal > 0) {
        g_loggedHvtAudit = true;
        int32_t objType = mem<int32_t>(0x87AAA4u);
        float ox = mem<int32_t>(0x87AAA8u) / 256.0f;
        float oz = mem<int32_t>(0x87AAACu) / 256.0f;
        LogPrintf("[DIRECTOR] HVT Audit complete: %d/%d alive | BLUE objType=%d at (%.0f,%.0f)m grid(%.1f,%.1f)\n",
                  foundAlive, foundTotal, objType, ox, oz, ox / 100.0f, oz / 100.0f);
    }

    if (foundTotal > g_hvtStatus.total) g_hvtStatus.total = foundTotal;
    if (g_hvtStatus.total > 0) {
        g_hvtStatus.alive = foundAlive;
        g_hvtStatus.destroyed = std::max(0, g_hvtStatus.total - foundAlive);
        if (!g_hvtStatus.thresholdMet && (g_hvtStatus.destroyed * 100 >= g_hvtStatus.total * 60)) {
            g_hvtStatus.thresholdMet = true;
            g_hvtStatus.justMetThreshold = true;
            if (g_activeOp.opKind == 1 || g_activeOp.opKind == 5) {
                std::snprintf(g_hvtStatus.bannerText, sizeof g_hvtStatus.bannerText,
                              "%d of %d SAM targets destroyed. Helicopters can support the next hard mission.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            } else if (g_activeOp.opKind == 2) {
                std::snprintf(g_hvtStatus.bannerText, sizeof g_hvtStatus.bannerText,
                              "%d of %d launchers destroyed. Enemy artillery will be silent next battle.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            } else {
                std::snprintf(g_hvtStatus.bannerText, sizeof g_hvtStatus.bannerText,
                              "%d of %d trucks destroyed. The enemy will be short of fuel next battle.",
                              g_hvtStatus.destroyed, g_hvtStatus.total);
            }
            LogPrintf("[DIRECTOR] %s\n", g_hvtStatus.bannerText);
        }
    }
    LeaveCriticalSection(&g_dirLock);
}

static void LimitRequisitionLocked();
void CampaignDirectorGetBoard(DirectorBoardState& out) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (g_board.ready) UpdateAirfields(g_board.air); // Control may change during rest.
    LimitRequisitionLocked();
    out = g_board;
    LeaveCriticalSection(&g_dirLock);
}

bool CampaignDirectorGetBattlePreview(BattleLayoutPreview& out) {
    out = BattleLayoutPreview{};
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (!g_board.ready || !g_parsed.valid || g_board.offerCount <= 0) {
        LeaveCriticalSection(&g_dirLock);
        return false;
    }
    int selIdx = std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1);
    const DirectorOpOffer& sel = g_board.offers[selIdx];
    dynamic::ActiveMission dynMission{};
    const bool hasDyn = (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) && dynamic::activeMission(dynMission);
    static struct PreviewCache {
        int selIdx = -1, offerGx = -1, offerGz = -1, opKind = -1;
        int dynGx = -1, dynGz = -1, dynOp = -1, dynSec = -1;
        int pbBx = -1, pbBz = -1, pbBlueX = -1, pbBlueZ = -1, pbRedX = -1, axis = 0, dynFort = -1, difficulty = -1;
        std::string world;
        BattleLayoutPreview data{};
    } s_cache;
    int dGx = hasDyn ? dynMission.gx : -1;
    int dGz = hasDyn ? dynMission.gz : -1;
    int dOp = hasDyn ? int(dynMission.opKind) : -1;
    int dSec = hasDyn ? int(dynMission.sectorIdx) : -1;
    int dAxis = hasDyn ? dynMission.axisX * 4096 + dynMission.axisZ : 0;
    // Everything about the sector and the enemy unit that shapes the prepared positions.
    int pids[8]{}, counts[8]{};
    int dFort = hasDyn ? dynMission.fortified * 256 + dynMission.damage + dynMission.owner * 1024 + dynMission.control * 4096 : -1;
    if (hasDyn) {
        const int n = PlanEnemyPlatoons(dynMission.front, MaxRedPlatoons(sel.difficulty, sel.opKind), pids, counts,
                                        EnemyFuelShort(CurrentTheater()), nullptr, 0, dynMission.redFormation);
        for (int i = 0; i < n; ++i) dFort = int(unsigned(dFort) * 131u + unsigned(pids[i] * 8 + counts[i]));
    }
    if (s_cache.data.valid &&
        s_cache.selIdx == selIdx && s_cache.offerGx == sel.objGridX && s_cache.offerGz == sel.objGridZ &&
        s_cache.opKind == sel.opKind && s_cache.dynGx == dGx && s_cache.dynGz == dGz &&
        s_cache.dynOp == dOp && s_cache.dynSec == dSec &&
        s_cache.dynFort == dFort && s_cache.difficulty == sel.difficulty &&
        s_cache.pbBlueX == g_parsed.blueX && s_cache.pbBlueZ == g_parsed.blueZ &&
        s_cache.pbRedX == g_parsed.redX && s_cache.axis == dAxis && s_cache.pbBx == g_parsed.bx && s_cache.pbBz == g_parsed.bz && s_cache.world == g_parsed.world) {
        out = s_cache.data;
        LeaveCriticalSection(&g_dirLock);
        return true;
    }
    const std::string& root = GetGameRoot();
    const ParsedBattle battle = AimBattle(g_parsed, sel, hasDyn ? &dynMission : nullptr, root);
    bool ok = ComputeBattleLayout(battle, sel, g_board.isDefense, hasDyn ? &dynMission : nullptr, root, out);
    if (ok) {
        static std::string s_lmWorld;
        static std::vector<landmarks::Landmark> s_lms;
        if (s_lmWorld != g_parsed.world) {
            s_lmWorld = g_parsed.world;
            s_lms.clear();
            std::string lmPath;
            if (!(g_cfg.enableMods && VfsResolvePath("World\\" + g_parsed.world + "\\landmarks.txt", lmPath))) {
                lmPath = root + "\\World\\" + g_parsed.world + "\\landmarks.txt";
            }
            s_lms = landmarks::loadFile(lmPath);
        }
        float dKm = 0.0f;
        if (const auto* lm = landmarks::findNearest(s_lms, out.objGridX, out.objGridZ, 65, &dKm)) {
            out.landmarkTier = lm->tier;
            out.landmarkDistKm = dKm;
            std::snprintf(out.landmarkName, sizeof out.landmarkName, "%s", lm->name);
            std::snprintf(out.landmarkBonus, sizeof out.landmarkBonus, "%s", lm->bonus);
        }
        s_cache = {selIdx, sel.objGridX, sel.objGridZ, sel.opKind, dGx, dGz, dOp, dSec,
                   g_parsed.bx, g_parsed.bz, g_parsed.blueX, g_parsed.blueZ, g_parsed.redX, dAxis, dFort, sel.difficulty, g_parsed.world, out};
    }
    LeaveCriticalSection(&g_dirLock);
    return ok;
}

static const char* RequisitionUnitLabel(int pid) {
    switch (pid) {
        case 1:  return "M1A2 Abrams (4x)";
        case 2:  return "M2A3 Bradley (4x)";
        case 3:  return "M-113A3 APC (4x)";
        case 4:  return "HMMWV TOW (2x)";
        case 5:  return "M-901 ITOW (2x)";
        case 6:  return "Avenger AA (2x)";
        case 7:  return "M5 ADV AA (2x)";
        case 8:  return "M-106 Mortar (2x)";
        case 9:  return "M3A3 CFV (3x)";
        case 10: return "HMMWV Recon (4x)";
        case 11: return "LAV-25 (4x)";
        case 12: return "LAV-AT (2x)";
        case 13: return "HMMWV TOW (3x)";
        case 14: return "AAV-7A1 APC (4x)";
        case 15: return "LAV-ADV AA (2x)";
        case 16: return "LAV-M Mortar (2x)";
        case 31: return "Challenger II (4x)";
        case 32: return "Warrior II (4x)";
        case 33: return "Leopard 2A5 (4x)";
        case 34: return "Marder II (4x)";
        case 80: return "Challenger II (2x)";
        case 81: return "Leopard 2A5 (2x)";
        default: return "Attached Plt";
    }
}

static int RequisitionUnitCost(int pid) {
    switch (pid) {
        case 1: case 31: case 33: return 6;
        case 2: case 9: case 32: case 34: case 80: case 81: return 4;
        case 5: case 7: case 11: case 12: case 13: case 15: return 3;
        default: return 2;
    }
}

int CampaignDirectorGetRequisitionCatalog(int serviceBranch, const char* world, bool isCoalition,
                                          RequisitionUnit* out, int maxOut) {
    if (!out || maxOut <= 0) return 0;
    int n = 0;
    auto push = [&](int pid, const char* role) {
        if (n < maxOut) out[n++] = {pid, RequisitionUnitCost(pid), RequisitionUnitLabel(pid), role};
    };
    std::string w = world ? ToLowerStr(world) : std::string();
    const bool euroCoal = (w == "poland" || w == "mold");
    const bool gulfCoal = (w == "iraq" || w == "egypt");

    if (isCoalition && euroCoal) {
        push(33, "MBT"); push(81, "MBT"); push(34, "IFV");
        push(80, "MBT"); push(32, "IFV");
    } else if (isCoalition && gulfCoal) {
        push(31, "MBT"); push(80, "MBT"); push(32, "IFV");
    }

    if (serviceBranch == 1) { // USMC
        push(1,  "MBT");
        push(11, "Recon");
        push(12, "ATGM");
        push(15, "AA");
        push(13, "ATGM");
        push(14, "APC");
        push(16, "Mortar");
        push(4,  "ATGM");
    } else { // US Army (2=Army, 3=Army Future)
        push(1,  "MBT");
        push(2,  "IFV");
        push(9,  "Cav");
        push(5,  "ATGM");
        push(7,  "AA");
        push(13, "ATGM");
        push(6,  "AA");
        push(10, "Scout");
        push(8,  "Mortar");
        push(3,  "APC");
    }
    if (!isCoalition && euroCoal) {
        push(81, "MBT"); push(34, "IFV");
    } else if (!isCoalition && gulfCoal) {
        push(80, "MBT"); push(32, "IFV");
    }
    return n;
}

void SyncRequisitionSummaryLocked() {
    if (!g_board.ready || g_board.offerCount <= 0) return;
    int idx = std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1);
    if (g_board.useStockAllies) {
        std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "%s", g_board.offers[idx].allies);
        return;
    }
    if (g_board.reqCount <= 0) {
        std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "Organic Platoon Only (0/%d pts)", g_board.reqBudget);
        return;
    }
    std::string s;
    for (int i = 0; i < g_board.reqCount && i < 3; ++i) {
        if (i > 0) s += " + ";
        s += RequisitionUnitLabel(g_board.reqPids[i]);
    }
    std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "%s", s.c_str());
}

static int DynamicCityReqBonus() {
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC) return 0;
    dynamic::DynamicCampaignSlot slot{};
    if (!dynamic::current(slot) || !slot.worldInitialized) return 0;
    // A NATO fuel shortage keeps one platoon point at home.
    return dynamic::computeTheaterBonuses(slot.sectors, dynamic::Side::Blue).reqBudgetBonus() -
           int(slot.ledger.isShort(dynamic::Side::Blue));
}

// The limit follows the mission on the map, so a list made for another mission may have to shrink.
static void LimitRequisitionLocked() {
    if (!g_board.ready || g_board.offerCount <= 0) return;
    dynamic::ActiveMission mission{};
    const bool has = g_cfg.campaignMode == CAMPAIGN_DYNAMIC && dynamic::activeMission(mission);
    g_board.reqMax = MaxAttached(g_board.offers[std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1)], has ? &mission : nullptr);
    if (g_board.reqCount <= g_board.reqMax) return;
    while (g_board.reqCount > g_board.reqMax)
        g_board.reqSpent = std::max(0, g_board.reqSpent - RequisitionUnitCost(g_board.reqPids[--g_board.reqCount]));
    g_battleDirty = true;
    SyncRequisitionSummaryLocked();
}

static void RefreshRequisitionBudgetLocked() {
    const DirectorOpOffer& sel = g_board.offers[std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1)];
    g_board.reqBudget = ((sel.opKind == 5) ? 8
                      : (sel.difficulty == OP_DIFF_EASY) ? 3
                      : (sel.difficulty == OP_DIFF_MEDIUM) ? 5 : 7) + DynamicCityReqBonus();
}

// A random mix that uses as many of the free points as the platoon limit allows. No platoon type twice.
static void RollRequisitionLocked(bool coalition) {
    static std::mt19937 dice{std::random_device{}()};
    RequisitionUnit units[20]{};
    const int n = CampaignDirectorGetRequisitionCatalog(g_board.serviceBranch, g_board.world, coalition, units, 20);
    int best = 0, ties = 0;
    unsigned chosen = 0;
    for (unsigned mix = 1; mix < 1u << n; ++mix) {
        int count = 0, cost = 0;
        for (int i = 0; i < n; ++i) if (mix >> i & 1) ++count, cost += units[i].cost;
        if (count > g_board.reqMax || cost > g_board.reqBudget || cost < best) continue;
        if (cost > best) best = cost, ties = 0;
        if (dice() % unsigned(++ties) == 0) chosen = mix; // every mix with the most points is as likely
    }
    for (int i = 0; i < n; ++i) if (chosen >> i & 1) g_board.reqPids[g_board.reqCount++] = units[i].pid;
    g_board.reqSpent = best;
}

static void ApplyRequisitionPresetLocked(int presetIdx) {
    if (!g_board.ready || g_board.offerCount <= 0) return;
    int idx = std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1);
    const DirectorOpOffer& sel = g_board.offers[idx];
    RefreshRequisitionBudgetLocked();
    LimitRequisitionLocked();
    g_board.reqPresetIdx = presetIdx;
    g_board.reqCount = 0;
    g_board.reqSpent = 0;
    g_battleDirty = true;

    if (presetIdx == 3 && g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
        g_board.useStockAllies = false;
        RollRequisitionLocked(sel.opKind == 5);
        SyncRequisitionSummaryLocked();
        return;
    }
    if (presetIdx == 3) {
        g_board.useStockAllies = true;
        SyncRequisitionSummaryLocked();
        return;
    }
    g_board.useStockAllies = false;

    auto addUnit = [&](int pid) {
        int c = RequisitionUnitCost(pid);
        if (g_board.reqCount < g_board.reqMax && g_board.reqSpent + c <= g_board.reqBudget) {
            g_board.reqPids[g_board.reqCount++] = pid;
            g_board.reqSpent += c;
        }
    };

    const bool usmc = (g_board.serviceBranch == 1);
    const bool isCoal = (sel.opKind == 5);
    const bool euroCoal = (ToLowerStr(g_board.world) == "poland" || ToLowerStr(g_board.world) == "mold");
    const int b = g_board.reqBudget;

    if (presetIdx == 0) { // Balanced Combined Arms
        if (isCoal && b >= 8) {
            if (euroCoal) { addUnit(81); addUnit(34); } // 2x Leopard 2A5 (4) + Marder II (4)
            else          { addUnit(80); addUnit(32); } // 2x Challenger II (4) + Warrior II (4)
        } else if (usmc) {
            if (b >= 7)      { addUnit(11); addUnit(15); } // LAV-25 (3) + LAV-ADV (3)
            else if (b >= 5) { addUnit(11); addUnit(14); } // LAV-25 (3) + AAV-7A1 (2)
            else             { addUnit(11); }              // LAV-25 (3)
        } else {
            if (b >= 7)      { addUnit(2); addUnit(7); }   // M2A3 Bradley (4) + M5 ADV (3)
            else if (b >= 5) { addUnit(2); }               // M2A3 Bradley (4)
            else             { addUnit(5); }               // M-901 ITOW (3)
        }
    } else if (presetIdx == 1) { // Heavy Armor / Firepower
        if (isCoal && b >= 8) {
            addUnit(euroCoal ? 33 : 31); // 4x Leopard 2A5 / Challenger II (6)
            addUnit(usmc ? 4 : 6);       // HMMWV TOW / Avenger (2)
        } else if (b >= 7) {
            addUnit(1);                  // 4x M1A2 Abrams (6)
        } else if (b >= 5) {
            if (usmc) { addUnit(12); addUnit(4); }         // LAV-AT (3) + HMMWV TOW (2)
            else      { addUnit(9); }                      // M3A3 CFV (4)
        } else {
            addUnit(usmc ? 12 : 5);                        // LAV-AT / M-901 ITOW (3)
        }
    } else if (presetIdx == 2) { // Anti-Air / ATGM Screen
        if (usmc) {
            if (b >= 7)      { addUnit(15); addUnit(12); addUnit(4); } // LAV-ADV (3) + LAV-AT (3) + TOW (2 if 8)
            else if (b >= 5) { addUnit(15); addUnit(4); }              // LAV-ADV (3) + TOW (2)
            else             { addUnit(15); }                          // LAV-ADV (3)
        } else {
            if (b >= 7)      { addUnit(7); addUnit(5); }   // M5 ADV (3) + M-901 ITOW (3)
            else if (b >= 5) { addUnit(7); addUnit(6); }   // M5 ADV (3) + Avenger (2)
            else             { addUnit(7); }               // M5 ADV (3)
        }
    }
    SyncRequisitionSummaryLocked();
}

void CampaignDirectorApplyRequisitionPreset(int presetIdx) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    ApplyRequisitionPresetLocked(presetIdx);
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorAdjustRequisitionUnit(int pid, int delta) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (g_board.ready && g_board.offerCount > 0 && pid > 0) {
        g_board.useStockAllies = false;
        g_board.reqPresetIdx = -1; // Custom
        int cost = RequisitionUnitCost(pid);
        if (delta > 0) {
            // Presets only use the free allowance. Only explicit additions may cost CP.
            int limit = g_board.reqBudget;
            dynamic::DynamicCampaignSlot slot{};
            if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC && dynamic::current(slot) && slot.worldInitialized)
                limit += dynamic::spending::extraBudget(slot.economy.commandPoints -
                                                         dynamic::spending::supportCost(g_board.support));
            if (g_board.reqCount < g_board.reqMax && g_board.reqSpent + cost <= limit) {
                g_board.reqPids[g_board.reqCount++] = pid;
                g_board.reqSpent += cost;
                g_battleDirty = true;
            }
        } else if (delta < 0) {
            for (int i = g_board.reqCount - 1; i >= 0; --i) {
                if (g_board.reqPids[i] == pid) {
                    for (int j = i; j + 1 < g_board.reqCount; ++j) g_board.reqPids[j] = g_board.reqPids[j + 1];
                    --g_board.reqCount;
                    g_board.reqSpent = std::max(0, g_board.reqSpent - cost);
                    g_battleDirty = true;
                    break;
                }
            }
        }
        SyncRequisitionSummaryLocked();
    }
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorSetSupport(int support) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (g_board.ready && g_board.support != support) {
        g_board.support = support;
        g_battleDirty = true;
    }
    LeaveCriticalSection(&g_dirLock);
}

bool CampaignDirectorDesertWorld() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    const bool desert = IsCurrentWorldDesert();
    LeaveCriticalSection(&g_dirLock);
    return desert;
}

void CampaignDirectorSelectOffer(int idx) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (g_board.ready && idx >= 0 && idx < g_board.offerCount && idx != g_board.selectedIdx) {
        g_board.selectedIdx = idx;
        g_board.support = 0;
        g_battleDirty = true; // Re-synthesize battle.txt on next read for new selection
        const DirectorOpOffer& sel = g_board.offers[idx];
        g_activeOp = DirectorOpInfo{};
        g_activeOp.active = true;
        g_activeOp.opKind = sel.opKind;
        g_activeOp.difficulty = sel.difficulty;
        g_activeOp.airPolicy = sel.airPolicy;
        std::snprintf(g_activeOp.posture, sizeof g_activeOp.posture, "%s", sel.posture);
        std::snprintf(g_activeOp.title, sizeof g_activeOp.title, "%s", sel.title);
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s", sel.landmark);
        std::snprintf(g_activeOp.hvts, sizeof g_activeOp.hvts, "%s", sel.hvts);
        std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "%s", sel.allies);
    SyncRequisitionSummaryLocked();
        std::snprintf(g_activeOp.supportNote, sizeof g_activeOp.supportNote, "%s", sel.supportNote);
        std::snprintf(g_activeOp.rewardNote, sizeof g_activeOp.rewardNote, "%s", sel.rewardNote);
        std::snprintf(g_activeOp.summary, sizeof g_activeOp.summary, "%s", sel.summary);
        std::snprintf(g_activeOp.world, sizeof g_activeOp.world, "%s", g_board.world);
        g_activeOp.objGridX = sel.objGridX;
        g_activeOp.objGridZ = sel.objGridZ;
        // Refresh requisition budget & preset for the newly selected mission difficulty
        ApplyRequisitionPresetLocked(g_board.reqPresetIdx == 3 ? 3 : 0);
        LogPrintf("[DIRECTOR] Player selected Offer #%d: [%s] %s (req budget=%d pts)\n",
                  idx, sel.posture, sel.title, g_board.reqBudget);
    } else if (g_board.ready && idx == g_board.selectedIdx && g_board.offerCount > 0) {
        // The same kind of operation, but cities or fuel may have changed hands meanwhile.
        RefreshRequisitionBudgetLocked();
        SyncRequisitionSummaryLocked();
    }
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorRestartTheater() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    EnsureTheaterLoadedLocked();
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (snap.valid) {
        g_theaterStore.SyncForCampaign(snap).Restart(snap);
        g_theaterStore.Save(TheaterFile().c_str());
        LogPrintf("[DIRECTOR] New war: SAMs, air wing and cleared sites start over\n");
    }
    LeaveCriticalSection(&g_dirLock);
    CampaignDirectorOnBriefingEnter();
}

bool CampaignDirectorRebuildForSelectedMission() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    g_battleDirty = true;
    const std::string root = GetGameRoot();
    bool ok = GenerateEnhancedBattleLocked(root + "\\Game\\battle.txt", root);
    LeaveCriticalSection(&g_dirLock);
    return ok;
}

void CampaignDirectorGetTheaterSummary(DirectorTheaterSummary& out) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    EnsureTheaterLoadedLocked();
    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    if (snap.valid) {
        TheaterSlot& ts = g_theaterStore.SyncForCampaign(snap);
        FillTheaterSummary(ts, out);
    } else {
        out = DirectorTheaterSummary{};
    }
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorGetOp(DirectorOpInfo& out) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    out = g_activeOp;
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorGetHvtStatus(DirectorHvtStatus& out, bool consumeJustMet) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    out = g_hvtStatus;
    if (consumeJustMet) g_hvtStatus.justMetThreshold = false;
    LeaveCriticalSection(&g_dirLock);
}

static std::string SanitizeOpordFont(const char* src) {
    // M1TP2's yellow OPORD bitmap font omits '+', '&', '[', ']', '>' glyphs — convert to clean font-safe ASCII
    std::string out;
    if (!src) return out;
    out.reserve(std::strlen(src) + 16);
    for (const char* p = src; *p; ++p) {
        if (p[0] == '-' && p[1] == '>') { out += "to"; ++p; }
        else if (*p == '+')             { out += "plus "; }
        else if (*p == '&')             { out += "and"; }
        else if (*p == '[')             { out += "("; }
        else if (*p == ']')             { out += ")"; }
        else if (*p == '|')             { out += "/"; }
        else                            { out.push_back(*p); }
    }
    return out;
}

const char* CampaignDirectorBuildOpsOrdersText(const char* stockText) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    if (!g_board.ready || g_board.offerCount <= 0) {
        LeaveCriticalSection(&g_dirLock);
        return stockText;
    }

    int idx = std::clamp(g_board.selectedIdx, 0, g_board.offerCount - 1);
    const DirectorOpOffer& sel = g_board.offers[idx];
    const DirectorTheaterSummary& th = g_board.theater;

    // Preserve authentic DTG header from line 1 of stockText if present
    char dtgLine[96] = "DTG DYNAMIC OPS ORDER";
    if (stockText && stockText[0]) {
        const char* nl = std::strpbrk(stockText, "\r\n");
        size_t n = nl ? static_cast<size_t>(nl - stockText) : std::strlen(stockText);
        if (n > 4 && n < sizeof(dtgLine) - 1) {
            std::memcpy(dtgLine, stockText, n);
            dtgLine[n] = '\0';
        }
    }

    dynamic::ActiveMission dynMission{};
    const bool hasDynMission = (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) && dynamic::activeMission(dynMission);
    const bool dynHold = hasDynMission && dynMission.opKind == 2;

    static const char* kDiffStr[3] = { "EASY", "MEDIUM", "HARD" };
    const char* diffLabel = hasDynMission
        ? (dynHold ? "DEFENSE"
           : dynMission.opKind == 1 ? "RAID"
           : dynMission.opKind == 3 ? "SEIZE" : "ASSAULT")
        : (sel.opKind == 6 ? "HARD DEFENSE" : kDiffStr[std::clamp(sel.difficulty, 0, 2)]);

    const bool storm = g_board.air.weather == FlightWeather::Storm;
    const auto flight = g_board.air.plan(sel.difficulty, hasDynMission ? dynMission.sectorIdx : sel.opKind, dynHold,
                                         hasDynMission && (g_board.support & dynamic::spending::AirCover));
    const char* iadsLine = (th.iadsStatus == 2 && th.iadsTurns > 0) ? "suppressed"
                         : (th.iadsStatus == 1 && th.iadsTurns > 0) ? "degraded, helicopters only"
                         : "active";

    const char* artyStatus = (th.artyDisruptedTurns > 0)
        ? "Enemy artillery is silenced and reserves are delayed."
        : "Enemy artillery and reserves are operational.";

    const char* fuelStatus = (th.fuelDegradedTurns > 0 || g_board.air.fuelShort)
        ? " Fuel shortages limit enemy armor and aircraft."
        : "";

    const char* reconStatus = (th.reconIntelTurns > 0 || (hasDynMission && dynMission.intel >= dynamic::spending::kReconIntel))
        ? " A recon UAV is on station."
        : "";

    const int ordGx = (hasDynMission && g_activeOp.active) ? g_activeOp.objGridX
                    : (hasDynMission && dynMission.gx > 0) ? dynMission.gx : sel.objGridX;
    const int ordGz = (hasDynMission && g_activeOp.active) ? g_activeOp.objGridZ
                    : (hasDynMission && dynMission.gz > 0) ? dynMission.gz : sel.objGridZ;

    std::string titleClean   = SanitizeOpordFont(hasDynMission && dynMission.title[0] ? dynMission.title : sel.title);
    std::string siteClean    = SanitizeOpordFont(hasDynMission && dynMission.sectorName[0] ? dynMission.sectorName : sel.landmark);
    std::string hvtsClean;
    if (hasDynMission) {
        if (dynHold) {
            hvtsClean = SanitizeOpordFont(dynMission.redName[0] ? dynMission.redName : "Enemy armor")
                        + " attacking with armor and mechanized infantry";
        } else if (dynMission.redName[0]) {
            hvtsClean = SanitizeOpordFont(dynMission.redName) + " holding the sector";
        } else {
            hvtsClean = SanitizeOpordFont(sel.hvts);
        }
    } else {
        hvtsClean = SanitizeOpordFont(sel.hvts);
    }
    std::string alliesClean  = SanitizeOpordFont(hasDynMission && dynMission.blueName[0] ? dynMission.blueName
                                                 : (sel.allies[0] ? sel.allies : "Your task force"));
    std::string supClean     = SanitizeOpordFont(hasDynMission && dynamic::spending::sellsSupport(sel.difficulty, dynMission.finale)
                                                 ? SupportText(sel, g_board.support).c_str()
                                                 : dynHold && sel.opKind != 6 && sel.opKind != 9
                                                 ? "Assigned fire support and M109A6 artillery"
                                                 : hasDynMission && dynMission.finale && sel.difficulty == OP_DIFF_HARD
                                                 ? finalBattleSupport(finalBattleAir(sel.airPolicy, storm), storm) : sel.supportNote);
    std::string sumClean;
    if (hasDynMission) {
        char mbuf[256];
        if (dynHold)
            std::snprintf(mbuf, sizeof mbuf, "Hold %s at grid %d %d. You start on the line between the sector and the enemy.",
                          siteClean.c_str(), ordGx, ordGz);
        else if (dynMission.opKind == 1) {
            const char* target = sel.opKind == 1 ? "SA-3 battery and radar"
                               : sel.opKind == 2 ? "missile and artillery depot"
                               : sel.opKind == 7 ? "fuel convoy and depot" : "outpost";
            std::snprintf(mbuf, sizeof mbuf, "Raid the enemy %s near %s at grid %d %d.",
                          target, siteClean.c_str(), ordGx, ordGz);
        }
        else if (dynMission.opKind == 3)
            std::snprintf(mbuf, sizeof mbuf, "Seize %s at grid %d %d and clear the objective.",
                          siteClean.c_str(), ordGx, ordGz);
        else
            std::snprintf(mbuf, sizeof mbuf, "Take %s at grid %d %d and push the enemy back.",
                          siteClean.c_str(), ordGx, ordGz);
        sumClean = mbuf;
    } else {
        sumClean = SanitizeOpordFont(sel.summary);
    }
    std::string rewardClean;
    if (hasDynMission) {
        char rbuf[160];
        std::snprintf(rbuf, sizeof rbuf, "Win for %d CP and more control of %s.",
                      dynMission.rewardCp, siteClean.c_str());
        rewardClean = rbuf;
        if (dynMission.opKind == 1) rewardClean += " " + SanitizeOpordFont(sel.rewardNote);
    } else {
        rewardClean = SanitizeOpordFont(sel.rewardNote);
    }

    // Every numbered objective with its grid and what it brings.
    std::string goalLines;
    BattleLayoutPreview layout{};
    if (hasDynMission || !g_board.isDefense) {
        const ParsedBattle aimed = AimBattle(g_parsed, sel, hasDynMission ? &dynMission : nullptr, GetGameRoot());
        ComputeBattleLayout(aimed, sel, g_board.isDefense, hasDynMission ? &dynMission : nullptr, GetGameRoot(), layout);
    }
    for (int i = 0; i < layout.goals.count; ++i) {
        const auto& g = layout.goals.goals[i];
        char line[200];
        if (g.kind == objectives::Kind::Main)
            std::snprintf(line, sizeof line, "   Objective %d - %s %s, grid %d %d. Wins the battle%s.\n",
                          i + 1, layout.goals.hold ? "Hold" : "Clear", SanitizeOpordFont(g.name).c_str(), g.gx, g.gz,
                          layout.goals.sites() && !layout.goals.hold ? (" and " + objectives::worth(layout.goals, i)).c_str() : "");
        else if (g.kind == objectives::Kind::Bunkers)
            std::snprintf(line, sizeof line, "   Objective %d (optional) - Destroy the bunkers, grid %d %d.\n", i + 1, g.gx, g.gz);
        else
            std::snprintf(line, sizeof line, "   Objective %d (optional) - Clear %s, grid %d %d. Worth %s.\n", i + 1,
                          SanitizeOpordFont(g.name).c_str(), g.gx, g.gz, objectives::worth(layout.goals, i).c_str());
        goalLines += line;
    }
    if (hasDynMission && layout.goals.sites()) {
        char line[200];
        if (NetLanSessionActive()) std::snprintf(line, sizeof line, "   Lose the whole platoon and the sector stays contested.\n");
        else std::snprintf(line, sizeof line, "   Lose the whole platoon and the sector stays contested.\n"
                      "   An ammo truck can follow the main objective for %d CP. Call it with Ctrl-A.\n", dynamic::spending::kResupplyCp);
        goalLines += line;
    }

    if (layout.goals.hold)
        goalLines += "   Armor is dug in at objective 2, with infantry. Every vehicle you destroy there counts, even if you don't take it.\n";

    const bool isDefenseOrder = dynHold || (!hasDynMission && (sel.opKind == 6 || sel.opKind == 9));

    std::snprintf(g_customOpsOrdersBuf, sizeof g_customOpsOrdersBuf,
        "%s\n"
        "OPERATION - %s (%s)\n\n"
        "1. SITUATION.\n"
        "   A. ENEMY FORCES\n"
        "   %s - %s at grid %d %d.\n"
        "   %s - %s.\n"
        "   Enemy SAMs - %s. Enemy air - %s.\n"
        "   %s%s\n\n"
        "   B. FRIENDLY FORCES\n"
        "   Your M1A2 platoon leads the task force.\n"
        "   Attachments - %s.%s\n\n"
        "   C. SUPPORT UNITS\n"
        "   %s.\n\n"
        "2. MISSION.\n"
        "   %s\n%s\n"
        "3. EXECUTION.\n"
        "   Each objective has a 1 km radius. Plan your route and attachments in the battle planner.\n"
        "   %s\n\n"
        "4. RESULT.\n"
        "   %s\n",
        dtgLine,
        titleClean.c_str(), diffLabel,
        isDefenseOrder ? "Hold" : "Objective", siteClean.c_str(), ordGx, ordGz,
        isDefenseOrder ? "Main threat" : "Targets",
        hvtsClean.c_str(),
        iadsLine, flight.name(),
        artyStatus, fuelStatus,
        alliesClean.c_str(), reconStatus,
        supClean.c_str(),
        sumClean.c_str(), goalLines.c_str(),
        flight.pid && !flight.jets() && dynHold ? "Expect attack helicopters. Without air defense on the line they will press their attack."
            : flight.pid ? "Expect enemy aircraft. Keep air defense close."
            : isDefenseOrder ? (th.artyDisruptedTurns > 0 || sel.difficulty == OP_DIFF_EASY
                ? "Keep the enemy out of the objective. A second wave will follow."
                : "Expect shelling and smoke, fast BTRs on a flank and then a second wave. Fire, then move before the shells land.")
            : "Suppress with artillery, screen with smoke, then clear the objective.",
        rewardClean.c_str());

    LeaveCriticalSection(&g_dirLock);
    return g_customOpsOrdersBuf;
}

bool coop::freeze(Mission& out) {
    if (!g_hasActiveOffer || g_battleDirty || !g_bermAxis.valid) return false;
    ParsedBattle pb{};
    if (!ParseStockBattle(g_cachedRedirect, pb) || !pb.hasBlue ||
        pb.raw.find("MACHINE: 1") == std::string::npos || pb.raw.find("SIDE: 0") == std::string::npos)
        return false;
    // Only the host loads the full Director battle. Stock's last-seat RED
    // assignment would otherwise spawn a second set of enemy platoons.
    if (pb.raw.find("RUNAI: RED") == std::string::npos) {
        pb.raw.insert(pb.raw.find("SIDE: 0"), "RUNAI: RED\r\n");
        if (!WriteTextFile(g_cachedRedirect,pb.raw)) return false;
    }
    std::snprintf(out.world,sizeof out.world,"%s",ToLowerStr(pb.world).c_str());
    out.x=pb.bx; out.z=pb.bz; out.hour=pb.tm; out.weather=pb.wx; out.visibility=pb.vis;
    out.site=g_pendingSite.valid ? g_pendingSite.type : 0;
    out.siteX=g_pendingSite.x256; out.siteZ=g_pendingSite.z256; out.facing=g_pendingSite.facingRad;
    out.defending=g_bermAxis.defending; out.blueX=g_bermAxis.blueX; out.blueZ=g_bermAxis.blueZ;
    out.dx=g_bermAxis.dirX; out.dz=g_bermAxis.dirZ;
    const char* orders=CampaignDirectorBuildOpsOrdersText(nullptr);
    if (!orders || !*orders) return false;
    std::snprintf(out.orders,sizeof out.orders,"%s",orders);
    for (char& c:out.orders) if (static_cast<unsigned char>(c)>126) c=' ';
    if (!out.valid()) return false;
    g_lanOrders=out.orders;
    return true;
}

bool coop::accept(const Mission& in,const std::string* battle) {
    const auto text=!in.valid() ? std::string{} : battle ? *battle : in.wingmanBattle();
    if (text.empty()) return false;
    const auto path=GetGameRoot()+(battle ? "\\Game\\m1tp2_range_battle.txt" : "\\Game\\m1tp2_wingman_battle.txt");
    if (!WriteTextFile(path,text)) return false;
    CampaignDirectorReset();
    objectives::planned={};
    objectives::now={};
    strongpoint::planned={};
    g_cachedRedirect=path;
    g_lanOrders=in.orders;
    g_battleDirty=false;
    g_pendingSite={in.site!=0,in.site,in.siteX,in.siteZ,in.facing};
    if (!in.range[0]) g_bermAxis={true,in.defending!=0,in.blueX,in.blueZ,in.dx,in.dz};
    std::snprintf(g_activeOp.world,sizeof g_activeOp.world,"%s",in.world);
    return true;
}

void CampaignDirectorReset() {
    g_lanOrders.clear();
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    g_battleDirty = true;
    g_cachedRedirect.clear();
    g_parsed = ParsedBattle{};
    g_board = DirectorBoardState{};
    g_activeOffer = DirectorOpOffer{};
    g_hasActiveOffer = false;
    g_activeOp = DirectorOpInfo{};
    g_pendingSite = DynamicSiteReq{};
    g_bermAxis = {};
    g_hvtUnitMask = 0;
    g_hvtStatus = DirectorHvtStatus{};
    LeaveCriticalSection(&g_dirLock);
}

} // namespace m1
