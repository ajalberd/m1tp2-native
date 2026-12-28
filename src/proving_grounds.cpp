#include "bunker.h"
#include "action_cam.h"
#include "strongpoint.h"
#include "coop_field.h"
#include "campaign_worker.h"
#include "campaign_coop.h"
#include "fieldworks.h"
#include "spatial_audio.h"
#include "range_controls.h"
#include "bailout.h"
#include "common.h"
#include "campaign_tactics.h"
#include "combat_ai.h"
#include "campaign_hud.h"
#include "net_lan.h"
#include "overlay_ui.h"
#include "video_sdl.h"
#include "realistic_sight.h"
#include "radio_chatter.h"
#include "tc_gun.h"
#include "gunnery.h"
#include "patch.h"
#include "threat.h"
#include "installations.h"
#include "deployment.h"
#include <windows.h>
#include <SDL3/SDL.h>
#include <cstring>

namespace m1::range {
static void resolveThunk();
namespace {
constexpr uint8_t expected[] = {0x8b,0x44,0x24,0x1c,0x83,0xf8,0x50,0x0f,0x8e,0x08,0x03,0,0};
bool compatible() { return std::memcmp(reinterpret_cast<const void*>(0x4092dc),expected,sizeof expected) == 0; }
Setup setup = []{ Setup s; s.move = Attack; return s; }(), running;
bool available, armed, inTraining, panel, restart, feed = true;
std::string missionPath;
Hit* current;
struct Spawn { Roster order; int units[5]; };
std::vector<Spawn> spawns;
struct Member { uint32_t id; int force; };
std::vector<Member> members; // exercise units and the force they belong to
size_t nextSpawn;
int stockUnits[5];
constexpr uint32_t trainingList = 0x87a244; // title[32], path[256]
constexpr uint32_t simStarted = 0x4810c0, endDeadline = 0x4810ec;
constexpr uint32_t unitTable = 0x479a08;
struct Entry { char text[224]; bool danger; };
Entry history[128]{};
unsigned hits, lethal, damaged, lines;

void clearHistory() { hits = lethal = damaged = lines = 0; }
bool lanOn, lanHost;
Setup kept;             // a wingman's own setup, put back afterwards
bool offline() { return !CampaignIsActive() && !NetLanSessionActive(); }
bool live() { return active() && g_stats.inGlide3D && mem<int>(simStarted); }
bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t object(uint32_t id) {
    if (!id || id == UINT32_MAX) return 0;
    uint32_t p = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id);
    return valid(p) ? p : 0;
}
const char* unitName(uint32_t p) {
    if (!p) return "Unknown";
    unsigned unit = mem<unsigned>(p + 0x74);
    if (unit >= 94) return "Unknown";
    auto name = mem<uint32_t>(unitTable + 128*unit + 120);
    return name >= 0x400000 && name < 0x600000 ? reinterpret_cast<const char*>(name) : "Unknown";
}

unsigned autoSeconds;
bool testFires, testBail, testRepair, testShells, testDrive, testSabot, sabotFired, holdBlue, hatchSet, gunnerTold;
unsigned driveStep;
int testAlly;
bool testCampaign, testBattle, coverPlaced;
int bunkerYaw[2];
bool leaving, started;
unsigned startTick, elapsed, nextSample;
FILE* csv;
unsigned shots, impacts;

uint32_t tankData(uint32_t p) {
    if (!valid(p) || mem<int>(p+0x38) != 1) return 0;
    auto td = mem<uint32_t>(p+0x288);
    return valid(td) ? td : 0;
}
bool isAircraft(uint32_t p) { return valid(p) && (mem<int>(p+0x38) == 9 || mem<int>(p+0x38) == 14); }
// Tank 1 to 4 of the players' platoon in co-op practice, 0 for anything else.
int crewTank(uint32_t p) {
    const auto td = lanOn ? tankData(p) : 0;
    const int slot = td && (mem<unsigned>(td+0x30)&0xc000)==0x8000 ? mem<int>(td+0xe8) : 0;
    return slot>=1 && slot<=4 ? slot : 0;
}
// A round is numbered by the PC that flies it. A wingman's PC flies nothing but its own tank's.
uint32_t firedBy(uint32_t projectile) {
    uint32_t found=0;
    const int tank=lanOn ? int(projectile>>24) : 0;
    if (tank>=2 && tank<=4) {
        const int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
        for (int i=0;i<n && !found;++i) if (auto p=mem<uint32_t>(addr::g_ObjectSlots+i*4); crewTank(p)==tank) found=p;
    }
    return found;
}
std::string label(uint32_t p) {
    const int tank=crewTank(p);
    return tank ? "Tank "+std::to_string(tank) : unitName(p);
}
void put(const Line& line) {
    auto& e=history[lines++ % IM_ARRAYSIZE(history)];
    e.danger=line.kind!=0;
    std::snprintf(e.text,sizeof e.text,"%s",line.text);
    if (line.kind<3) ++hits;
    if (line.kind==2) ++lethal;
    else if (line.kind==1) ++damaged;
}
void report(const Line& line) {
    put(line);
    if (lanOn) coop::shareLine(line);
}
// Vehicles, infantry and aircraft share the crew, side and weapon record.
uint32_t unitData(uint32_t p) {
    if (!valid(p) || (mem<int>(p+0x38) != 1 && mem<int>(p+0x38) != 13 && !isAircraft(p))) return 0;
    auto td = mem<uint32_t>(p+0x288);
    return valid(td) ? td : 0;
}
template<class F> void aircraft(F visit) {
    int n = std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0; i<n; ++i) {
        auto p = mem<uint32_t>(addr::g_ObjectSlots+i*4);
        if (isAircraft(p)) if (auto td = unitData(p)) visit(p,td);
    }
}
template<class F> void vehicles(F visit) {
    int n = std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0; i<n; ++i) {
        auto p = mem<uint32_t>(addr::g_ObjectSlots+i*4);
        if (auto td = tankData(p)) visit(p,td);
    }
}
const char* side(uint32_t td) {
    if (!td) return "";
    switch (mem<unsigned>(td+0x30) & 0xc000) {
        case 0x4000: return "red";
        case 0x8000: return "blue";
        default: return "other";
    }
}

// Coordinates are metres. For shots and state samples the target is the AI's
// selection, for impacts it is the vehicle actually struck.
void record(const char* event, uint32_t actor=0, uint32_t target=0, uint32_t projectile=0,
            int ammo=-1, const Hit* hit=nullptr, const char* zone="", int scan=0) {
    if (!csv) return;
    auto td = unitData(actor);
    auto targetData=unitData(target);
    bool infantry=valid(actor) && mem<int>(actor+0x38)==13;
    char weapon[64]{};
    if (ammo >= 0) CombatAIWeaponName(ammo,weapon,sizeof weapon);
    auto pos = [](uint32_t p, int off) { return p ? mem<int>(p+off)/256.f : 0.f; };
    float x=pos(actor,0x40), z=pos(actor,0x48);
    float dist = actor && target ? std::hypot(x-pos(target,0x40),z-pos(target,0x48)) : 0;
    unsigned tick = started ? mem<unsigned>(addr::g_GameTicks)-startTick : 0;
    if (!std::strcmp(event,"end")) tick = elapsed;
    std::fprintf(csv,"%u,%s,%s,%u,\"%s\",%.2f,%.2f,%.2f,%d,%u,%s,%u,\"%s\",%.1f,%u,%d,\"%s\",",
        tick,event,side(td),actor?mem<unsigned>(actor):0,infantry?"Infantry":td?unitName(actor):"",
        x,pos(actor,0x44),z,td?!!mem<uint8_t>(td+0x30):0,td?mem<unsigned>(td+0xb4):0,
        side(targetData),target?mem<unsigned>(target):0,target?unitName(target):"",dist,projectile,ammo,weapon);
    if (hit) {
        std::fprintf(csv,"%s,%d,%d,%d,%u,",zone,hit->score,hit->splash,hit->protectedHit,hit->result.bits);
        if (hit->protectedHit || hit->detail.enhanced) std::fprintf(csv,"%u",hit->result.crew);
        std::fprintf(csv,",%d,",hit->result.killed);
    } else std::fputs(",,,,,,,",csv);
    const damage::Impact empty{};
    const auto& d=hit?hit->detail:empty;
    std::fprintf(csv,"\"%s\",%d,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%u,%d,%d,%.2f,%.2f,%.2f,%.2f,%d,%d,%d\n",running.encode().c_str(),mem<int>(addr::g_CurrentView),
                 autoSeconds,damage::enabled(),int(d.fire),d.effective,d.rejected,d.spent,d.wear,
                 d.section,d.response.experience,d.response.strikes,d.response.systems,d.response.armed,int(d.effect),
                 td?mem<unsigned>(actor+0x4c)*(360./4294967296.):0.,td?mem<int>(actor+0x70)/256.:0.,
                 td?mem<int>(actor+0x8c)/256.:0.,td?mem<int>(actor+0x94)/256.:0.,td?mem<int>(td+0x80):-1,td?(mem<int>(td+0x14)&127):-1,scan);
}
void startLog() {
    started = leaving = false;
    elapsed = nextSample = shots = impacts = 0;
    SYSTEMTIME t;
    GetLocalTime(&t);
    CreateDirectoryA("RangeLogs",nullptr);
    char path[128];
    std::snprintf(path,sizeof path,"RangeLogs\\%04u%02u%02u-%02u%02u%02u-%03u-%lu.csv",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId());
    csv = std::fopen(path,"w");
    LogPrintf("[RANGE] %s %s\n",csv?"Recording":"Cannot open",path);
    if (!csv) { OverlayShowToast("Cannot open Proving Grounds CSV"); return; }
    std::fputs("tick,event,side,id,vehicle,x_m,y_m,z_m,alive,damage,target_side,target_id,target,range_m,"
               "projectile,ammo,weapon,zone,score,splash,predicted,new_damage,crew_mask,killed,setup,view,auto_seconds,enhanced_damage,fire,resolved_score,era_block,era_spent_before,suppression_wear,era_panel,experience,prior_penetrations,system_mask,heavy_ammo,effect,heading_deg,speed_mps,goal_x_m,goal_z_m,selected_ammo,drive_mode,drive_scan\n",csv);
    record("start");
    std::fflush(csv);
}
void endBattle() {
    reinterpret_cast<void(__cdecl*)()>(0x40f230)();
    mem<int>(endDeadline) = -1;
}

