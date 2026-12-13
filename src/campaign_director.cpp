#include "campaign_director.h"
#include "campaign_hud.h"
#include "vfs_mod.h"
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

namespace {

// ==================== Verified M1TP2.exe v1.2 Engine Addresses ====================
constexpr uintptr_t kVaCallAddTown         = 0x40C5EBu; // e8 f0 95 03 00 -> call 0x445be0
constexpr uintptr_t kVaCallPostObjectsLoad = 0x40C612u; // e8 c9 98 03 00 -> call 0x445ee0
constexpr uintptr_t kVaAddTown             = 0x445BE0u; // void __cdecl AddTown(int x256, int z256, int type)
constexpr uintptr_t kVaPostObjectsLoad     = 0x445EE0u; // void __cdecl PostObjectsLoad()
constexpr uintptr_t kVaAddRoad             = 0x444F40u; // void __cdecl AddRoad(int type, int x1, int z1, int x2, int z2)
constexpr uintptr_t kVaSpawnBuilding       = 0x441E10u; // void __cdecl SpawnBuilding(int bldgId, int x256, int z256, int hdgBam)

constexpr uintptr_t kVaBoxMinX             = 0x4B0134u;
constexpr uintptr_t kVaBoxMaxX             = 0x4B0138u;
constexpr uintptr_t kVaBoxMinZ             = 0x4B013Cu;
constexpr uintptr_t kVaBoxMaxZ             = 0x4B0140u;
constexpr uintptr_t kVaTownCount           = 0x4B01CCu;
constexpr uintptr_t kVaTownList            = 0x671610u; // stride 12: { int type, int x256, int z256 }

// Verified BuildingTable[69] IDs (0x46CCB8, stride 60)
constexpr int kBldgWare   = 19; // ware_1.3dz  (21.6 x 18.0 x 4.0m)
constexpr int kBldgGarage = 20; // garag_1.3dz (10.4 x 6.4 x 3.6m)
constexpr int kBldgOff2   = 22; // off_2.3dz   (19.4 x 7.2 x 7.9m)
constexpr int kBldgSilo   = 24; // silo_1.3dz  (5.5 x 9.4 x 4.6m)
constexpr int kBldgTower  = 25; // tower_1.3dz (13.7 x 10.7 x 12.2m)
constexpr int kBldgTent   = 27; // tent_1.3dz  (6.2 x 6.3 x 4.0m)
constexpr int kBldgMehos3 = 29; // mehos_3.3dz
constexpr int kBldgMehos1 = 31; // mehos_1.3dz
constexpr int kBldgMehos2 = 32; // mehos_2.3dz
constexpr int kBldgMehos4 = 33; // mehos_4.3dz
constexpr int kBldgEmp1   = 42; // emp_1.3dz   (10.6 x 1.8 x 4.2m heavy berm / revetment)
constexpr int kBldgEmp2   = 43; // emp_2.3dz   (6.1 x 1.0 x 2.4m sandbag / AAA pit)
constexpr int kBldgRadio  = 51; // radio_1.3dz (tall radio tower)
constexpr int kBldgMicro  = 53; // micro_1.3dz (tall microwave / radar tower)
constexpr int kBldgPalm1  = 63; // palm_1.3dz
constexpr int kBldgPalm2  = 64; // palm_2.3dz

using AddTownFn         = void(__cdecl*)(int, int, int);
using PostObjectsLoadFn = void(__cdecl*)();
using AddRoadFn         = void(__cdecl*)(int, int, int, int, int);
using SpawnBuildingFn   = void(__cdecl*)(int, int, int, int);

struct DynamicSiteReq {
    bool valid = false;
    int  type = 0;      // 6=SAM Site, 7=FOB/Missile Depot, 10=Defensive Hull-Down Line
    int  x256 = 0;      // world coordinate in 256 = 1m units
    int  z256 = 0;
    float facingRad = 0.0f; // used for TOWN 10 hull-down line orientation
};

CRITICAL_SECTION g_dirLock;
bool g_dirLockInit = false;
bool g_battleDirty = true;
bool g_hooksInstalled = false;
int  g_lastOpKind = 0;
int  g_seqCounter = 0;
std::string g_cachedRedirect;
DirectorOpInfo g_activeOp{};
DynamicSiteReq g_pendingSite{};

void EnsureLock() {
    if (!g_dirLockInit) {
        InitializeCriticalSection(&g_dirLock);
        g_dirLockInit = true;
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
    if (cur < 0 || cur >= 30) return; // stay safely inside stock 2D town list capacity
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

// Build custom military/industrial landmarks natively using M1TP2's own AddRoad & SpawnBuilding
static void BuildCustomTown(int x256, int z256, int type, float facingRad = 0.0f) {
    if (!InActiveBattleBox(x256, z256)) return;

    if (type == 6) {
        // TOWN 6: Fortified SA-3 SAM Site (classic 5-berm Soviet star ring + radar/radio + tents + AAA pits)
        RegisterMapTownIcon(x256, z256, 3);
        SpawnRoadM(2, x256, z256, 0.0f, 110.0f, 0.0f, -15.0f);
        const float ringR = 55.0f;
        for (int k = 0; k < 5; ++k) {
            float a0 = k * 6.2831853f / 5.0f;
            float a1 = (k + 1) * 6.2831853f / 5.0f;
            SpawnRoadM(2, x256, z256,
                       std::cos(a0) * ringR, std::sin(a0) * ringR,
                       std::cos(a1) * ringR, std::sin(a1) * ringR);
            float deg = a0 * 57.29578f + 90.0f;
            SpawnBldgM(kBldgEmp1, x256, z256,
                       std::cos(a0) * (ringR + 8.0f), std::sin(a0) * (ringR + 8.0f), deg);
        }
        SpawnBldgM(kBldgMicro, x256, z256, -14.0f, -10.0f, 0.0f);
        SpawnBldgM(kBldgRadio, x256, z256,  14.0f, -10.0f, 0.0f);
        SpawnBldgM(kBldgTent,  x256, z256, -16.0f,  14.0f, 15.0f);
        SpawnBldgM(kBldgTent,  x256, z256,  16.0f,  14.0f, -15.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256, -48.0f,  48.0f, 45.0f);
        SpawnBldgM(kBldgEmp2,  x256, z256,  48.0f,  48.0f, 315.0f);
        LogPrintf("[WORLD] Built TOWN 6 (Fortified SAM Site) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 7) {
        // TOWN 7: Forward Operating Base (FOB) / SRBM & Supply Depot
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
        // TOWN 8: Industrial / Fuel & Supply Complex
        RegisterMapTownIcon(x256, z256, 2);
        SpawnRoadM(1, x256, z256, -130.0f, 0.0f, 130.0f, 0.0f);
        SpawnRoadM(1, x256, z256, -65.0f, -75.0f, -65.0f, 75.0f);
        SpawnRoadM(1, x256, z256,  65.0f, -75.0f,  65.0f, 75.0f);
        SpawnBldgM(kBldgWare,   x256, z256, -34.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgWare,   x256, z256,  24.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgWare,   x256, z256, -34.0f,  34.0f, 0.0f);
        SpawnBldgM(kBldgOff2,   x256, z256,  28.0f,  32.0f, 90.0f);
        SpawnBldgM(kBldgOff2,   x256, z256,  94.0f, -28.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256,  90.0f,  24.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256, 102.0f,  24.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256,  90.0f,  38.0f, 0.0f);
        SpawnBldgM(kBldgSilo,   x256, z256, 102.0f,  38.0f, 0.0f);
        SpawnBldgM(kBldgGarage, x256, z256, -94.0f,  26.0f, 0.0f);
        SpawnBldgM(kBldgTower,  x256, z256, -94.0f, -34.0f, 0.0f);
        SpawnBldgM(kBldgRadio,  x256, z256,   0.0f, -62.0f, 0.0f);
        LogPrintf("[WORLD] Built TOWN 8 (Industrial Complex) at (%d,%d)m\n", x256 >> 8, z256 >> 8);
    } else if (type == 9) {
        // TOWN 9: Desert Oasis & Roadblock Checkpoint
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
        // TOWN 10: Dynamic Defensive Hull-Down Berm Line (for BLUFOR Defense Ops!)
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

static void __cdecl Hook_AddTown(int x256, int z256, int type) {
    if (type >= 6 && type <= 10) {
        BuildCustomTown(x256, z256, type, 0.0f);
        return;
    }
    reinterpret_cast<AddTownFn>(kVaAddTown)(x256, z256, type);
}

static void __cdecl Hook_PostObjectsLoad() {
    DynamicSiteReq req{};
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    req = g_pendingSite;
    g_pendingSite = DynamicSiteReq{};
    LeaveCriticalSection(&g_dirLock);

    if (req.valid && g_cfg.enhancedCampaignMissions && CampaignIsActive()) {
        BuildCustomTown(req.x256, req.z256, req.type, req.facingRad);
    }
    reinterpret_cast<PostObjectsLoadFn>(kVaPostObjectsLoad)();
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

// ==================== Mission Director v2 Helpers ====================

struct TownSite {
    int type = 0;
    int gx = 0; // 100m battle.txt units
    int gz = 0;
};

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

static bool FindNearestTownByMask(const std::vector<TownSite>& towns, int cx, int cz,
                                  int maxDistGrid, uint32_t typeMask, TownSite& out) {
    int bestD2 = maxDistGrid * maxDistGrid;
    bool found = false;
    for (const auto& t : towns) {
        if ((typeMask & (1u << t.type)) == 0) continue;
        int dx = t.gx - cx;
        int dz = t.gz - cz;
        int d2 = dx * dx + dz * dz;
        if (d2 <= bestD2) {
            bestD2 = d2;
            out = t;
            found = true;
        }
    }
    return found;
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

static const char* TownTypeLabel(int t) {
    switch (t) {
        case 1: return "Urban City";
        case 2: return "Regional Town";
        case 3: return "Rural Village";
        case 4: return "Forward Airbase";
        case 5: return "Desert Town";
        case 6: return "Fortified SAM Site";
        case 7: return "FOB / Missile Depot";
        case 8: return "Industrial Complex";
        case 9: return "Desert Oasis / Checkpoint";
        default: return "Tactical Sector";
    }
}

static std::string ShiftLineCoords(const std::string& line, int dx, int dz) {
    if (dx == 0 && dz == 0) return line;
    char buf[256];

    char wname[64]{};
    int bx = 0, bz = 0, a3 = 0, tm = 0, wx = 0, vis = 0;
    if (std::sscanf(line.c_str(), "BATTLEFIELD: %63s %d %d %d %d %d %d",
                    wname, &bx, &bz, &a3, &tm, &wx, &vis) == 7) {
        std::snprintf(buf, sizeof buf, "BATTLEFIELD: %s %d %d %d %d %d %d",
                      wname, ClampGrid(bx + dx), ClampGrid(bz + dz), a3, tm, wx, vis);
        return buf;
    }

    char side[32]{}, otype[64]{};
    int ox = 0, oz = 0;
    if (std::sscanf(line.c_str(), "OBJECTIVE: %31s %63s %d %d", side, otype, &ox, &oz) == 4) {
        std::snprintf(buf, sizeof buf, "OBJECTIVE: %s %s %d %d",
                      side, otype, ClampGrid(ox + dx), ClampGrid(oz + dz));
        return buf;
    }

    char kw[32]{};
    int pid = 0, x = 0, z = 0, hdg = 0, fm = 0, tx = 0, tz = 0, c7 = 0, c8 = 0;
    if (std::sscanf(line.c_str(), "%31s %d %d %d %d %d %d %d %d %d",
                    kw, &pid, &x, &z, &hdg, &fm, &tx, &tz, &c7, &c8) == 10 &&
        (std::strcmp(kw, "PLATOON:") == 0 || std::strcmp(kw, "SUPPORT:") == 0)) {
        int nx  = (x  > 0) ? ClampGrid(x  + dx) : 0;
        int nz  = (z  > 0) ? ClampGrid(z  + dz) : 0;
        int ntx = (tx > 0) ? ClampGrid(tx + dx) : 0;
        int ntz = (tz > 0) ? ClampGrid(tz + dz) : 0;
        std::snprintf(buf, sizeof buf, "%s %d %d %d %d %d %d %d %d %d",
                      kw, pid, nx, nz, hdg, fm, ntx, ntz, c7, c8);
        return buf;
    }
    return line;
}

static bool GenerateEnhancedBattleLocked(const std::string& origPath, const std::string& gameRoot) {
    g_pendingSite = DynamicSiteReq{};
    std::string raw = ReadTextFile(origPath);
    if (raw.empty()) return false;

    std::vector<std::string> lines;
    for (size_t pos = 0; pos < raw.size();) {
        size_t nl = raw.find('\n', pos);
        std::string l = (nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(std::move(l));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    char worldBuf[64]{};
    int bx = 0, bz = 0, a3 = 0, tm = 0, wx = 0, vis = 0;
    bool hasBf = false;
    bool hasBlueObj = false;
    bool isBlueDefense = false;
    bool hasBlueSupport = false;
    int blueObjX = 0, blueObjZ = 0;
    int blueX = 0, blueZ = 0, blueHdg = 0;
    bool hasBlue = false;
    uint32_t usedBlueSlots = 0;
    long long redSumX = 0, redSumZ = 0;
    int redCount = 0;

    for (const auto& l : lines) {
        if (!hasBf && std::sscanf(l.c_str(), "BATTLEFIELD: %63s %d %d %d %d %d %d",
                                  worldBuf, &bx, &bz, &a3, &tm, &wx, &vis) == 7) {
            hasBf = true;
            continue;
        }
        if (l.rfind("ENGAGEMENT: BLUE", 0) == 0) {
            if (l.find("DEFEND") != std::string::npos || l.find("COUNTER_RECON") != std::string::npos) {
                isBlueDefense = true;
            }
            continue;
        }
        if (l.rfind("SUPPORT:", 0) == 0) {
            int spid = 0;
            if (std::sscanf(l.c_str(), "SUPPORT: %d", &spid) == 1 && (spid <= 34 || (spid >= 80 && spid <= 88))) {
                hasBlueSupport = true;
            }
            continue;
        }
        char otype[64]{};
        int ox = 0, oz = 0;
        if (std::sscanf(l.c_str(), "OBJECTIVE: BLUE %63s %d %d", otype, &ox, &oz) == 3) {
            hasBlueObj = true;
            blueObjX = ox;
            blueObjZ = oz;
            continue;
        }
        int pid = 0, x = 0, z = 0, hdg = 0, fm = 0, tx = 0, tz = 0, c7 = 0, c8 = 0;
        if (std::sscanf(l.c_str(), "PLATOON: %d %d %d %d %d %d %d %d %d",
                        &pid, &x, &z, &hdg, &fm, &tx, &tz, &c7, &c8) == 9 && x > 0 && z > 0) {
            bool isBluePlt = (pid <= 34 || (pid >= 80 && pid <= 88));
            if (isBluePlt) {
                if (c8 >= 0 && c8 < 32) usedBlueSlots |= (1u << c8);
                if (!hasBlue) {
                    hasBlue = true;
                    blueX = x; blueZ = z; blueHdg = hdg;
                }
            } else {
                redSumX += x; redSumZ += z; ++redCount;
            }
        }
    }
    if (!hasBf || !hasBlue) return false;

    std::string world(worldBuf);
    int redX = (redCount > 0) ? int(redSumX / redCount) : bx;
    int redZ = (redCount > 0) ? int(redSumZ / redCount) : bz;
    int objX = hasBlueObj ? blueObjX : redX;
    int objZ = hasBlueObj ? blueObjZ : redZ;

    // Look up nearby landmarks from World\<world>\objects.txt (preferring Populated Worlds v2)
    auto towns = LoadWorldTowns(gameRoot, world);
    TownSite nearAirbase{}, nearSam{}, nearFob{}, nearTown{}, nearBlueTown{};
    constexpr uint32_t kTownMask = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 8) | (1u << 9);
    bool hasAirbase  = FindNearestTownByMask(towns, objX, objZ, 130, 1u << 4, nearAirbase);
    bool hasSamSite  = FindNearestTownByMask(towns, objX, objZ, 110, 1u << 6, nearSam);
    bool hasFobSite  = FindNearestTownByMask(towns, objX, objZ, 110, 1u << 7, nearFob);
    bool hasTown     = FindNearestTownByMask(towns, objX, objZ,  85, kTownMask, nearTown);
    bool hasBlueTown = FindNearestTownByMask(towns, blueX, blueZ, 85, kTownMask | (1u << 4) | (1u << 7), nearBlueTown);

    CampaignSnapshot snap{};
    CampaignGetSnapshot(snap);
    bool lateCampaign = (snap.wins >= 4);
    uint32_t seed = static_cast<uint32_t>(snap.wins * 31 + snap.losses * 17 + snap.elapsedHours * 7 +
                                          bx * 13 + bz * 29 + (++g_seqCounter) * 53);

    int opKind = 0;
    if (isBlueDefense && (seed % 4u != 0u)) {
        // Defense posture -> Fortified Defense Battle (Op #6) 75% of the time!
        opKind = 6;
    } else {
        std::vector<int> pool;
        pool.push_back(1); // SEAD: SA-3 SAM Site Strike
        pool.push_back(2); // Deep Strike: SRBM / MLRS Depot Raid
        if (hasAirbase) pool.push_back(3); // Airfield Assault
        if (hasTown)    pool.push_back(4); // Town / Industrial Strongpoint
        if (IsEuroOrGulfWorld(world)) pool.push_back(5); // Coalition Armor Task Force
        pool.push_back(0); // Classic maneuver battle

        std::vector<int> filtered;
        for (int k : pool) if (k != g_lastOpKind) filtered.push_back(k);
        if (filtered.empty()) filtered = pool;
        opKind = filtered[seed % filtered.size()];
    }
    g_lastOpKind = opKind;

    if (opKind == 0) {
        g_activeOp = DirectorOpInfo{};
        g_activeOp.active = true;
        g_activeOp.opKind = 0;
        std::snprintf(g_activeOp.posture, sizeof g_activeOp.posture, "%s", isBlueDefense ? "DEFENSE" : "MANEUVER");
        std::snprintf(g_activeOp.title, sizeof g_activeOp.title, "MANEUVER ENGAGEMENT");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s",
                      hasTown ? TownTypeLabel(nearTown.type) : "Open Corridor");
        std::snprintf(g_activeOp.hvts, sizeof g_activeOp.hvts, "OPFOR Armor & Mech Forces");
        std::snprintf(g_activeOp.allies, sizeof g_activeOp.allies, "Organic Task Force");
        std::snprintf(g_activeOp.summary, sizeof g_activeOp.summary,
                      "Classic dynamic combined-arms clash%s.", hasTown ? " near populated terrain" : "");
        std::snprintf(g_activeOp.world, sizeof g_activeOp.world, "%s", world.c_str());
        g_activeOp.objGridX = objX;
        g_activeOp.objGridZ = objZ;
        g_cachedRedirect.clear();
        g_battleDirty = false;
        LogPrintf("[DIRECTOR] Classic maneuver battle on %s (%d,%d)\n", world.c_str(), bx, bz);
        return false;
    }

    // Compute smart coordinate shift onto the chosen landmark
    int shiftX = 0, shiftZ = 0;
    if (opKind == 1 && hasSamSite) {
        shiftX = nearSam.gx - objX;
        shiftZ = nearSam.gz - objZ;
    } else if (opKind == 2 && hasFobSite) {
        shiftX = nearFob.gx - objX;
        shiftZ = nearFob.gz - objZ;
    } else if (opKind == 3 && hasAirbase) {
        shiftX = nearAirbase.gx - objX;
        shiftZ = nearAirbase.gz - objZ;
    } else if (opKind == 4 && hasTown) {
        shiftX = nearTown.gx - objX;
        shiftZ = nearTown.gz - objZ;
    } else if (opKind == 6 && hasBlueTown) {
        shiftX = nearBlueTown.gx - blueX;
        shiftZ = nearBlueTown.gz - blueZ;
    }

    shiftX = std::clamp(shiftX, 80 - std::min(bx, std::min(blueX, objX)), 1840 - std::max(bx, std::max(blueX, objX)));
    shiftZ = std::clamp(shiftZ, 80 - std::min(bz, std::min(blueZ, objZ)), 1840 - std::max(bz, std::max(blueZ, objZ)));

    const int finalObjX  = ClampGrid(objX + shiftX);
    const int finalObjZ  = ClampGrid(objZ + shiftZ);
    const int finalBlueX = ClampGrid(blueX + shiftX);
    const int finalBlueZ = ClampGrid(blueZ + shiftZ);
    const int finalRedX  = ClampGrid(redX + shiftX);
    const int finalRedZ  = ClampGrid(redZ + shiftZ);

    // Direction vector from BLUFOR toward OPFOR (used for counterattack approaches & defense berms)
    float dirX = float(finalObjX - finalBlueX);
    float dirZ = float(finalObjZ - finalBlueZ);
    float dirL = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (dirL < 1.0f) { dirX = 0.0f; dirZ = -1.0f; dirL = 1.0f; }
    dirX /= dirL; dirZ /= dirL;

    // Reserve MBT escalation: early campaign = T-72M1 (41), late campaign = T-80U (37) or T-90E (35)
    int reserveTankPid = lateCampaign ? (IsDesertWorld(world) ? 37 : 35) : 41;
    const char* reserveTankName = (reserveTankPid == 35) ? "T-90E" : (reserveTankPid == 37 ? "T-80U" : "T-72M1");
    int mlrsPid = (lateCampaign || !IsDesertWorld(world)) ? 74 : 75;
    const char* mlrsName = (mlrsPid == 74) ? "BM9A52 Smerch" : "BM-24 MLRS";

    std::vector<std::string> injectLines;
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
    auto addPlt = [&](int pid, int x, int z, int hdg, int form, int tx, int tz, int c7, int c8,
                      const char* order1 = nullptr, const char* order2 = nullptr, const char* order3 = nullptr) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "PLATOON: %d %d %d %d %d %d %d %d %d",
                      pid, ClampGrid(x), ClampGrid(z), hdg, form, ClampGrid(tx), ClampGrid(tz), c7, c8);
        injectLines.push_back(buf);
        if (order1 && order1[0]) injectLines.push_back(order1);
        if (order2 && order2[0]) injectLines.push_back(order2);
        if (order3 && order3[0]) injectLines.push_back(order3);
    };
    auto addSupport = [&](int pid, int c7, int c8) {
        char buf[128];
        std::snprintf(buf, sizeof buf, "SUPPORT: %d 0 0 0 0 0 0 %d %d", pid, c7, c8);
        injectLines.push_back(buf);
    };

    g_activeOp = DirectorOpInfo{};
    g_activeOp.active = true;
    g_activeOp.opKind = opKind;
    std::snprintf(g_activeOp.world, sizeof g_activeOp.world, "%s", world.c_str());
    g_activeOp.objGridX = (opKind == 6) ? finalBlueX : finalObjX;
    g_activeOp.objGridZ = (opKind == 6) ? finalBlueZ : finalObjZ;

    bool addBlueObjLine = !hasBlueObj;
    int objLineX = g_activeOp.objGridX;
    int objLineZ = g_activeOp.objGridZ;

    if (opKind == 1) {
        // SEAD: SA-3 SAM Site Strike + Live TOWN 6 Fortification + Delayed Armor Counterattack + Off-map Arty
        if (!hasSamSite) {
            g_pendingSite = {true, 6, finalObjX * 25600, finalObjZ * 25600, 0.0f};
        }
        addPlt(70,  finalObjX,     finalObjZ,     180, 8, finalObjX,     finalObjZ,     2, 21);
        addPlt(71,  finalObjX - 1, finalObjZ + 1, 180, 9, finalObjX - 1, finalObjZ + 1, 2, 20);
        addPlt(105, finalObjX + 3, finalObjZ + 3, 180, 9, finalObjX + 3, finalObjZ + 3, 2, 19);
        if (lateCampaign) {
            addPlt(56, finalObjX - 3, finalObjZ - 2, 180, 8, finalObjX - 3, finalObjZ - 2, 2, 18, "LOGIC: LOGIC_OUTPOST");
        }
        // Delayed armored counterattack reserve from behind the SAM site (4 min delay)
        int resX = ClampGrid(finalObjX + int(std::lround(dirX * 14.0f)));
        int resZ = ClampGrid(finalObjZ + int(std::lround(dirZ * 14.0f)));
        addPlt(reserveTankPid, resX, resZ, 180, 6, finalObjX, finalObjZ, 2, 17,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", "ORDER_WPT_SETDELAYTIME: 240");
        if (!hasBlueSupport) addSupport(85, 3, 0); // M109A6 155mm SPG battery

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "SEAD STRIKE");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "SEAD: SA-3 SAM SITE STRIKE");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "Fortified SA-3 Compound (5x Berms)");
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "5x SA-3, P15 Flat Face, ZPU-23, %s Res.", reserveTankName);
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "%s", hasBlueSupport ? "Organic Fire Support" : "M109A6 155mm Arty Attached");
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Destroy fortified SA-3 battery & P15 radar at grid %d %d; expect %s counterattack.",
                      finalObjX, finalObjZ, reserveTankName);
    } else if (opKind == 2) {
        // Deep Strike: SRBM TEL & MLRS Depot Raid + Live TOWN 7 FOB/Missile Depot
        if (!hasFobSite) {
            g_pendingSite = {true, 7, finalObjX * 25600, finalObjZ * 25600, 0.0f};
        }
        addPlt(67,      finalObjX - 2, finalObjZ - 2, 180, 9, finalObjX - 2, finalObjZ - 2, 2, 21);
        addPlt(mlrsPid, finalObjX + 2, finalObjZ - 2, 180, 9, finalObjX + 2, finalObjZ - 2, 2, 20);
        addPlt(105,     finalObjX,     finalObjZ + 3, 180, 9, finalObjX,     finalObjZ + 3, 2, 19);
        addPlt(98,      finalObjX - 2, finalObjZ + 2, 180, 9, finalObjX - 2, finalObjZ + 2, 2, 18, "LOGIC: LOGIC_MAIN_DEFENSE");
        if (!hasBlueSupport) addSupport(86, 3, 7); // M270 MLRS fire support

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "DEEP STRIKE");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "DEEP STRIKE: SRBM & MLRS RAID");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "FOB / Missile Supply Depot");
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "SRBM TELs, %s, ZPU-23, Inf Garrison", mlrsName);
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "%s", hasBlueSupport ? "Organic Fire Support" : "M270 MLRS Support Attached");
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Raid enemy missile depot at grid %d %d before SRBM & %s launchers relocate.",
                      finalObjX, finalObjZ, mlrsName);
    } else if (opKind == 3) {
        // Airfield Assault: TOWN 4 Airbase + SA-3 + ZPU-23 + Infantry + Delayed Counterattack Reserve
        addPlt(70,  finalObjX + 3, finalObjZ - 3, 180, 8, finalObjX + 3, finalObjZ - 3, 2, 21);
        addPlt(105, finalObjX - 3, finalObjZ + 2, 180, 9, finalObjX - 3, finalObjZ + 2, 2, 20);
        addPlt(98,  finalObjX + 1, finalObjZ + 1, 180, 9, finalObjX + 1, finalObjZ + 1, 2, 19, "LOGIC: LOGIC_MAIN_DEFENSE");
        int resX = ClampGrid(finalObjX + int(std::lround(dirX * 15.0f)));
        int resZ = ClampGrid(finalObjZ + int(std::lround(dirZ * 15.0f)));
        addPlt(reserveTankPid, resX, resZ, 180, 6, finalObjX, finalObjZ, 2, 18,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", "ORDER_WPT_SETDELAYTIME: 240");

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "ASSAULT");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "AIRFIELD ASSAULT & SEIZURE");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "Forward Airbase (Twin Runways)");
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "SA-3, ZPU-23, Inf Garrison, %s Res.", reserveTankName);
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "Organic Task Force");
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Seize runways & hangars at grid %d %d; brace for delayed %s counterattack.",
                      finalObjX, finalObjZ, reserveTankName);
    } else if (opKind == 4) {
        // Urban / Industrial / Oasis Strongpoint
        addPlt(98,  finalObjX - 2, finalObjZ + 1, 180, 9, finalObjX - 2, finalObjZ + 1, 2, 20, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(98,  finalObjX + 2, finalObjZ - 1, 180, 9, finalObjX + 2, finalObjZ - 1, 2, 19, "LOGIC: LOGIC_MAIN_DEFENSE");
        addPlt(105, finalObjX + 3, finalObjZ + 3, 180, 9, finalObjX + 3, finalObjZ + 3, 2, 18);
        addPlt(43,  finalObjX - 4, finalObjZ - 2, 180, 6, finalObjX - 4, finalObjZ - 2, 2, 17, "LOGIC: LOGIC_OUTPOST");

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "ASSAULT");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "STRONGPOINT CLEARANCE");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s", TownTypeLabel(nearTown.type));
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "2x OPFOR Inf, Mech Outpost, ZPU-23");
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "Organic Task Force");
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Clear entrenched infantry, mech outpost, and AAA holding %s at grid %d %d.",
                      TownTypeLabel(nearTown.type), finalObjX, finalObjZ);
    } else if (opKind == 5) {
        // NATO Coalition Armor Task Force + Live TOWN 6 SAM Compound at objective
        bool useGerman = (ToLowerStr(world) == "poland" || ToLowerStr(world) == "mold") && ((seed & 1u) != 0);
        int allyTank = useGerman ? 33 : 31; // Leopard 2A5 or Challenger II
        int allyIfv  = useGerman ? 34 : 32; // Marder II or Warrior II
        addPlt(allyTank, finalBlueX + 4, finalBlueZ - 3, blueHdg, 0, finalBlueX + 4, finalBlueZ - 3, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        addPlt(allyIfv,  finalBlueX - 4, finalBlueZ - 3, blueHdg, 0, finalBlueX - 4, finalBlueZ - 3, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        if (!hasSamSite) {
            g_pendingSite = {true, 6, finalObjX * 25600, finalObjZ * 25600, 0.0f};
        }
        addPlt(70, finalObjX + 2, finalObjZ - 2, 180, 8, finalObjX + 2, finalObjZ - 2, 2, 21);
        addPlt(71, finalObjX - 2, finalObjZ + 1, 180, 9, finalObjX - 2, finalObjZ + 1, 2, 20);

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "COALITION");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "COALITION ARMOR TASK FORCE");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "Fortified SAM & Armor Sector");
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "OPFOR Armor, 5x SA-3, P15 Flat Face");
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "%s",
                      useGerman ? "Leopard 2A5 + Marder II" : "Challenger II + Warrior II");
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Allied %s attached to IVIS; smash OPFOR armor & SA-3 site at grid %d %d.",
                      useGerman ? "Leopard 2A5/Marder II" : "Challenger II/Warrior II", finalObjX, finalObjZ);
    } else if (opKind == 6) {
        // Fortified Defense Op: Live TOWN 10 Hull-Down Berm Line on BLUFOR's side + Allied Flank + OPFOR Breakthrough Wave!
        float facing = std::atan2(dirZ, dirX);
        g_pendingSite = {true, 10, finalBlueX * 25600, finalBlueZ * 25600, facing};

        bool useGerman = (ToLowerStr(world) == "poland" || ToLowerStr(world) == "mold");
        int allyPid = IsEuroOrGulfWorld(world) ? (useGerman ? 33 : 31) : 1; // Coalition MBT or US M2A3
        addPlt(allyPid, finalBlueX + 5, finalBlueZ + 2, blueHdg, 6, finalBlueX + 5, finalBlueZ + 2, 1, allocBlueSlot(), "ORDER_MODE_WAYPT:");
        // Delayed OPFOR breakthrough armor + MLRS barrage wave
        addPlt(reserveTankPid, finalRedX + 3, finalRedZ, 180, 7, finalBlueX, finalBlueZ, 2, 20,
               "LOGIC: LOGIC_TANK_ASSAULT", "ORDER_WPT_CURRENT: 1", "ORDER_WPT_SETDELAYTIME: 210");
        addPlt(mlrsPid, finalRedX - 4, finalRedZ - 4, 180, 9, finalRedX - 4, finalRedZ - 4, 2, 21);
        if (!hasBlueSupport) addSupport(85, 3, 0);

        std::snprintf(g_activeOp.posture,  sizeof g_activeOp.posture,  "DEFENSE");
        std::snprintf(g_activeOp.title,    sizeof g_activeOp.title,    "FORTIFIED POSITION DEFENSE");
        std::snprintf(g_activeOp.landmark, sizeof g_activeOp.landmark, "%s",
                      hasBlueTown ? TownTypeLabel(nearBlueTown.type) : "Hull-Down Berm Line (5x emp_1)");
        std::snprintf(g_activeOp.hvts,     sizeof g_activeOp.hvts,     "OPFOR %s Breakthrough + %s", reserveTankName, mlrsName);
        std::snprintf(g_activeOp.allies,   sizeof g_activeOp.allies,   "%s",
                      allyPid == 33 ? "Leopard 2A5 + M109A6" : (allyPid == 31 ? "Challenger II + M109A6" : "M2A3 IFV + M109A6"));
        std::snprintf(g_activeOp.summary,  sizeof g_activeOp.summary,
                      "Hold fortified berms at grid %d %d against OPFOR %s breakthrough & %s fire.",
                      finalBlueX, finalBlueZ, reserveTankName, mlrsName);
    }

    // Reassemble enhanced battle.txt
    std::string out;
    out.reserve(raw.size() + 1536);
    bool injectedObj = false;
    bool injectedPlt = false;

    for (const auto& origLine : lines) {
        std::string line = ShiftLineCoords(origLine, shiftX, shiftZ);

        if (addBlueObjLine && !injectedObj && line.rfind("ENGAGEMENT: BLUE", 0) == 0) {
            out += line + "\r\n";
            char obuf[128];
            std::snprintf(obuf, sizeof obuf, "OBJECTIVE: BLUE OBJECTIVE_ONEKRADIUS %d %d\r\n", objLineX, objLineZ);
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
    if (!WriteTextFile(outPath, out)) return false;

    g_cachedRedirect = outPath;
    g_battleDirty = false;
    LogPrintf("[DIRECTOR] Op #%d [%s] (%s) on %s grid (%d,%d) [shift %+d,%+d] liveSite=%d -> %s\n",
              opKind, g_activeOp.posture, g_activeOp.title, world.c_str(),
              objLineX, objLineZ, shiftX, shiftZ, g_pendingSite.valid ? g_pendingSite.type : 0, outPath.c_str());
    return true;
}

} // namespace