// The range runs as the first training exercise, so that the game initializes, parses and tears
// down in its usual order. These answers walk its menus, briefing and debrief without a click.
constexpr uint32_t dialogVA = 0x418430, mainMenuSite = 0x4571a0;
enum class Walk { Off, In, Out }; // to the exercise, and back to the main menu
Walk walk;
bool walks;                       // hooks installed
uint32_t menuSeen, coverUntil;
int again;                        // test worker: 2 resets on the spot, then 1 starts again from the main menu
int ask(void* dialog) { return reinterpret_cast<int(__cdecl*)(void*)>(dialogVA)(dialog); }
void enter() {
    walk = Walk::In;
    armed = true;
    coverUntil = GetTickCount()+20000;
}
int __cdecl mainMenu(void* dialog) {
    menuSeen = GetTickCount();
    if (walk == Walk::Out) {
        walk = Walk::Off;
        armed = false;
        if (automated()) {
            if (again != 1) return 99;
            again = 0;
            LogPrintf("[RANGE] Starting again from the main menu\n");
            enter();
        }
    }
    return walk == Walk::In ? 2 : ask(dialog);
}
int __cdecl trainingMenu(void* dialog) { return walk == Walk::In ? 1 : walk == Walk::Out ? 99 : ask(dialog); }
int __cdecl exerciseMenu(void* dialog) {
    if (walk == Walk::Off) return ask(dialog);
    if (walk == Walk::Out) return 99;
    walk = Walk::Out;
    return 1;
}
bool alone() { return inTraining && offline(); }
int __cdecl proceed(void* dialog) { return alone() ? 1 : ask(dialog); }
void __cdecl movie(const char* path,int x,int y,int flags) {
    if (!alone()) reinterpret_cast<void(__cdecl*)(const char*,int,int,int)>(addr::PlaySmacker)(path,x,y,flags);
}
bool installWalk() {
    auto menu = [](uint32_t site, int (__cdecl* fn)(void*)) {
        return InstallCallVerified(site,dialogVA,reinterpret_cast<void*>(fn));
    };
    bool ok = menu(mainMenuSite,mainMenu) && menu(0x452151,trainingMenu) && menu(0x4526e5,exerciseMenu) &&
              menu(0x427918,proceed) && menu(0x40363c,proceed);
    for (uint32_t site : {0x4277e4,0x427978,0x40351f,0x40370a})
        ok &= InstallCallVerified(site,addr::PlaySmacker,reinterpret_cast<void*>(&movie));
    return ok;
}
void remember() { if (!automated() && !campaign_worker::active()) save(setup); }
void initWorker() {
    char value[16]{};
    auto n = GetEnvironmentVariableA("M1TP2_RANGE_AUTO_SECONDS",value,sizeof value);
    if (!n || GetFileAttributesA(".range-worker")==INVALID_FILE_ATTRIBUTES) return;
    if (!armed || n >= sizeof value) ExitProcess(2);
    int seconds = std::atoi(value);
    if (seconds<5 || seconds>300) ExitProcess(2);
    if (!walks) {
        LogPrintf("[RANGE] Incompatible worker menu sites\n");
        ExitProcess(2);
    }
    autoSeconds = seconds;
    if (GetEnvironmentVariableA("M1TP2_RANGE_AGAIN",value,sizeof value)) again=std::clamp(std::atoi(value),0,2);
    testBattle=GetFileAttributesA(".range-battle")!=INVALID_FILE_ATTRIBUTES;
    testCampaign=GetEnvironmentVariableA("M1TP2_RANGE_CAMPAIGN_AI",nullptr,0)!=0;
    if (testCampaign) tactics::enableWorker();
    if (GetEnvironmentVariableA("M1TP2_RANGE_ALLY",value,sizeof value)) {
        int pid=std::atoi(value);
        if (!((pid>=1 && pid<=16) || (pid>=31 && pid<=34) || pid==80 || pid==81)) ExitProcess(2);
        testAlly=pid;
        LogPrintf("[RANGE] Requisition platoon %d\n",pid);
    }
    holdBlue=GetEnvironmentVariableA("M1TP2_RANGE_HOLD_BLUE",nullptr,0)!=0;
    char yaw[24]{};
    if (GetEnvironmentVariableA("M1TP2_RANGE_BUNKER_YAW",yaw,sizeof yaw)) {
        if (std::sscanf(yaw,"%d:%d",bunkerYaw,bunkerYaw+1)==1) bunkerYaw[1]=bunkerYaw[0];
        LogPrintf("[RANGE] Bunker facing %d then %d\n",bunkerYaw[0],bunkerYaw[1]);
    }
    testSabot=GetEnvironmentVariableA("M1TP2_RANGE_SABOT",nullptr,0)!=0;
    testDrive=GetEnvironmentVariableA("M1TP2_RANGE_DRIVE",nullptr,0)!=0;
    testFires=GetEnvironmentVariableA("M1TP2_RANGE_FIRES",nullptr,0)!=0;
    testBail=GetEnvironmentVariableA("M1TP2_RANGE_BAIL",nullptr,0)!=0;
    testRepair=GetEnvironmentVariableA("M1TP2_RANGE_REPAIR",nullptr,0)!=0;
    testShells=GetEnvironmentVariableA("M1TP2_RANGE_SHELLS",nullptr,0)!=0;
    g_cfg.fullscreen = g_cfg.vsync = false;
    g_cfg.skipIntro = g_cfg.disableJoystick = true;
    g_cfg.windowWidth = 1280;
    g_cfg.windowHeight = 720;
    g_cfg.msaaSamples = 0;
    LogPrintf("[RANGE] Automated training for %u seconds\n",autoSeconds);
}

void prepareSpawns() {
    // Five -1 terminated unit slots at +8. beginSpawn swaps in each roster
    // only while its own PLATOON line spawns. Groups can share a platoon
    // row and carried infantry keeps the stock squads.
    spawns.clear();
    members.clear();
    nextSpawn = 0;
    if (!testBattle) for (auto& r : running.rosters()) {
        Spawn s{r,{}};
        std::memcpy(s.units,&mem<int>(0x4847e0+52*r.platoon+8),sizeof s.units);
        if (r.unit >= 0) for (int i=0;i<5;++i) s.units[i] = i<r.count ? r.unit : -1;
        spawns.push_back(s);
    }
}
bool supportedTable() {
    bool ok = deploy::spawnHooked() && running.valid();
    auto check = [&](int which) {
        auto& e = enemies[which];
        uint32_t row = 0x4847e0 + 52*e.platoon;
        ok &= mem<int>(row) == e.platoon && mem<int>(row+4) == (isFriendly(which) ? 0x8000 : 0x4000) && mem<int>(row+8) == e.first();
    };
    check(running.enemy);
    for (auto& g : running.groups) check(g.enemy);
    return ok;
}

// The stock training dispatcher synchronously loads the briefing, runs the
// simulation and debriefs. The first exercise is substituted only on the way in from enter().
void __cdecl train(int index) {
    auto original = reinterpret_cast<void(__cdecl*)(int)>(0x452240);
    if (!available || !armed || index != 0 || !offline() || inTraining) {
        original(index);
        return;
    }
    auto list = mem<uint32_t>(trainingList);
    if (!valid(list)) return;
    char* path = reinterpret_cast<char*>(list + 32);
    if (_stricmp(path, "battles\\armor\\armor_1.txt") != 0) {
        OverlayShowToast("Proving Grounds: unexpected training path");
        return;
    }
    do {
        restart = false;
        running = setup;
        coverUntil = GetTickCount()+20000;
        remember();
        std::string text = running.battle(automated() && !testFires && !testAlly && !holdBlue && !GetEnvironmentVariableA("M1TP2_RANGE_VIEW",nullptr,0),testAlly);
        if (testBattle) {
            FILE* battle=std::fopen(".range-battle","rb");
            if (!battle) ExitProcess(2);
            text.resize(1024*1024);
            auto size=std::fread(text.data(),1,text.size(),battle);
            if (!size || size==text.size() || std::ferror(battle)) ExitProcess(2);
            std::fclose(battle);
            text.resize(size);
        }
        char temp[MAX_PATH]{}, full[MAX_PATH]{};
        if (text.empty() || !GetTempFileNameA("game", "pgr", 0, temp)) {
            OverlayShowToast("Cannot create the Proving Grounds battle in Game");
            return;
        }
        DWORD len = GetFullPathNameA(temp, MAX_PATH, full, nullptr);
        auto f = std::fopen(temp, "wb");
        bool ok = f && std::fwrite(text.data(), 1, text.size(), f) == text.size();
        if (f && std::fclose(f)) ok = false;
        if (!ok || !len || len >= MAX_PATH || std::strlen(temp) >= 256) {
            DeleteFileA(temp);
            OverlayShowToast("Cannot write the Proving Grounds battle");
            return;
        }
        auto& enemy = enemies[running.enemy];
        const bool supported = supportedTable();
        if (supported) prepareSpawns();
        if (!supported) {
            DeleteFileA(temp);
            OverlayShowToast("Unsupported platoon table. Range disabled.");
            return;
        }
        char originalPath[256];
        std::memcpy(originalPath, path, sizeof originalPath);
        missionPath = full;
        std::strcpy(path, temp);
        clearHistory();
        panel = true;
        inTraining = true;
        if (!testBattle) LogPrintf("[RANGE] Starting %s, %d x %s, %dm at %03d, %s\n", sites[running.site].name,
                  running.count, enemy.name, running.distance*100, running.bearing, skies[running.sky].name);
        if (!testBattle) for (auto& g : running.groups)
            LogPrintf("[RANGE] With %d x %s, %dm at %03d%s\n",g.count,enemies[g.enemy].name,g.distance*100,g.bearing,g.move && g.move!=Defend?", moving":"");
        bool missiles = RadioRangeMissileHook(true);
        if (!missiles) LogPrintf("[RANGE] Missile launches unavailable in telemetry\n");
        startLog();
        original(index);
        coverUntil = GetTickCount()+5000;
        m1::bunker::sites.clear();
        if (missiles && !RadioRangeMissileHook(false)) LogPrintf("[RANGE] Cannot restore missile hook\n");
        if (csv) {
            record("end");
            std::fclose(csv);
            csv = nullptr;
        }
        LogPrintf("[RANGE] Session totals %u shots, %u impacts, %u ticks\n", shots,impacts,elapsed);
        inTraining = false;
        if (nextSpawn != spawns.size()) LogPrintf("[RANGE] Spawned %u of %u groups\n",unsigned(nextSpawn),unsigned(spawns.size()));
        spawns.clear();
        if (mem<uint32_t>(trainingList) == list) std::memcpy(path, originalPath, sizeof originalPath);
        else restart = false;
        DeleteFileA(full);
        missionPath.clear();
        LogPrintf("[RANGE] %u impacts, %u damage, %u lethal\n", hits, damaged, lethal);
    } while (restart && offline());
}

void rearm() {
    uint32_t v = object(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (!v || mem<int>(v+0x38) != 1 || mem<int>(v+0x74) != 0) return;
    auto td = mem<uint32_t>(v+0x288);
    if (!valid(td) || !mem<uint8_t>(td+0x30)) return;
    for (int i=0; i<6; ++i) {
        int ammo = mem<int>(td+0x34+i*4);
        if (ammo < 0) continue;
        for (int j=0; j<6; ++j) {
            if (mem<int>(unitTable+12+j*4) != ammo) continue;
            int rounds = mem<int>(unitTable+36+j*4);
            if (rounds > 0) mem<int>(td+0x4c+i*4) = rounds;
            break;
        }
    }
}
} // namespace

bool automated() { return autoSeconds != 0; }
uint32_t menuTarget() { return walks ? uint32_t(reinterpret_cast<uintptr_t>(&mainMenu)) : dialogVA; }
// The stock menus still run underneath. A picture that stays this long means that one wants an answer.
bool loading() {
    return (walk != Walk::Off || alone()) && !g_stats.inGlide3D && int32_t(coverUntil-GetTickCount()) > 0;
}
bool captureFrame() {
    static bool captured = false;
    if (!automated() || captured || !started || !live()) return false;
    char seconds[8]{};
    if (!GetEnvironmentVariableA("M1TP2_RANGE_SNAPSHOT",seconds,sizeof seconds) || elapsed < unsigned(std::atoi(seconds))*100) return false;
    return captured = true;
}
void nestShot(uint32_t shooter, int weapon) {
    if (auto* nest=bunker::beltFed(weapon) ? bunker::find(shooter) : nullptr) {
        auto& fort=*nest;
        // MG61.wav contains a whole burst (~0.74 seconds). Emit it from
        // the actual firing slit, not once per bullet.
        unsigned now=mem<unsigned>(addr::g_GameTicks);
        if (!fort.rounds || now-fort.lastReport>=70) {
            auto muzzle=fort.barrel(2.25f,1.4f);
            SpatialAudioPlayOneShot(8,int(muzzle.x*256),int(muzzle.y*256),int(muzzle.z*256),165,106);
            fort.lastReport=now;
        }
        ++fort.rounds;
    }
}
void shot(uint32_t shooter, uint32_t projectile, int weapon) {
    ++shots;
    if (testSabot && shooter==mem<unsigned>(addr::g_PlayerVehicleId) && weapon==22) sabotFired=true;
    auto p = object(shooter);
    record("shot",p,p?object(mem<unsigned>(p+0x88)):0,projectile,weapon);
}
bool active() { return (inTraining && offline()) || (lanOn && NetLanSessionActive()); }
bool lan() { return lanOn; }
const Setup& next() { return setup; }
bool beginLan(const Setup& s, bool host) {
    endLan();
    if (!available || !s.valid()) return false;
    running = s;
    if (host && !supportedTable()) return false;
    kept = setup;
    if (host) remember();
    else setup = s;
    lanOn = true;
    lanHost = host;
    if (host) prepareSpawns();
    else { spawns.clear(); members.clear(); nextSpawn = 0; }
    clearHistory();
    started = leaving = coverPlaced = false;
    m1::bunker::sites.clear();
    if (!RadioRangeMissileHook(true)) LogPrintf("[RANGE] Missile launches unavailable in telemetry\n");
    if (host) startLog(); // one log, on the PC that runs the targets
    LogPrintf("[RANGE] Co-op practice, %s, setup %s\n",host?"host":"wingman",running.encode().c_str());
    return true;
}
void endLan() {
    if (!lanOn) return;
    lanOn = false;
    RadioRangeMissileHook(false);
    if (csv) {
        record("end");
        std::fclose(csv);
        csv = nullptr;
    }
    LogPrintf("[RANGE] Co-op practice over, %u impacts, %u damaged, %u destroyed\n",hits,damaged,lethal);
    if (!lanHost) setup = kept;
    spawns.clear();
    members.clear();
    m1::bunker::sites.clear();
}
void hear(const Line& line) { if (lanOn) put(line); }
void follow(const Setup& s) {
    if (!lanOn || lanHost) return;
    for (auto* to : {&setup,&running}) {
        to->protect = s.protect; to->targets = s.targets;
        to->unlimited = s.unlimited; to->returnFire = s.returnFire;
    }
    LogPrintf("[RANGE] Host settings: players %s, targets %s, ammunition %s\n",s.protect?"protected":"live",
              s.targets?"protected":"live",s.unlimited?"unlimited":"limited");
}
void openPanel() { panel = true; }
void finish() {
    coop::endForAll();
    endBattle();
}
void testLive() {
    setup.targets = running.targets = false;
    coop::shareRange();
}
bool levelIraqRange() { return active() && !testBattle && running.site==0; }
// The AI normally refuses to engage infantry with APFSDS. In the one-shot
// scratch exercise keep its target acquisition and substitute the selected
// round only at the instant it calls the stock fire function.
bool prepareBunkerDrill(void* vehicle) {
    if (holdBlue && onFoot(running.enemy)) return false;
    if (!testSabot || bunker::sites.empty()) return true;
    if (sabotFired) return false;
    auto td=tankData(reinterpret_cast<unsigned>(vehicle));
    if (!td || mem<int>(td+0x38)!=22) return false;
    mem<int>(td+0x80)=22;
    mem<int>(td+0xf4)=1;
    mem<int>(td+0xfc)=0;
    return true;
}
const char* battleOverride() {
    if (!active()) return nullptr;
    // Each read of the battle file spawns the platoons from the top.
    nextSpawn = 0;
    members.clear();
    return lanOn ? nullptr : missionPath.c_str(); // in co-op the Director redirects the file
}
bool beginSpawn(int platoon) {
    if (!active() || nextSpawn >= spawns.size() || spawns[nextSpawn].order.platoon != platoon) return false;
    int* units = &mem<int>(0x4847e0+52*platoon+8);
    std::memcpy(stockUnits,units,sizeof stockUnits);
    std::memcpy(units,spawns[nextSpawn].units,sizeof stockUnits);
    return true;
}
void endSpawn(uint32_t id) {
    auto& order = spawns[nextSpawn++].order;
    std::memcpy(&mem<int>(0x4847e0+52*order.platoon+8),stockUnits,sizeof stockUnits);
    auto group = object(id);
    if (!group || mem<int>(group+0x38) != 8 || !valid(mem<uint32_t>(group+0x288))) return;
    auto ids = reinterpret_cast<const uint32_t*>(mem<uint32_t>(group+0x288)+0x7c);
    for (int i=0;i<5;++i) if (object(ids[i])) members.push_back({ids[i],order.force});
}
static int forceOf(uint32_t p) {
    for (auto& m : members) if (m.id == mem<uint32_t>(p)) return m.force;
    return -1;
}

// The collision hook clips the projectile before native explosion processing.
void bunkerHit(unsigned round,uint32_t shelter) {
    auto* struck=bunker::find(shelter);
    if (!struck) return;
    auto& s=*struck;
    int ammo=mem<int>(round+0x74);
    const auto effect=bunker::effect(ammo,s.friendly);
    if (effect==bunker::Effect::None || s.destroyed()) return;
    // Each PC flies its own rounds. The others only see them stop.
    if (NetLanSessionActive() && mem<unsigned>(round)>>24!=mem<unsigned>(addr::g_LocalMachineId)) return;
    if (effect==bunker::Effect::Suppress) {
        // Only fire from the front arc comes through the slit.
        plants::Vec from;
        if (!RadioShooterPosition(round,from.x,from.z)) return;
        from.y=s.base.y+bunker::Site::sightY;
        if (!s.covers(from)) return;
    }
    if (!coop::reportHit(shelter,ammo)) strikeBunker(shelter,ammo,mem<unsigned>(round));
}
void strikeBunker(uint32_t shelter,int ammo,unsigned round) {
    auto* struck=bunker::find(shelter);
    if (!struck) return;
    auto& s=*struck;
    const auto effect=bunker::effect(ammo,s.friendly);
    if (effect==bunker::Effect::None || s.destroyed()) return;
    auto p=object(s.id);
    if (!p || mem<int>(p+0x38)!=13) return;
    unsigned now=mem<unsigned>(addr::g_GameTicks);
    const bool guarded=active() && setup.targets;
    const bool light=effect==bunker::Effect::Suppress;
    const bool already=s.stunned && s.suppressed(now);
    s.strike(ammo,now,guarded);
    if (light && already) return;
    if (s.destroyed()) {
        // Match infantry casualty handling without freeing the active object slot.
        auto td=mem<unsigned>(p+0x288);
        if (valid(td)) {
            for (int off=0x20;off<=0x2c;off+=4) mem<int>(td+off)=-1;
            mem<int>(td)=0;
            mem<uint8_t>(td+0x30)=0;
            mem<unsigned>(p+0x138)=now;
            mem<int>(p+0x3c)=-1;
            if (NetLanSessionActive()) { // full state to the other PCs now
                mem<int>(p+0x150)=mem<int>(p+0x14c)=0;
                reinterpret_cast<void(__cdecl*)(uint32_t)>(0x458150)(p);
            }
        }
    }
    if (!active()) return strongpoint::bunkerStruck(shelter,light);
    bool breached=effect==bunker::Effect::Breach && !guarded;
    const char* event=s.destroyed()?"bunker_destroyed":breached?"bunker_damaged":"bunker_suppressed";
    Line entry;
    entry.kind=s.destroyed()?2:breached?1:0;
    char weapon[64]{};
    CombatAIWeaponName(ammo,weapon,sizeof weapon);
    std::snprintf(entry.text,sizeof entry.text,"%s > %s bunker  |  %s",weapon,s.reinforced?"AT":"MG",
        s.destroyed()?"destroyed":breached?"damaged, suppressed 8 s":light?"suppressed 4 s":"suppressed 8 s");
    report(entry);
    LogPrintf("[RANGE] t=%u %s\n",now,entry.text);
    record(event,p,0,round,ammo);
}

static plants::Vec centre(uint32_t p) {
    return {mem<int>(p+0x40)/256.f,mem<int>(p+0x44)/256.f+1.2f,mem<int>(p+0x48)/256.f};
}