void CampaignDirectorInstallHooks() {
    if (g_hooksInstalled) return;
    static const uint8_t kExpAddTown[5]   = {0xE8, 0xF0, 0x95, 0x03, 0x00};
    static const uint8_t kExpPostLoad[5]  = {0xE8, 0xC9, 0x98, 0x03, 0x00};
    bool ok1 = PatchRelCall(kVaCallAddTown, kExpAddTown, reinterpret_cast<void*>(&Hook_AddTown));
    bool ok2 = PatchRelCall(kVaCallPostObjectsLoad, kExpPostLoad, reinterpret_cast<void*>(&Hook_PostObjectsLoad));
    g_hooksInstalled = ok1 && ok2;
    LogPrintf("[DIRECTOR] Custom landmark hooks (AddTown=%s, PostObjectsLoad=%s) installed.\n",
              ok1 ? "OK" : "SKIP", ok2 ? "OK" : "SKIP");
}

void CampaignDirectorOnBattleWrite() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    g_battleDirty = true;
    g_cachedRedirect.clear();
    g_activeOp = DirectorOpInfo{};
    g_pendingSite = DynamicSiteReq{};
    LeaveCriticalSection(&g_dirLock);
}

std::string CampaignDirectorMaybeRedirectRead(const std::string& origPath, const std::string& gameRoot) {
    if (!g_cfg.enhancedCampaignMissions || !CampaignIsActive()) return {};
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

void CampaignDirectorGetOp(DirectorOpInfo& out) {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    out = g_activeOp;
    LeaveCriticalSection(&g_dirLock);
}

void CampaignDirectorReset() {
    EnsureLock();
    EnterCriticalSection(&g_dirLock);
    g_battleDirty = true;
    g_lastOpKind = 0;
    g_cachedRedirect.clear();
    g_activeOp = DirectorOpInfo{};
    g_pendingSite = DynamicSiteReq{};
    LeaveCriticalSection(&g_dirLock);
}

} // namespace m1