// Build the selected cover around the units of a force where they actually spawned.
static void placeCover(const Group& force,const std::vector<uint32_t>& units,plants::Vec eye) {
    using fieldworks::Kind;
    plants::Vec mid{};
    for (auto p:units) { auto c=centre(p); mid.x+=c.x/units.size(); mid.z+=c.z/units.size(); }
    float d=std::max(.01f,std::hypot(eye.x-mid.x,eye.z-mid.z));
    float fx=(eye.x-mid.x)/d,fz=(eye.z-mid.z)/d;
    auto put=[&](Kind kind,float x,float z,float dx,float dz,float length) {
        fieldworks::active.push_back({kind,x,z,dx,dz,length});
    };
    if (isBunker(force.enemy)) {
        // One position each. A trench runs out from both sides of the shelter.
        for (auto p:units) {
            const auto* s=bunker::find(mem<unsigned>(p));
            if (!s) continue;
            if (force.cover==1) put(Kind::Net,s->base.x,s->base.z,s->fz,-s->fx,12);
            else for (int side:{-1,1}) put(Kind::Trench,s->base.x+s->fz*side*19,s->base.z-s->fx*side*19,s->fz,-s->fx,26);
        }
    } else if (force.cover==2) {
        // Local v, and so the higher parapet, faces the player.
        float reach=0;
        for (auto p:units) {
            auto c=centre(p);
            reach=std::max(reach,std::abs((c.x-mid.x)*fz-(c.z-mid.z)*fx));
        }
        put(Kind::Trench,mid.x,mid.z,fz,-fx,std::min(500.f,reach*2+24));
        // Move riflemen up to the line, keeping their lateral spacing.
        if (onFoot(force.enemy)) for (auto p:units) {
            auto c=centre(p);
            float u=(c.x-mid.x)*fz-(c.z-mid.z)*fx;
            int x=int((mid.x+u*fz)*256),z=int((mid.z-u*fx)*256);
            mem<int>(p+0x40)=mem<int>(p+0x8c)=x;
            mem<int>(p+0x48)=mem<int>(p+0x94)=z;
        }
    } else if (onFoot(force.enemy)) put(Kind::Net,mid.x,mid.z,fz,-fx,12);
    else for (auto p:units) {
        auto c=centre(p);
        if (force.cover>=3) put(Kind::Revetment,c.x,c.z,fx,fz,18);
        if (force.cover!=3) put(Kind::Net,c.x,c.z,fx,fz,12);
    }
}
static void placeCover() {
    if (coverPlaced || testBattle) return;
    auto player=object(mem<unsigned>(addr::g_PlayerVehicleId));
    if (!player) return;
    coverPlaced=true;
    for (int i=0;i<running.forces();i++) {
        auto& force=running.force(i);
        if (!force.cover) continue;
        std::vector<uint32_t> units;
        for (auto& m:members) if (m.force==i)
            if (auto p=object(m.id); p && mem<int>(p+0x38)==(onFoot(force.enemy)?13:1)) units.push_back(p);
        if (!units.empty()) placeCover(force,units,centre(player));
    }
    if (!fieldworks::active.empty()) LogPrintf("[RANGE] Placed %u cover pieces\n",unsigned(fieldworks::active.size()));
}

static void placeBunkers() {
    auto player=object(mem<unsigned>(addr::g_PlayerVehicleId));
    if (!player) return;
    for (auto& m:members) {
        if (!isBunker(running.force(m.force).enemy) || bunker::find(m.id)) continue;
        auto p=object(m.id);
        if (!p || mem<int>(p+0x38)!=13 || !valid(mem<unsigned>(p+0x288))) continue;
        bunker::Site s;
        s.id=m.id;
        s.base={mem<int>(p+0x40)/256.f,mem<int>(p+0x44)/256.f,mem<int>(p+0x48)/256.f};
        float dx=mem<int>(player+0x40)/256.f-s.base.x,dz=mem<int>(player+0x48)/256.f-s.base.z;
        float d=std::max(.01f,std::hypot(dx,dz));
        float a=bunkerYaw[0]*.01745329252f;
        s.fx=(dx*std::cos(a)-dz*std::sin(a))/d; s.fz=(dx*std::sin(a)+dz*std::cos(a))/d;
        s.reinforced=running.force(m.force).enemy==15;
        bunker::sites.push_back(s);
        record("bunker_ready",p);
    }
}
static void updateBunkers() {
    if (testBattle) return;
    const bool turn=bunkerYaw[1]!=bunkerYaw[0] && started && elapsed>1500;
    const auto now=mem<unsigned>(addr::g_GameTicks);
    for (auto& s:bunker::sites) {
        auto p=object(s.id);
        if (!s.destroyed() && s.stunned && !s.suppressed(now)) {
            s.stunned=false;
            record("bunker_ready",p);
        }
        auto target=p?object(mem<unsigned>(p+0x88)):0;
        if (target && !s.destroyed()) s.track(centre(target),now);
        if (turn) {
            float a=(bunkerYaw[1]-bunkerYaw[0])*.01745329252f,c=std::cos(a),n=std::sin(a),x=s.fx;
            s.fx=x*c-s.fz*n; s.fz=x*n+s.fz*c;
            record("bunker_ready",p);
        }
    }
    if (turn) bunkerYaw[0]=bunkerYaw[1];
    placeBunkers();
}

bool holdFire(const void* vehicle, bool arc) {
    if (const auto* fort=vehicle && !bunker::sites.empty() ? bunker::find(*static_cast<const unsigned*>(vehicle)) : nullptr) {
        const auto& s=*fort;
        if (s.destroyed() || s.suppressed(mem<unsigned>(addr::g_GameTicks))) return true;
        // The stock crew is ordinary infantry that can fire in any direction.
        auto target=object(mem<unsigned>(reinterpret_cast<uint32_t>(vehicle)+0x88));
        if (arc && target && !s.covers(centre(target))) return true;
    }
    if (!active() || setup.returnFire || !vehicle) return false;
    uint32_t p = reinterpret_cast<uint32_t>(vehicle);
    uint32_t td = mem<uint32_t>(p+0x288);
    return valid(td) && (mem<uint32_t>(td+0x30) & 0xc000) == 0x4000;
}

void ordered(unsigned order) { if (order==1 || order==2) gunnerTold=true; }
// The gunner starts on hold fire so that he does not shoot before the player does in the sight. In the hatch, the chase
// view and the external views nobody else can fire the gun, so there he fires at will until F or H says otherwise.
static void freeGunner() {
    const int view=mem<int>(addr::g_CurrentView);
    if (gunnerTold || view<6 || view>8) return;
    const auto p=object(mem<unsigned>(addr::g_PlayerVehicleId));
    if (!p) return;
    gunnerTold=true;
    const auto orders=mem<int>(p+0x294)!=0x22 && mem<int>(p+0x28c)>0 ? p+0x28c+0x14 : p+0x28c+0x11c;
    auto& rule=mem<int>(orders+0x18);
    LogPrintf("[RANGE] Gunner fires at will from view %d (rule was %d)\n",view,rule);
    if (rule!=2) return;
    rule=1; // his own tank only, not the platoon on the LAN
    OverlayShowToast("Gunner: fire at will (H = hold fire, F = fire)");
}

void driveInput(int scan,bool dispatched) {
    if (csv && started && !leaving)
        record(dispatched?"drive":"key",object(mem<unsigned>(addr::g_PlayerVehicleId)),0,0,-1,nullptr,"",scan);
}
void onFrame() {
    if (!live() || leaving) return;
    // Planner START at 0x456c04. The clock runs while the vehicle AI is frozen.
    auto& planner = mem<int>(0x4810f8);
    if (planner) {
        if (!lanOn && planner == 1 && object(mem<unsigned>(addr::g_PlayerVehicleId))) {
            reinterpret_cast<void(__cdecl*)()>(0x431140)(); // release planner buttons
            char seed[16]{};
            auto n = GetEnvironmentVariableA("M1TP2_RANGE_SEED",seed,sizeof seed);
            if (n && n < sizeof seed) {
                // v1.2 rand() state, initialized once per private worker at planner START.
                auto& state = mem<uint32_t>(0x511700);
                state = std::strtoul(seed,nullptr,10);
                LogPrintf("[RANGE] Seed %u\n",state);
            }
            mem<int>(0x46ee34) = planner = 0;
            bool inside=GetEnvironmentVariableA("M1TP2_RANGE_INTERIOR",nullptr,0)!=0;
            bool sight=GetEnvironmentVariableA("M1TP2_RANGE_SIGHT",nullptr,0)!=0;
            reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(sight||!automated()?3:inside?1:8);
            if (char station[4]{}; automated() && GetEnvironmentVariableA("M1TP2_RANGE_VIEW",station,sizeof station))
                reinterpret_cast<void(__cdecl*)(int)>(0x437f30)(std::clamp(std::atoi(station),0,8));
        }
        return;
    }
    char magnification[4]{};
    if (automated() && GetEnvironmentVariableA("M1TP2_RANGE_SIGHT",magnification,sizeof magnification)==2) {
        // "10" selects the narrow field. Same flag the zoom key toggles (tank data +0x100).
        auto p=object(mem<unsigned>(addr::g_PlayerVehicleId));
        if (p && valid(mem<unsigned>(p+0x288))) mem<int>(mem<unsigned>(p+0x288)+0x100)=1;
    }
    // A picture of the nearest target through the thermal sight, without labels.
    if (automated() && GetEnvironmentVariableA("M1TP2_RANGE_THERMAL",nullptr,0)) {

        const auto p=object(mem<unsigned>(addr::g_PlayerVehicleId));
        unsigned best=0;
        double nearest=1e18;
        for (int i=0;p && i<std::clamp(mem<int>(addr::g_ObjectCount),0,512);++i) {
            const auto o=mem<unsigned>(addr::g_ObjectSlots+4u*unsigned(i));
            if (!valid(o) || mem<int>(o+0x38)!=1 || !valid(mem<unsigned>(o+0x288)) || (mem<unsigned>(mem<unsigned>(o+0x288)+0x30)&0xc000)!=0x4000) continue;
            const double d=std::hypot(double(mem<int>(o+0x40))-mem<int>(p+0x40),double(mem<int>(o+0x48))-mem<int>(p+0x48));
            if (d<nearest) nearest=d,best=o;
        }
        if (p && best && valid(mem<unsigned>(p+0x288))) {
            mem<int>(mem<unsigned>(p+0x288)+0x104)|=1;
            int dir=0,up=0,far_=0;
            reinterpret_cast<void(__cdecl*)(int,int,int,int,int,int,int*,int*,int*)>(0x4064f0)(mem<int>(best+0x40),mem<int>(best+0x44)+0x186,mem<int>(best+0x48),
                mem<int>(p+0x40),mem<int>(p+0x44)+0x250,mem<int>(p+0x48),&dir,&up,&far_);
            mem<int>(p+0x78)=dir;
            mem<int>(p+0x7c)=up;
        }
    }
    const bool runsTargets = !lanOn || lanHost;
    if (runsTargets) updateBunkers(); // a wingman's come from the host
    if (setup.unlimited) rearm();
    unsigned now = mem<unsigned>(addr::g_GameTicks);
    if (!started) {
        if (testAlly) LogPrintf("[RANGE] Observer %u\n",mem<unsigned>(addr::g_PlayerVehicleId));
        if (testBattle) LogPrintf("[RANGE] Loaded battle fixture, objective type=%d grid=%d,%d\n",
                                  mem<int>(0x87aaa4),mem<int>(0x87aaa8)/25600,mem<int>(0x87aaac)/25600);
        driveStep=0;
        // M1TP2_RANGE_VIEW: a test starts like a player, with the gunner on hold, and then goes to this view.
        gunnerTold=automated() && !GetEnvironmentVariableA("M1TP2_RANGE_VIEW",nullptr,0);
        startTick = now;
        coverPlaced = false;
        started = true;
        if (runsTargets) vehicles([](unsigned p,unsigned td) {
            const int force=forceOf(p);
            if (force<0 || running.force(force).enemy || !running.drill(force) || mem<int>(p+0x74)!=34 || (mem<unsigned>(td+0x30)&0xc000)!=0x4000) return;
            // Native dismount command 0x42bd73 sends the carried groups
            // out and prevents automatic re-embarkation during the bypass.
            using Order=void(__cdecl*)(unsigned,int,int,int,int,int,int,int);
            reinterpret_cast<Order>(0x457740)(mem<unsigned>(p),0x3e,0,0,0,0,0,0);
            record("dismount",p);
        });
        if (automated()) vehicles([](uint32_t p,uint32_t td) {
            LogPrintf("[RANGE] unit=%d id=%u skill=%d crew=%d,%d,%d,%d\n",mem<int>(p+0x74),mem<unsigned>(p),mem<int>(td+0x1c),
                      mem<int>(td+0x20),mem<int>(td+0x24),mem<int>(td+0x28),mem<int>(td+0x2c));
        });
        // M1TP2_RANGE_AIR: the player's tank carries MPAT only, with the fuze on Air.
        if (automated() && GetEnvironmentVariableA("M1TP2_RANGE_AIR",nullptr,0)) vehicles([](uint32_t p,uint32_t td) {
            if (mem<unsigned>(p)!=mem<unsigned>(addr::g_PlayerVehicleId)) return;
            mem<int>(td+0xf8)=1;
            for (int i=0;i<6;++i) if (mem<int>(td+0x34+4*i)!=24) mem<int>(td+0x4c+4*i)=0;
        });
        if (testFires) {
            int index=0;
            vehicles([&](uint32_t p,uint32_t td) {
                if (mem<unsigned>(p)==mem<unsigned>(addr::g_PlayerVehicleId))
                    damage::testFire(p,damage::Fire::Contained);
                else if ((mem<unsigned>(td+0x30)&0xc000)==0x4000 && index<4)
                    damage::testFire(p,static_cast<damage::Fire>(++index));
            });
        }
    }
    if (runsTargets) placeCover();
    elapsed = now-startTick;
    if (!runsTargets) return;
    // At zero speed stock 0x41c563 steers to +98, initially north even
    // when the scenario sets a different facing. Keep halted red tanks
    // oriented on their assigned sector until a new movement order.
    if (!testCampaign && !testBattle && running.any(isTank)) {
        vehicles([](unsigned p,unsigned td) {
            if (mem<int>(p+0x74)<27 || mem<int>(p+0x74)>30 || (mem<unsigned>(td+0x30)&0xc000)!=0x4000 || !mem<uint8_t>(td+0x30) ||
                mem<int>(p+0x70) || mem<int>(p+0x40)!=mem<int>(p+0x8c) ||
                mem<int>(p+0x48)!=mem<int>(p+0x94)) return;
            if (auto t=object(mem<unsigned>(p+0x88))) {
                auto dx=mem<int>(p+0x40)-mem<int>(t+0x40);
                auto dz=mem<int>(p+0x48)-mem<int>(t+0x48);
                mem<unsigned>(p+0x98)=unsigned(int64_t(std::atan2(double(dx),double(dz))*(4294967296./6.28318530718)));
            } else mem<unsigned>(p+0x98)=mem<unsigned>(p+0x4c);
        });
    }
    // The enemy crews get out while they fight, then the player's own tank burns, protected or not.
    if (testBail && elapsed>=1500) {
        testBail=false;
        vehicles([](uint32_t p,uint32_t td) {
            if ((mem<unsigned>(td+0x30)&0xc000)==0x4000) damage::drill(mem<unsigned>(p),damage::Fire::None,true);
        });
        damage::drill(mem<unsigned>(addr::g_PlayerVehicleId),damage::Fire::Contained,false);
    }
    // M1TP2_RANGE_HATCH: 1 keeps the player's commander up, 2 down. M1TP2_RANGE_SHELLS: a mission lands around him.
    char hatch[4]{};
    if (automated() && elapsed>=20 && !hatchSet && GetEnvironmentVariableA("M1TP2_RANGE_HATCH",hatch,sizeof hatch))
        for (int i=std::atoi(hatch);i>0;--i) tc_gun::nextHatch();
    if (elapsed>=20) hatchSet=true;
    freeGunner();
    // M1TP2_RANGE_HANDLE=degrees: at 2 s the player looks that far to the left, holds the turret handle for 4 s
    // and lets go. M1TP2_RANGE_KEYJ: the J key at 1 s.
    static int gripStep=0;
    char degrees[8]{};
    if (elapsed<20) gripStep=0;
    if (automated() && !gripStep && elapsed>=100) {
        gripStep=1;
        if (GetEnvironmentVariableA("M1TP2_RANGE_KEYJ",nullptr,0)) tc_gun::nextHatch();
    }
    if (automated() && gripStep && gripStep<5 && GetEnvironmentVariableA("M1TP2_RANGE_HANDLE",degrees,sizeof degrees))
        if (const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId)); me && tankData(me)) {
            const auto report=[&](const char* what) {
                LogPrintf("[RANGE] Handle %s: turret %.1f, look %.1f degrees from the hull, gunner's target %u\n",what,
                          int(mem<unsigned>(me+0x78)-mem<unsigned>(me+0x4c))/11930464.7,
                          int(mem<unsigned>(tankData(me)+0x128)-mem<unsigned>(me+0x4c))/11930464.7,mem<unsigned>(me+0x88));
            };
            const auto press=[](bool down) { // through the whole input path
                SDL_Event e{};
                e.type=down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.button=SDL_BUTTON_MIDDLE; e.button.down=down;
                SDL_PushEvent(&e);
            };
            if (gripStep==1 && elapsed>=200) {
                const auto turned=unsigned(int(std::atoi(degrees)*11930464.7));
                mem<unsigned>(tankData(me)+0x128)+=turned;
                mem<unsigned>(me+0x7d4)+=turned; // the loose cupola keeps its angle to the turret here
                report("before"); gripStep=2;
            } else if (gripStep==2 && elapsed>=210) { press(true); report("held"); gripStep=3; }
            else if (gripStep==3 && elapsed>=600) { report("laid"); press(false); gripStep=4; }
            else if (gripStep==4 && elapsed>=1100) { report("5 s later"); gripStep=5; }
        }
    // M1TP2_RANGE_PRESS=T,WheelUp,Look30: one a second from 2 s, keys and the wheel through the whole input path.
    static unsigned pressed=0;
    char presses[256]{};
    if (elapsed<20) pressed=0;
    if (automated() && elapsed>=200+100*pressed && GetEnvironmentVariableA("M1TP2_RANGE_PRESS",presses,sizeof presses)) {
        const char* name=std::strtok(presses,",");
        for (unsigned i=0;name && i<pressed;++i) name=std::strtok(nullptr,",");
        ++pressed;
        const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId));
        if (me && tankData(me))
            LogPrintf("[RANGE] Press %s: view %d, look %.2f degrees from the turret, %.2f up\n",name?name:"-",mem<int>(addr::g_CurrentView),
                      int(mem<unsigned>(tankData(me)+0x128)-mem<unsigned>(me+0x78))/11930464.7,mem<int>(tankData(me)+0x12c)/11930464.7);
        if (name && !std::strncmp(name,"Wheel",5)) {
            SDL_Event e{}; e.type=SDL_EVENT_MOUSE_WHEEL; e.wheel.y=name[5]=='U'?1.f:-1.f;
            SDL_PushEvent(&e);
        } else if (name && !std::strncmp(name,"Route",5) && me) { // a waypoint 900 m ahead
            const auto post=reinterpret_cast<void(__cdecl*)(uint32_t,int,int,int)>(0x4195A0);
            post(mem<uint32_t>(me),0x23,0,0);
            post(mem<uint32_t>(me),0x36,mem<int>(me+0x40),mem<int>(me+0x48)-900*256);
        } else if (name && !std::strncmp(name,"Look",4) && me && tankData(me)) {
            const auto by=unsigned(int(std::atoi(name+4)*11930464.7));
            mem<unsigned>(tankData(me)+0x128)+=by;
            mem<unsigned>(me+0x7d4)+=by;
        } else if (name && (!std::strncmp(name,"Right",5) || !std::strncmp(name,"Down",4)) && std::strpbrk(name,"0123456789")) {
            const float by=float(std::atoi(std::strpbrk(name,"-0123456789"))); // Right500, Down100: steps of the mouse
            SDL_Event e{}; e.type=SDL_EVENT_MOUSE_MOTION; (name[0]=='R'?e.motion.xrel:e.motion.yrel)=by;
            e.motion.x=640; e.motion.y=360;
            SDL_PushEvent(&e);
        } else if (name) for (bool down : {true,false}) {
            SDL_Event e{};
            e.type=down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.scancode=SDL_GetScancodeFromName(name); e.key.down=down;
            SDL_PushEvent(&e);
        }
    }
    // M1TP2_RANGE_TRIGGER=coax|50: a click takes the sight or the gun at 2.5 s, then the button is held from 3 s to 8 s.
    static int triggerStep=0;
    if (elapsed<20) triggerStep=0;
    char trigger[8]{};
    if (automated() && triggerStep<5 && GetEnvironmentVariableA("M1TP2_RANGE_TRIGGER",trigger,sizeof trigger))
        if (const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId)); me && tankData(me)) {
            const auto td=tankData(me);
            const auto press=[](bool down) {
                int w=0,h=0;
                VideoGetWindowSize(w,h);
                SDL_Event e{};
                e.type=down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.button=SDL_BUTTON_LEFT; e.button.down=down; e.button.x=w/2.f; e.button.y=h/2.f;
                SDL_PushEvent(&e);
            };
            const auto report=[&](const char* what) {
                GunneryTelemetry gun;
                GunneryGetTelemetry(gun);
                LogPrintf("[RANGE] Trigger %s: t=%u coax fired %u, .50 left %d\n",what,elapsed,gun.coaxRounds,mem<int>(td+0x130));
            };
            if (triggerStep==0 && elapsed>=200) {
                if (trigger[0]=='c') for (bool down : {true,false}) {
                    SDL_Event e{};
                    e.type=down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                    e.key.scancode=SDL_SCANCODE_5; e.key.down=down;
                    SDL_PushEvent(&e);
                }
                triggerStep=1;
            } else if (triggerStep==1 && elapsed>=250) { press(true); triggerStep=2; }
            else if (triggerStep==2 && elapsed>=260) { press(false); triggerStep=3; }
            else if (triggerStep==3 && elapsed>=300) { report("pulled"); press(true); triggerStep=4; }
            else if (triggerStep==4 && elapsed>=800) { report("let go"); press(false); triggerStep=5; }
        }
    if (static bool counted=false; automated() && triggerStep>=4) {
        if (triggerStep==4) counted=false;
        else if (!counted && elapsed>=900) {
            counted=true;
            GunneryTelemetry gun;
            GunneryGetTelemetry(gun);
            if (const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId)); me && tankData(me))
                LogPrintf("[RANGE] Trigger after: coax fired %u, .50 left %d\n",gun.coaxRounds,mem<int>(tankData(me)+0x130));
        }
    }
    if (testShells && elapsed>=500) {
        testShells=false;
        uint32_t caller=0;
        vehicles([&](uint32_t p,uint32_t td) { if ((mem<unsigned>(td+0x30)&0xc000)==0x4000) caller=p; });
        if (const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId)); me && caller)
            reinterpret_cast<void(__cdecl*)(int,int,int,int,int,int,uint32_t)>(0x42DF10)(mem<int>(me+0x40),0,mem<int>(me+0x48),52,8,
                mem<int>(caller+0x17c),mem<uint32_t>(caller));
    }
    // M1TP2_RANGE_TC_HIT: the commander is hit after ten seconds, as soon as the crew is talking.
    if (static bool wounded=false; automated() && GetEnvironmentVariableA("M1TP2_RANGE_TC_HIT",nullptr,0)) {
        if (elapsed<20) wounded=false;
        if (!wounded && elapsed>=1000 && SpeechCrewTalking(30)) {
            wounded=true;
            for (int i=0;i<4;++i) // they go on talking
                reinterpret_cast<void(__cdecl*)(uint32_t,int,int,int)>(0x456D30)(mem<unsigned>(addr::g_PlayerVehicleId),13,0,0);
            tc_gun::testWound();
        }
    }
    // M1TP2_RANGE_COAX: helicopters within 1,700 m take coax hits from the player, six a second as in a well laid burst.
    if (static unsigned nextRound=0; automated() && GetEnvironmentVariableA("M1TP2_RANGE_COAX",nullptr,0)) {
        if (elapsed<20) nextRound=0;
        const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId));
        if (me && elapsed>=nextRound) {
            nextRound=elapsed+17;
            aircraft([&](uint32_t p, uint32_t) {
                const threat::Point a{mem<int>(me+0x40)/256.f,mem<int>(me+0x48)/256.f},b{mem<int>(p+0x40)/256.f,mem<int>(p+0x48)/256.f};
                if (std::hypot(a.x-b.x,a.z-b.z)<1700 && threat::clear(a,mem<int>(me+0x44)/256.f+2,b,mem<int>(p+0x44)/256.f+2))
                    threat::struck(p,mem<unsigned>(me),49);
            });
        }
    }
    // M1TP2_RANGE_FLIGHT=second:x:z[:route] sends our helicopters to a point in metres from the player, as IVIS does.
    // With "route" it becomes the first of two waypoints and the second lies 1,500 m beyond.
    static unsigned flightAt=0;
    char flight[48]{};
    int second=0,fx=0,fz=0;
    if (automated() && elapsed<20) flightAt=0;
    if (automated() && !flightAt && GetEnvironmentVariableA("M1TP2_RANGE_FLIGHT",flight,sizeof flight) &&
        std::sscanf(flight,"%d:%d:%d",&second,&fx,&fz)==3 && elapsed>=unsigned(second)*100) {
        flightAt=elapsed;
        if (const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId)))
            for (int i=0;i<mem<int>(addr::g_ObjectCount);++i) {
                const auto p=mem<uint32_t>(addr::g_ObjectSlots+4*i);
                if (!valid(p) || mem<int>(p+0x38)!=9) continue;
                const auto td=mem<uint32_t>(p+0x288);
                if ((mem<unsigned>(td+0x30)&0xc000)!=0x8000 || mem<unsigned>(td+0x98)) continue;
                const auto post=reinterpret_cast<void(__cdecl*)(uint32_t,int,int,int)>(0x4195A0);
                const auto id=mem<uint32_t>(p);
                const int x=mem<int>(me+0x40)+fx*256,z=mem<int>(me+0x48)+fz*256;
                const bool route=std::strstr(flight,"route")!=nullptr;
                if (route) post(id,0x23,0,0);
                post(id,0x36,x,z);
                if (route) post(id,0x2c,x+1500*256,z);
                LogPrintf("[RANGE] Helicopter %08X ordered to (%d, %d)\n",id,x/256,z/256);
            }
    }
    if (testRepair && elapsed>=200) {
        testRepair=false;
        damage::throwTrack(mem<unsigned>(addr::g_PlayerVehicleId));
        damage::requestTrackRepair();
    }
    // M1TP2_RANGE_TURN: 1 a track breaks, he turns right with the arrow key, sends the men out and tries to turn left.
    // 2 the same keys with both tracks, 3 a track breaks again every quarter second, to log the side.
    // 4 he drives off, the track breaks at speed and he sends the men out at once. The tank is then shoved and turned.
    // 5 every tank but his loses a track and stands with its side to him.
    static int turnStep=0;
    if (elapsed<20) turnStep=0;
    char turns[4]{};
    if (automated() && GetEnvironmentVariableA("M1TP2_RANGE_TURN",turns,sizeof turns)) {
        const auto me=object(mem<unsigned>(addr::g_PlayerVehicleId));
        static unsigned told=0;
        if (elapsed<20) told=0;
        if (me && elapsed>=told+100) {
            told=elapsed;
            LogPrintf("[RANGE] Turn %u: hull %.1f, ordered %.1f, speed %d, at %.2f %.2f\n",elapsed,mem<unsigned>(me+0x4c)/11930464.7,
                      mem<unsigned>(me+0x98)/11930464.7,mem<int>(me+0x70),mem<int>(me+0x40)/256.f,mem<int>(me+0x48)/256.f);
        }
        const auto press=[](SDL_Scancode key) {
            SDL_Event e{};
            e.type=SDL_EVENT_KEY_DOWN; e.key.scancode=key; e.key.down=true; SDL_PushEvent(&e);
            e.type=SDL_EVENT_KEY_UP; e.key.down=false; SDL_PushEvent(&e);
        };
        if (std::atoi(turns)==4 && me) {
            if (elapsed>=20+30u*turnStep && turnStep<5) { ++turnStep; press(SDL_SCANCODE_UP); }
            if (turnStep==5 && elapsed>=1000) { ++turnStep; damage::throwTrack(mem<unsigned>(me)); damage::requestTrackRepair(); }
            if (turnStep==6 && elapsed>=2700) { ++turnStep; mem<int>(me+0x40)+=768; mem<unsigned>(me+0x4c)+=0x10000000; }
            if (elapsed%100<3) for (const auto& m : bailout::targets(mem<unsigned>(me))) {
                const auto hull=crewman::hullFrame(me);
                const auto d=crewman::operator-(m.at,hull.at);
                LogPrintf("[RANGE] Man %d at %u: %.2f m right, %.2f m back of the middle\n",m.man,elapsed,
                          crewman::dot(d,hull.right),crewman::dot(d,hull.back));
            }
        }
        else if (std::atoi(turns)==5) {
            if (elapsed>=300 && !turnStep) {
                turnStep=1;
                vehicles([&](uint32_t p,uint32_t) {
                    if (p==me || !damage::canDrill(mem<unsigned>(p))) return;
                    mem<unsigned>(p+0x4c)+=0x40000000;
                    damage::throwTrack(mem<unsigned>(p));
                });
            }
            if (elapsed%100==0) vehicles([&](uint32_t p,uint32_t td) {
                if (p!=me && (mem<unsigned>(td+0xb4)&1))
                    LogPrintf("[RANGE] Unit %d %08X side %x at %u: hull %.1f, alive %d, target %08X\n",mem<int>(p+0x74),mem<unsigned>(p),
                              mem<unsigned>(td+0x30)&0xc000,elapsed,mem<unsigned>(p+0x4c)/11930464.7,mem<uint8_t>(td+0x30),mem<unsigned>(p+0x88));
            });
        }
        else if (std::atoi(turns)==3) {
            if (me) mem<unsigned>(me+0x4c)=mem<unsigned>(me+0x98)=0; // north, whoever fires
            if (me && elapsed>=200 && elapsed%25==0) mem<unsigned>(tankData(me)+0xb4)&=~1u;
            else if (me && elapsed>=200 && elapsed%25==3) damage::throwTrack(mem<unsigned>(me));
        }
        else if (!turnStep && elapsed>=200) { turnStep=1; if (std::atoi(turns)==1) damage::throwTrack(mem<unsigned>(addr::g_PlayerVehicleId)); }
        else if (turnStep>0 && turnStep<=8 && elapsed>=300u+60*turnStep) { ++turnStep; press(SDL_SCANCODE_RIGHT); }
        else if (turnStep==9 && elapsed>=1500) { ++turnStep; damage::requestTrackRepair(); }
        else if (turnStep>9 && turnStep<14 && elapsed>=1600u+60*(turnStep-9)) { ++turnStep; press(SDL_SCANCODE_LEFT); }
    }
    static const bool driveOn=GetEnvironmentVariableA("M1TP2_RANGE_DRIVE",nullptr,0)==3; // a number above 9: he does not stop
    if (testDrive && driveStep<(driveOn ? 1u : 4u) && elapsed>=200+driveStep*550) {
        // Two presses in the same pump expose overwritten movement orders.
        constexpr SDL_Scancode keys[]={SDL_SCANCODE_B,SDL_SCANCODE_N,SDL_SCANCODE_S,SDL_SCANCODE_N};
        for (auto key : {keys[driveStep],SDL_SCANCODE_2}) {
            SDL_Event ev{};
            ev.type=SDL_EVENT_KEY_DOWN;
            ev.key.scancode=key;
            ev.key.down=true;
            SDL_PushEvent(&ev);
            ev.type=SDL_EVENT_KEY_UP;
            ev.key.down=false;
            SDL_PushEvent(&ev);
        }
        ++driveStep;
    }
    if (elapsed >= nextSample || (automated() && elapsed >= autoSeconds*100)) {
        vehicles([](uint32_t p, uint32_t) {
            record("state",p,object(mem<unsigned>(p+0x88)));
        });
        aircraft([](uint32_t p, uint32_t) { record("aircraft",p,object(mem<unsigned>(p+0x88))); });
        if (running.any([](int e){ return e==0 || onFoot(e); })) {
            int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
            for (int i=0;i<n;i++) {
                auto p=mem<unsigned>(addr::g_ObjectSlots+i*4);
                if (valid(p) && mem<int>(p+0x38)==13) record("infantry",p,object(mem<unsigned>(p+0x88)));
            }
        }
        if (csv) std::fflush(csv);
        nextSample = elapsed+100;
    }
    if (automated() && elapsed >= autoSeconds*100) {
        leaving = true;
        deploy::fixture();
        endBattle();
        if (again == 2) { again = 1; restart = true; }
    }
}

Hit* currentHit() { return current; }
bool protectsTargets() { return active() && setup.targets; }
bool tactics() {
    if (testCampaign || testBattle) return testCampaign;
    for (int i=0;i<running.forces();++i) if (running.force(i).tactical()) return true;
    return false;
}
static int ordersOf(uint32_t p) {
    const int f = forceOf(p);
    return f>=0 && f<running.forces() && running.force(f).tactical() ? running.force(f).move : int(Hold);
}
bool tactical(uint32_t p) { return !active() || testCampaign || testBattle || ordersOf(p)!=Hold; }
bool attacks(uint32_t p) { return active() && ordersOf(p)==Attack; }
bool protectedVehicle(uint32_t id) {
    const bool player = id==mem<unsigned>(addr::g_PlayerVehicleId) || (lanOn && crewTank(object(id)));
    return active() && (player ? setup.protect : setup.targets);
}
void damageEvent(uint32_t p,const char* event,uint32_t projectile) {
    if (!active()) return;
    record(event,p,0,projectile);
    // The owner of a vehicle works out its damage. The others hear of it.
    if (lanOn && mem<unsigned>(p)>>24!=(mem<unsigned>(addr::g_LocalMachineId)&0xff)) return;
    Line e;
    e.kind=3;
    std::snprintf(e.text,sizeof e.text,"%s  |  %s",label(p).c_str(),event);
    report(e);
}
void beginHit(Hit& h) {
    h.previous = current;
    current = &h;
}

// Called after stock armor/impact calculations, before any damage, crew,
// explosion or kill bookkeeping. Only protected hits take the early return.
extern "C" int __cdecl RangeResolve(uint32_t vehicle, int zone, int* score) {
    if (int path=damage::terminal(vehicle)) return path;
    if (!current || current->vehicle != vehicle) return 0;
    Hit& h = *current;
    h.zone = zone;
    h.protectedHit = protectedVehicle(mem<uint32_t>(vehicle));
    *score = damage::resolve(h,*score);
    h.score = h.detail.enhanced ? h.detail.score : *score;
    h.detail.effective = *score;
    if (!h.protectedHit) return 0;
    auto td = mem<uint32_t>(vehicle+0x288);
    unsigned armor = mem<unsigned>(td+0x84), unit = mem<unsigned>(vehicle+0x74);
    if (unsigned(zone) <= 6 && armor < 30 && unit < 94) {
        uint32_t mask = mem<uint32_t>(0x4696e4 + armor*200 + zone*28);
        uint32_t row = unitTable + unit*128;
        int i=0;
        h.result = predict(*score, mask, mem<int>(row+108), mem<int>(row+112), [&] {
            if (*score>100 && h.detail.enhanced)
                return i++ ? damage::crewRoll(100) : damage::killRoll(100);
            return reinterpret_cast<int(__cdecl*)(int)>(0x41e640)(100);
        });
        if (h.detail.enhanced)
            h.result.crew=h.result.killed ? h.detail.crewBefore : h.result.crew & h.detail.crewBefore;
    }
    return 1;
}

// At 0x4092dc ESI is the target, stack +18h the resolved zone and +1ch
// the score. Replay the displaced mov/cmp with flags intact on normal hits.
__attribute__((naked)) static void resolveThunk() {
    asm volatile(
        "pushal\n\t"
        "leal 60(%%esp), %%eax\n\t"
        "pushl %%eax\n\t"
        "pushl 60(%%esp)\n\t"
        "pushl %%esi\n\t"
        "call _RangeResolve\n\t"
        "addl $12, %%esp\n\t"
        "cmpl $3, %%eax\n\t"
        "je 3f\n\t"
        "cmpl $2, %%eax\n\t"
        "je 2f\n\t"
        "testl %%eax, %%eax\n\t"
        "popal\n\t"
        "jnz 1f\n\t"
        "movl 28(%%esp), %%eax\n\t"
        "cmpl $80, %%eax\n\t"
        "pushl $0x4092e3\n\t"
        "ret\n\t"
        "1: pushl $0x409749\n\t"
        "ret\n\t"
        "2: popal\n\t"
        "pushl $0x409330\n\t"
        "ret\n\t"
        // Abandonment enters the loss notifications after the four KIA writes.
        "3: popal\n\t"
        "movl 16(%%esp), %%ebx\n\t"
        "addl $168, %%ebx\n\t"
        "movl $3, %%edi\n\t"
        "pushl $0x409356\n\t"
        "ret\n\t" ::: "memory"
    );
}

bool endHit(Hit& h, bool dead, uint32_t newBits) {
    current = h.previous;
    if (h.zone < 0) return false;
    damage::complete(h,dead);
    if (!active()) return false;
    if (!h.protectedHit) h.result = {newBits,dead,h.detail.casualties};
    auto& result = h.result;
    const char* zones[] = {"front hull","side hull","rear hull","front turret","side turret","rear turret","top"};
    const char* zone = unsigned(h.zone) < 7 ? zones[h.zone] : "unknown";
    // Aircraft share the seven armor zones but have no hull, turret or optics.
    const bool flying = isAircraft(h.vehicle);
    if (flying && unsigned(h.zone) < 6) {
        const char* sides[] = {"front","side","rear"};
        zone = sides[h.zone%3];
    }
    uint32_t shooter = object(h.owner);
    if (!shooter) shooter = firedBy(h.projectile);
    ++impacts;
    record("hit",shooter,h.vehicle,h.projectile,h.weapon,&h,zone);
    char weapon[48], dist[32] = "";
    CombatAIWeaponName(h.weapon, weapon, sizeof weapon);
    if (shooter) {
        float dx = (mem<int>(shooter+0x40) - mem<int>(h.vehicle+0x40))/256.f;
        float dz = (mem<int>(shooter+0x48) - mem<int>(h.vehicle+0x48))/256.f;
        std::snprintf(dist,sizeof dist," %.0fm",std::hypot(dx,dz));
    }
    std::string description;
    if (result.killed) description = "kill";
    else if (flying) description = result.bits || result.crew ? "damaged" : "no new damage";
    else {
        if (result.bits & 1) description += "track ";
        if (result.bits & 2) description += "engine ";
        // These match the seven crew callouts in ApplyHit at 0x409616..0x4096e6.
        if (result.bits & 4) description += "laser ";
        if (result.bits & 8) description += "thermal ";
        if (result.bits & 16) description += "TC viewer ";
        if (result.bits & 32) description += "computer ";
        if (result.bits & 64) description += "gunner sight ";
        if (result.crew) description += "crew ";
        if (!description.empty()) description.pop_back();
        if (description.empty()) description = "no new damage";
    }
    if (h.detail.rejected) description += h.protectedHit ? " / ERA stopped round (panel preserved)" : " / ERA";
    if (h.detail.fire!=damage::Fire::None) {
        static const char* risks[]={"","fire","evacuation","burnout","cook-off"};
        description += " / ";
        description += h.protectedHit ? risks[int(h.detail.fire)] : "fire";
    }
    Line entry;
    entry.kind = result.killed ? 2 : result.bits || result.crew || h.detail.fire!=damage::Fire::None;
    std::snprintf(entry.text,sizeof entry.text,"%s > %s  |  %s%s%s  |  %s  |  %s%s",
                  label(shooter).c_str(),label(h.vehicle).c_str(),weapon,dist,h.splash ? " splash" : "",zone,
                  h.protectedHit ? "SIM: " : "",description.c_str());
    report(entry);
    LogPrintf("[RANGE] t=%u %s (score=%d bits=%08X crew=%X)\n",mem<unsigned>(addr::g_GameTicks),
              entry.text,h.score,result.bits,result.crew);
    return h.protectedHit && entry.kind;
}

namespace {
bool showLabels = !GetEnvironmentVariableA("M1TP2_RANGE_THERMAL",nullptr,0);
struct Tag { Anchor at; bool blue; char text[80]; };
Tag tags[64]; // player, main target and additional groups
unsigned tagCount;

void drawLabels(int height) {
    unsigned count = tagCount;
    tagCount = 0; // never reuse a projection after a view change
    if (!count || !live() || !showLabels || action_cam::on() || mem<int>(addr::g_CurrentView)==2) return;
    int vx,vy,w,h;
    VideoGetViewport(true,vx,vy,w,h);
    float sx=w/640.f, sy=h/480.f, top=float(height-vy-h);
    bool sight = RealisticSightActive();
    if (sight && RealisticSightBlankState()) return;
    auto geo = RealisticSightGetGeometry();
    auto* draw = ImGui::GetBackgroundDrawList();
    struct Box { float l,t,r,b; const char* text; ImU32 color; };
    Box placed[IM_ARRAYSIZE(tags)];
    int n = 0;
    for (unsigned i=0;i<count;++i) {
        auto& tag = tags[i];
        float x = vx+sx*tag.at.x, y = top+sy*tag.at.y;
        auto size = ImGui::CalcTextSize(tag.text);
        float hw = size.x*.5f+6, bottom = y-10, line = size.y+6;
        // Raise overlapping labels together with their leader lines.
        for (int j=0;j<n;++j) {
            auto& a = placed[j];
            if (a.l < x+hw+2 && x-hw-2 < a.r && bottom > a.t-2 && bottom-line < a.b+2) {
                bottom = a.t-3;
                j = -1;
            }
        }
        ImU32 color = tag.blue ? IM_COL32(143,213,255,255) : IM_COL32(255,185,122,255);
        Box box{x-hw,bottom-line,x+hw,bottom,tag.text,color};
        if (box.l < vx || box.r > vx+w || box.t < top || y > top+h) continue;
        if (sight && std::hypot(std::abs(x-vx-geo.cx*sx)+hw,
                               std::max(std::abs(box.t-top-geo.cy*sy),std::abs(y-top-geo.cy*sy))) > kSightRadius*sy) continue;
        // Stock binoculars mask the top and bottom of the world pass.
        if (mem<int>(addr::g_CurrentView)==7) {
            auto inLens = [&](float u,float v) {
                if (BinocularsActive()) return InBinoculars((u-vx-w*.5f)/sy,(v-top-h*.5f)/sy,w*.5f/sy);
                return std::hypot(std::abs(u-vx-w*.5f)-140*sy,v-top-195*sy)<143*sy;
            };
            if (!inLens(x,y) || !inLens(box.l,box.t) || !inLens(box.r,box.t)) continue;
        }
        placed[n++] = box;
        draw->AddLine({x,bottom},{x,y},color,1.4f);
    }
    for (int i=0;i<n;++i) {
        const auto& box = placed[i];
        draw->AddRectFilled({box.l,box.t},{box.r,box.b},IM_COL32(8,13,17,204),4);
        draw->AddText({box.l+6,box.t+3},box.color,box.text);
    }
}
} // namespace

void collectLabels(Project project) {
    tagCount = 0;
    if (!showLabels || !live()) return;
    int view = mem<int>(addr::g_CurrentView);
    if (view == 2) return;
    auto player = object(mem<unsigned>(addr::g_PlayerVehicleId));
    for (const auto& s:bunker::sites) {
        if (tagCount==IM_ARRAYSIZE(tags) || !project(s.base.x,s.base.y+3.5f,s.base.z,tags[tagCount].at)) continue;
        auto& tag=tags[tagCount++];
        tag.blue=false;
        const auto now=mem<unsigned>(addr::g_GameTicks);
        const char* status=s.destroyed()?"Destroyed":s.empty?"Empty":s.suppressed(now)?"Suppressed":
            s.reloading(now)?"Reloading":s.breaches?"Damaged":
            player && !s.covers(centre(player))?"No shot":"Ready";
        std::snprintf(tag.text,sizeof tag.text,"%s bunker  %s",s.reinforced?"AT":"MG",status);
    }
    auto label = [&](uint32_t p,uint32_t td) {
        if (!mem<uint8_t>(td+0x30) || tagCount == IM_ARRAYSIZE(tags)) return;
        if (view != 8 && p == player) return;
        auto& tag = tags[tagCount];
        if (!project(mem<int>(p+0x40)/256.f,mem<int>(p+0x44)/256.f+3.5f,mem<int>(p+0x48)/256.f,tag.at)) return;
        tag.blue = (mem<unsigned>(td+0x30)&0xc000)==0x8000;
        if (player && player != p) {
            float dx = (mem<int>(p+0x40)-mem<int>(player+0x40))/256.f;
            float dz = (mem<int>(p+0x48)-mem<int>(player+0x48))/256.f;
            std::snprintf(tag.text,sizeof tag.text,"%s  %.0f m",unitName(p),std::hypot(dx,dz));
        } else std::snprintf(tag.text,sizeof tag.text,"%s",unitName(p));
        ++tagCount;
    };
    vehicles(label);
    aircraft(label);
}

void menuItem() {
    if (available && (offline() || NetLanSessionActive()) && (active() || !g_stats.inGlide3D))
        ImGui::MenuItem("Range", nullptr, &panel);
}

// The enemy nearest to the player's line of fire, for the buttons that act on one vehicle.
static uint32_t drillTarget(uint32_t player) {
    uint32_t best=0;
    double least=1e9;
    if (player) vehicles([&](uint32_t p,uint32_t td) {
        if (!mem<uint8_t>(td+0x30) || (mem<unsigned>(td+0x30)&0xc000)!=0x4000) return;
        const double dx=mem<int>(player+0x40)-mem<int>(p+0x40), dz=mem<int>(player+0x48)-mem<int>(p+0x48);
        const auto to=uint32_t(int64_t(std::atan2(dx,dz)*(4294967296./6.28318530718)));
        const double off=std::abs(double(int32_t(to-mem<uint32_t>(player+0x78))));
        if (off<least) { least=off; best=p; }
    });
    return best;
}
static void drillControls() {
    static int kind=0;
    constexpr damage::Fire fires[]={damage::Fire::Contained,damage::Fire::Evacuate,damage::Fire::BurnOut,damage::Fire::CookOff};
    const auto player=object(mem<unsigned>(addr::g_PlayerVehicleId)), target=drillTarget(player);
    const uint32_t own=player ? mem<unsigned>(player) : 0, enemy=target ? mem<unsigned>(target) : 0;
    ImGui::SeparatorText("Fires and bail-outs");
    if (!damage::enabled()) { ImGui::TextDisabled("Needs Enhanced Damage."); return; }
    if (target) ImGui::Text("Enemy nearest your sight: %s, %.0f m",unitName(target),
        std::hypot(mem<int>(target+0x40)-mem<int>(player+0x40),mem<int>(target+0x48)-mem<int>(player+0x48))/256.);
    else ImGui::TextDisabled("No enemy vehicle left.");
    ImGui::SetNextItemWidth(220);
    ImGui::Combo("##fireKind",&kind,"Crew puts it out\0Crew bails out\0Burns out\0Ammunition cooks off\0");
    ImGui::BeginDisabled(!enemy || !damage::canDrill(enemy));
    if (ImGui::Button("Enemy on fire")) damage::drill(enemy,fires[kind],false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const auto crew=tankData(player);
    ImGui::BeginDisabled(!crew || !mem<uint8_t>(crew+0x30) || !damage::canDrill(own));
    if (ImGui::Button("My tank on fire")) damage::drill(own,fires[kind],false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!enemy || !damage::canDrill(enemy));
    if (ImGui::Button("Enemy crew bails out")) damage::drill(enemy,damage::Fire::None,true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!crew || !mem<uint8_t>(crew+0x30) || !damage::canDrill(own));
    if (ImGui::Button("Throw my track")) { damage::throwTrack(own); }
    ImGui::EndDisabled();
    ImGui::TextDisabled(NetLanSessionActive() && !NetLanIsHost() ? "Only the host can do this to the enemy." :
                                                                   "Works on protected vehicles too. Close F12 to watch.");
}

void draw(bool menu, int width, int height) {
    if (loading()) {
        const char* text = "Practice range";
        auto* over = ImGui::GetBackgroundDrawList();
        const float size = std::max(20.f,height*.03f), wide = ImGui::GetFont()->CalcTextSizeA(size,1e6f,0,text).x;
        over->AddRectFilled({0,0},{float(width),float(height)},IM_COL32(10,14,16,255));
        over->AddText(nullptr,size,{(width-wide)*.5f,height*.47f},IM_COL32(205,190,150,255),text);
    }
    if (!available || (!offline() && !NetLanSessionActive()) || (g_stats.inGlide3D && !active())) return;
    if (!menu) drawLabels(height);
    else tagCount = 0;
    auto showLines = [](unsigned maxLines) {
        for (unsigned i=0; i<std::min(lines,maxLines); ++i) {
            auto& line = history[(lines-1-i) % IM_ARRAYSIZE(history)];
            if (line.danger) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1,.72f,.38f,1));
            ImGui::TextWrapped("%s",line.text);
            if (line.danger) ImGui::PopStyleColor();
        }
    };
    if (!menu && active() && g_stats.inGlide3D && feed && !action_cam::on()) {
        ImGui::SetNextWindowPos({float(width)-12,52},ImGuiCond_Always,{1,0});
        ImGui::SetNextWindowSize({std::min(510.f,width*.49f),0});
        ImGui::SetNextWindowBgAlpha(.77f);
        if (ImGui::Begin("##rangeFeed",nullptr,ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextColored({.56f,.92f,.7f,1},"PROVING GROUNDS    F12    %u impacts",hits);
            ImGui::TextDisabled("Player %s   /   Targets %s",setup.protect?"protected":"live",setup.targets?"protected":"live");
            showLines(4);
        }
        ImGui::End();
    }
    if (!menu || !panel) return;
    // Right of the Settings window where there is room for both.
    ImGui::SetNextWindowPos({std::max(width*.5f,std::min(824.f,width-362.f)),height*.52f},ImGuiCond_Appearing,{.5f,.5f});
    ImGui::SetNextWindowSize({std::min(700.f,width-24.f),std::min(760.f,height-60.f)},ImGuiCond_Appearing);
    if (ImGui::Begin("Proving Grounds",&panel,ImGuiWindowFlags_NoSavedSettings)) {
        const bool session = NetLanSessionActive(), guest = session && !NetLanIsHost();
        if (session && !active()) {
            if (guest) ImGui::TextWrapped("The host sets up the practice range.");
            else {
                bool on = coop::practiceNext();
                if (ImGui::Checkbox("Next battle is a practice range",&on)) coop::setPractice(on);
                ImGui::TextWrapped("Close this and press START in the Waiting Room. The campaign is not touched.");
            }
        } else if (!active()) {
            const bool ready = walks && GetTickCount()-menuSeen < 500;
            ImGui::BeginDisabled(!ready);
            if (ImGui::Button("Start the range")) {
                enter();
                OverlayToggle();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled(ready ? "Your campaign is not touched." : "Go back to the main menu to start.");
        } else {
            ImGui::TextColored({.56f,.92f,.7f,1},"ON RANGE    %d x %s    %d m    %s",
                running.count,enemies[running.enemy].name,running.distance*100,skies[running.sky].name);
            if (!running.groups.empty()) {
                ImGui::SameLine();
                ImGui::Text("+ %d group%s",int(running.groups.size()),running.groups.size()>1?"s":"");
            }
            ImGui::TextDisabled(guest ? "The host sets up the range." : session ? "Terrain, time, orders and placement take effect in the next battle."
                                                                              : "Terrain, time, orders and placement take effect on restart.");
        }
        ImGui::BeginDisabled(guest);
        controls(setup);
        ImGui::EndDisabled();
        if (active() && (running.protect != setup.protect || running.targets != setup.targets ||
                         running.unlimited != setup.unlimited || running.returnFire != setup.returnFire)) {
            running.protect = setup.protect;
            running.targets = setup.targets;
            running.unlimited = setup.unlimited;
            running.returnFire = setup.returnFire;
            record("settings");
            if (lanOn) coop::shareRange();
        }
        ImGui::Checkbox("Show impact feed", &feed);
        ImGui::SameLine();
        ImGui::Checkbox("Show unit labels", &showLabels);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Training aid. Labels can reveal vehicles behind cover.");
        if (active() && csv) ImGui::TextDisabled("Recording to RangeLogs   /   %u shots   /   %u impacts",shots,impacts);
        if (live()) {
            if (session) {
                if (!guest && ImGui::Button("End for everyone")) {
                    finish();
                    OverlayToggle();
                }
            } else {
                // Let the original loop perform its full teardown before re-entering training.
                // Stock "end battle" computes the debrief data and schedules exit.
                // Skip its ten-second countdown in this single-player exercise.
                const bool reset = ImGui::Button("Restart with this setup");
                ImGui::SameLine();
                if (ImGui::Button("Main menu") || reset) {
                    endBattle();
                    restart = reset;
                    OverlayToggle();
                }
            }
            if (!guest) ImGui::SameLine();
            if (ImGui::Button("Rearm")) { rearm(); record("rearm"); }
            ImGui::SameLine();
            if (ImGui::Button("Clear feed")) clearHistory();
            drillControls();
            if (session) ImGui::TextDisabled(guest ? "You can leave and come back while the range is open." : "Everyone returns to the Waiting Room. Press START for the next setup.");
        }
        ImGui::SeparatorText("Impact history");
        ImGui::Text("%u impacts   /   %u damaged   /   %u lethal",hits,damaged,lethal);
        ImGui::TextDisabled("SIM = predicted outcome on a protected vehicle.");
        if (ImGui::BeginChild("##rangeLog",{0,std::max(120.f,ImGui::GetContentRegionAvail().y)},ImGuiChildFlags_Borders))
            showLines(IM_ARRAYSIZE(history));
        ImGui::EndChild();
    }
    ImGui::End();
}

void install() {
    bool resolver = compatible() && InstallJump(0x4092dc,reinterpret_cast<void*>(&resolveThunk));
    if (resolver) damage::install();
    available = resolver &&
                InstallCallVerified(0x452717,0x452240,reinterpret_cast<void*>(&train));
    char options[512]{};
    auto n = GetEnvironmentVariableA("M1TP2_RANGE",options,sizeof options);
    load(setup);
    const bool chosen = available && n && n < sizeof options && setup.decode(options);
    auto given = [](const char* name) { return GetEnvironmentVariableA(name,nullptr,0) != 0; };
    // The campaign worker answers these menus itself.
    if (available && !campaign_worker::wanted()) walks = installWalk();
    if (walks && chosen && !given("M1TP2_LAN_HOST") && !given("M1TP2_LAN_JOIN")) enter();
    initWorker();
    LogPrintf("[RANGE] Hooks %s, menus %s, %s\n",available?"ready":"unavailable",walks?"ready":"unavailable",
              walk==Walk::In?"starting the range":"not started");
}
} // namespace m1::range
