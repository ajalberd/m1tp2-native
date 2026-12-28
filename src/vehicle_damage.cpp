#include "vehicle_damage.h"
#include "bailout.h"
#include "vehicle_trace.h"
#include "dynamic_campaign.h"
#include "campaign_worker.h"
#include "coop_field.h"
#include "crew.h"
#include "deployment.h"
#include "common.h"
#include "net_lan.h"
#include "campaign_hud.h"
#include "overlay_ui.h"
#include "radio_chatter.h"
#include "video_sdl.h"
#include "patch.h"
#include "proving_grounds.h"
#include "imgui.h"
#include <windows.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>

namespace m1::damage {
namespace {
struct Vehicle {
    uint32_t id{};
    int unit{};
    Burn burn{};
    unsigned projectile{};
    Wear wear{};
    Panels panels{};
    int strikes{};
    unsigned adjustedReload{};
    bool lost{}, abandoned{};
    bool outside{};     // two of the crew are at the track
    int track{};        // which one broke: 1 right, -1 left (the player's tank)
    int crew[4]{};      // as they left an abandoned vehicle
    unsigned leaveAt{}; // the crew gives up a vehicle that is out of action
    unsigned leftAt{};
    int blaze=-1;       // hit zone of the fire the crew fled, which goes on without them
    bool drill{};       // set on fire from the range panel, protected or not
};
struct Drill { uint32_t id; Fire kind; bool bail; };
std::vector<Drill> drills;
Vehicle fleet[512];
unsigned used;
bool ready, selected;
uint32_t ending;
Fire outcome;
float cabin;
uint32_t flashAt;
bool flashed;
// Manual bail-out confirmation & minor field track repair state (player vehicle only).
uint32_t bailConfirmUntil = 0, bailConfirmId = 0;
bool     trackRepairActive = false;
uint32_t trackRepairStart = 0;
uint32_t trackRepairDur = 0;
uint32_t trackRepairId = 0;
uint32_t trackRepairDmgBefore = 0;
int      trackRepairCrewBefore = 0;
int      trackRepairsDone = 0;
bool     trackPromptMinor = false;
// MPAT (weapon 24) proximity-fuze tracker armed when player fires in Air mode ([td + 0xF8] != 0).
struct MpatShell {
    bool     active = false;
    bool     seeded = false;
    uint32_t id = 0;
    uint32_t playerSide = 0;
    Vec3f    origin{};
    Vec3f    prev{};
};
MpatShell g_mpatShells[16]{};
constexpr float kMpatArmDistM = 30.f;
constexpr float kMpatProxRadM = 16.f; // inside MPAT's 30m (7680 unit) splash radius
static int aliveCrewCount(unsigned td) {
    int survivors = 0;
    for (int j = 0; j < 4; j++) survivors += mem<int>(td + 0x20 + 4 * j) != -1;
    return survivors;
}
// The last round that hit the player's tank or burst beside it. side: 1 from the right, -1 from the left.
static struct { uint32_t id, tick; float side; } blow;
static bool minorTrackEligible(const Vehicle* s, unsigned td) {
    if (!td || !mem<uint8_t>(td + 0x30)) return false;
    unsigned dmg = mem<unsigned>(td + 0xB4);
    if ((dmg & 1u) == 0 || (dmg & 2u) != 0) return false; // track bit set, engine healthy
    if (s && (s->lost || s->burn.active() || s->wear.heat[0] >= 3)) return false;
    if (trackRepairsDone >= 1 || mem<int>(td + 0x24) == -1) return false; // nobody left to drive
    return aliveCrewCount(td) >= 2;
}
bool valid(uint32_t p) { return p>=0x10000 && p<0x80000000; }
// The owner of a vehicle decides what happens to it. The other PCs show it.
bool ours(uint32_t id) { return !NetLanSessionActive() || id>>24==(mem<uint32_t>(addr::g_LocalMachineId)&0xff); }
uint32_t object(uint32_t id) {
    if (!id || id==UINT32_MAX) return 0;
    auto p=reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id);
    return valid(p) && mem<unsigned>(p)==id ? p : 0;
}
uint32_t data(uint32_t p) {
    if (!valid(p) || mem<int>(p+0x38)!=1) return 0;
    auto td=mem<uint32_t>(p+0x288);
    return valid(td) ? td : 0;
}
Vehicle* state(uint32_t p,bool create=true) {
    unsigned id=mem<unsigned>(p);
    int unit=mem<int>(p+0x74);
    for (unsigned i=0;i<used;i++)
        if (fleet[i].id==id && fleet[i].unit==unit) return &fleet[i];
    if (!create || used>=512) return nullptr;
    fleet[used]={id,unit};
    return &fleet[used++];
}
bool alive(unsigned td) { return td && mem<uint8_t>(td+0x30); }
// Nobody takes over from a dead driver or gunner, except the commander who fires for the player.
// A broken sight only spoils the aim.
bool outOfAction(unsigned td,bool player) {
    if (aliveCrewCount(td)<2) return true;
    bool moves=!(mem<unsigned>(td+0xb4)&3) && mem<int>(td+0x24)!=-1, ammo=false;
    for (int i=0;i<6;i++) ammo|=mem<unsigned>(td+0x34+4*i)<69 && mem<int>(td+0x4c+4*i)>0;
    return !moves && !(ammo && (mem<int>(td+0x28)!=-1 || (player && mem<int>(td+0x2c)!=-1)));
}
// Shift+F1 to F4 reaches the platoon tanks this PC runs.
bool anotherTank(unsigned self) {
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<unsigned>(addr::g_ObjectSlots+4*i),td=data(p);
        if (!alive(td) || mem<unsigned>(p)==self || !ours(mem<unsigned>(p)) ||
            (mem<unsigned>(td+0x30)&0xc000)!=0x8000) continue;
        if (mem<unsigned>(td+0xe8)-1<4) return true;
    }
    return false;
}
void lossToast(unsigned self,const char* what) {
    char text[128];
    std::snprintf(text,sizeof text,"%s%s",what,NetLanSessionActive() ? "" : anotherTank(self) ?
                  ". Shift+F1 to F4 takes another tank" : ". No tanks left in the platoon");
    OverlayShowToast(text,9000);
}
unsigned now() { return mem<unsigned>(addr::g_GameTicks); }
void share(const Vehicle& s) {
    if (!NetLanSessionActive() || !ours(s.id)) return;
    Report r{s.id,uint32_t(s.unit),0,0,0,uint32_t(s.strikes)};
    if (s.burn.active()) {
        r.kind=uint8_t(s.burn.kind); r.age=now()-s.burn.start;
        r.duration=s.burn.duration; r.zone=uint32_t(std::max(0,s.burn.zone));
    }
    r.lost=s.lost; r.abandoned=s.abandoned; r.wear=s.wear;
    if (s.abandoned) {
        r.age=now()-s.leftAt;
        for (int j=0;j<4;j++) if (s.crew[j]!=-1) r.spare|=1u<<j; // who got out
    }
    else r.spare=uint8_t((s.outside ? 16u|15u : 0u) | bailout::fallen(s.id)<<5 | (s.track>0 ? 128u : 0u)); // 5 and 6: killed at the track, 7: the right one
    std::memcpy(r.spent,s.panels.spent,sizeof r.spent);
    coop::shareDamage(r);
}
unsigned sample(Impact& d) {
    d.seed=d.seed*1664525u+1013904223u;
    return (d.seed>>8)%100;
}
bool loaded(unsigned td) {
    for (int i=0;i<6;i++) {
        unsigned ammo=mem<unsigned>(td+0x34+4*i);
        if (ammo>=69 || mem<int>(td+0x4c+4*i)<=0) continue;
        auto w=0x46ae38+112*ammo;
        if (mem<int>(w+12)>=90 || mem<int>(w+20)>=90 || mem<int>(w+24)>=50) return true;
    }
    return false;
}
int randomRoll(int n) { return reinterpret_cast<int(__cdecl*)(int)>(0x41e640)(n); }
int chemical(int n) {
    int roll=randomRoll(n);
    if (auto h=range::currentHit()) h->detail.ceRoll=roll;
    return roll;
}
int kineticRoll(int n) {
    int roll=randomRoll(n);
    if (auto h=range::currentHit()) h->detail.keRoll=roll;
    return roll;
}
int turret(int n) {
    int roll=randomRoll(n);
    if (!ending) return roll;
    if (outcome==Fire::CookOff) {
        LogPrintf("[DAMAGE] turret throw id=%u\n",mem<unsigned>(ending));
        return 0;
    }
    return n;
}
// A bailed-out vehicle is lost, without an ammunition explosion. Replay
// push 18 / mov eax,[esi+48] for every other native death.
extern "C" int __cdecl EscapedCrew(unsigned p) {
    return ending==p && outcome==Fire::Evacuate;
}
__attribute__((naked)) void wreckThunk() {
    asm volatile(
        "pushal\n\t"
        "pushl %%esi\n\t"
        "call _EscapedCrew\n\t"
        "addl $4, %%esp\n\t"
        "testl %%eax, %%eax\n\t"
        "popal\n\t"
        "jnz 1f\n\t"
        "pushl $18\n\t"
        "movl 72(%%esi), %%eax\n\t"
        "pushl $0x4093d6\n\t"
        "ret\n\t"
        "1: pushl $0x40955d\n\t"
        "ret\n\t" ::: "memory"
    );
}
void event(unsigned p,const char* name) {
    LogPrintf("[DAMAGE] tick=%u id=%u unit=%d %s\n",now(),mem<unsigned>(p),mem<int>(p+0x74),name);
    auto s=state(p,false);
    range::damageEvent(p,name,s?s->projectile:0);
}
// Use the ordinary v1.2 loss notifications, wreck, sounds and tally once.
// Zero flags disable all three damage channels on this synthetic transition.
bool lose(unsigned p,unsigned td,Fire how) {
    ending=p;
    outcome=how;
    using Apply=void(__cdecl*)(unsigned,unsigned,int,int,int,int,int,int);
    reinterpret_cast<Apply>(0x408fc0)(mem<unsigned>(p),0,22,0,256,0,0,0);
    ending=0;
    return !alive(td);
}
// The stock driver and gunner work from their seats alone, dead vehicle or not. The survivors keep
// their seats for the count after the battle, so take the gun and the controls away from them.
void still(unsigned p,unsigned td) {
    mem<int>(td)=0;               // no gunner, as the stock loss sets it when he is dead
    mem<int>(td+0x10)=0x7fffffff; // next time the driver acts
    mem<int>(p+0x70)=0;
    mem<int>(p+0x8c)=mem<int>(p+0x40);
    mem<int>(p+0x94)=mem<int>(p+0x48);
    mem<unsigned>(p+0x88)=0;
}
void abandoned(Vehicle& s,unsigned td,bool burning) {
    s.lost=s.abandoned=true;
    s.leftAt=now();
    unsigned out=0;
    for (int j=0;j<4;j++) if ((s.crew[j]=mem<int>(td+0x20+4*j))!=-1) out|=1u<<j;
    bailout::leave(s.id,s.unit,out,burning);
}
} // namespace

// The laser marks what it finds as sighted (+0x148), and the other side goes by that mark: a friendly tank ranged by
// mistake drew their artillery and helicopters.
static unsigned g_lasing = 0;
static bool friendly(unsigned a, unsigned b) {
    return data(a) && data(b) && !((mem<uint32_t>(data(a) + 0x30) ^ mem<uint32_t>(data(b) + 0x30)) & 0xc000);
}
static unsigned __cdecl lased(unsigned id) {
    const auto o = reinterpret_cast<unsigned(__cdecl*)(unsigned)>(0x42b660)(id);
    return valid(o) && valid(g_lasing) && friendly(o, g_lasing) ? 0 : o;
}
// Player LRF (Space -> 0x438799 -> 0x416100). The stock beam finds the terrain, cover and men. Vehicles
// and aircraft are then tested at their true size, along the same line and with no aim assistance.
static int32_t __cdecl Hook_PlayerLrf(unsigned player) {
    using LrfFn = int32_t(__cdecl*)(unsigned);
    const auto stock = reinterpret_cast<LrfFn>(0x416100u);
    if (!valid(player) || !g_stats.inGlide3D) return stock(player);
    // The gunner's eye is 17 cm above the stock beam. Over a crest that is the difference between the
    // turret in the crosshair and the dirt in front of it, so send the beam from the eye.
    auto& height = mem<int32_t>(player + 0x44);
    const int32_t* eye = &mem<int32_t>(addr::g_CameraPosition);
    const int32_t lift = eye[1] - height - 0x1D4;
    const bool sight = lift > 0 && lift < 256 && std::abs(eye[0] - mem<int32_t>(player + 0x40)) < 256 &&
                       std::abs(eye[2] - mem<int32_t>(player + 0x48)) < 256;
    const int32_t hull = height;
    if (sight) height += lift;
    g_lasing = player;
    const int32_t stockRange = stock(player);
    g_lasing = 0;
    height = hull;
    const unsigned td = data(player);
    if (!td || (mem<unsigned>(td + 0xB4) & 4u) != 0) return stockRange; // laser damaged

    uint8_t mat[64]{};
    reinterpret_cast<shape::BuildRotFn>(0x45918Fu)(0, mem<int32_t>(player + 0x7C), mem<int32_t>(player + 0x78), mat);
    const shape::V3 dir = shape::turned(mat, 0, 0, -0x1F4000); // the 8,000 m ray of 0x416195
    const shape::V3 from{double(mem<int32_t>(player + 0x40)), double(hull) + 0x1D4 + (sight ? lift : 0),
                         double(mem<int32_t>(player + 0x48))};

    // Anything the stock beam met first (a crest, a building, a nearer vehicle) hides what is behind it.
    double best = stockRange > 0 ? double(stockRange) : 0x1F4000;
    const unsigned hit = shape::trace(from, dir, best, [&](unsigned t) { return t != player; });
    if (!hit) return stockRange;
    const auto range = int32_t(std::lround(best));
    mem<int32_t>(td + 0x70) = range;
    if (!friendly(hit, player)) mem<uint32_t>(hit + 0x148) = now(); // lased, as 0x416211 marks it
    LogPrintf("[LRF] id=%u unit=%d %d m, stock beam %d m\n", mem<unsigned>(hit), mem<int>(hit + 0x74), range / 256, stockRange / 256);
    return range;
}

void install() {
    auto hook=[](unsigned site,auto fn) {
        return InstallCallVerified(site,0x41e640,reinterpret_cast<void*>(fn));
    };
    ready=!std::memcmp(reinterpret_cast<void*>(0x4093d1),"\x6a\x12\x8b\x46\x48",5) &&
          !std::memcmp(reinterpret_cast<void*>(0x409330),"\x8b\x44\x24\x10\xb9\xff\xff\xff\xff",9) &&
          hook(0x4091eb,chemical) && hook(0x409212,chemical) && hook(0x4092c2,kineticRoll) &&
          hook(0x409316,killRoll) && hook(0x40953b,crewRoll) && hook(0x40942c,turret) &&
          InstallJump(0x4093d1,reinterpret_cast<void*>(&wreckThunk));
    bool lrfOk = InstallCallVerified(0x438799u, 0x416100u, reinterpret_cast<void*>(&Hook_PlayerLrf));
    if (!InstallCallVerified(0x4161ffu, 0x42b660u, reinterpret_cast<void*>(&lased))) LogPrintf("[DAMAGE] Laser marks SKIP\n");
    LogPrintf("[DAMAGE] Hooks %s (air-lrf=%s)\n", ready ? "ready" : "unavailable", lrfOk ? "OK" : "SKIP");
}
bool enabled() { return selected && g_stats.inGlide3D; }
int terminal(unsigned p) {
    if (!ending || p!=ending) return 0;
    return outcome==Fire::Evacuate ? 3 : 2;
}
int resolve(range::Hit& h,int stock) {
    auto& d=h.detail;
    if (!d.direct || d.keRoll<0 || d.ceRoll<0 || unsigned(h.zone)>6 || !enabled()) return stock;
    unsigned p=h.vehicle,td=data(p),unit=mem<unsigned>(p+0x74);
    if (!td || unit>=94 || unit==88 || (unit>=24 && unit<=26) || mem<unsigned>(td+0x84)>=30) return stock;
    auto w=reinterpret_cast<const int*>(0x46ae38+112*h.weapon);
    if (w[3]<=0 && w[5]<=0) return stock;
    auto z=reinterpret_cast<const int*>(0x4696cc+200*mem<unsigned>(td+0x84)+28*h.zone);
    auto s=state(p,!h.protectedHit);
    if (!s && !h.protectedHit) return stock;
    d.section=panel(h.zone,mem<unsigned>(p+(h.zone>=3?0x78:0x4c)),d.dx,d.dz);
    int spent=s ? s->panels.spent[h.zone][d.section] : 0;
    d.effect=effect(h.weapon,mem<int>(0x4696cc+200*mem<unsigned>(td+0x84)),z[0]);
    int keBlock=rejection(z[3],spent),ceBlock=rejection(z[w[12]?5:4],spent);
    float power=kinetic(w[3],w[4],w[1],w[2],d.travel);
    bool rejectKE=d.keRoll<keBlock, rejectCE=d.ceRoll<ceBlock;
    float ke=rejectKE ? 0.f : power*100/(z[0]+1);
    float ce=rejectCE ? 0.f : w[5]*100.f/(z[1]+1);
    int fall=w[7]>0 ? int(std::min<int64_t>(90,90LL*d.offset/w[7])) : 90;
    int blast=(100-fall)*w[6]/(z[2]+1);
    float scale=1.f;
    // A relayed round may be gone already. Its offset was turned toward the gun before it was sent.
    auto shot=d.relayed ? 0 : object(h.projectile);
    if ((shot || d.relayed) && h.zone!=6) {
        int x=shot ? mem<int>(shot+0x58) : d.dx,zv=shot ? mem<int>(shot+0x60) : d.dz;
        if (x || zv) {
            // Native bearing convention, from the struck vehicle toward the incoming round.
            auto bearing=reinterpret_cast<unsigned(__cdecl*)(int,int,int,int,int,int)>(0x406330);
            scale=aspect(bearing(0,0,0,x,0,zv)-mem<unsigned>(p+(h.zone<3?0x4c:0x78)),h.zone);
        }
    }
    int score=int(std::max(ke,ce)*scale+.5f);
    bool tile=(power>=90 && rejectKE) || (w[5]>=90 && rejectCE);
    d.spent=spent;
    d.rejected=tile;
    d.wear=s ? s->wear.heat[compartment(h.zone)] : 0;
    if (tile) {
        if (!h.protectedHit) s->panels.stop(h.zone,d.section);
        LogPrintf("[DAMAGE] ERA id=%u zone=%d panel=%d spent_before=%d protected=%d\n",mem<unsigned>(p),h.zone,d.section,spent,h.protectedHit);
    }
    if (!score || blast>=score) return blast; // angle corrections cannot reduce blast
    d.enhanced=true;
    for (int slot=0;slot<4;slot++)
        if (mem<int>(td+0x20+slot*4)!=-1) d.crewBefore|=1u<<slot;
    // Stock target response delay indexes four skill levels at TD+1c.
    d.response={std::clamp(mem<int>(td+0x1c),0,3),d.wear,s?s->strikes:0,
                mem<unsigned>(td+0xb4)|unsigned(z[6]),d.crewBefore,loaded(td)};
    d.score=score;
    d.kill=mem<int>(0x479a08+128*unit+108);
    d.crew=mem<int>(0x479a08+128*unit+112);
    int result=std::max(blast,band(score,sample(d)));
    d.penetrated=result>100;
    d.detonates=volatileLoad(mem<int>(0x479a08+128*unit+116),mem<int>(0x4696cc+200*mem<unsigned>(td+0x84)),w[5]);
    if (range::active())
        LogPrintf("[DAMAGE] id=%u stock=%d score=%d effective=%d aspect=%.3f zone=%d spent=%d protected=%d\n",
                  mem<unsigned>(p),stock,score,result,scale,h.zone,spent,h.protectedHit);
    return result;
}

int killRoll(int n) {
    int roll=randomRoll(n);
    auto h=range::currentHit();
    if (!h || !h->detail.enhanced || !h->detail.penetrated) return roll;
    auto& d=h->detail;
    if (d.detonates) {
        d.fire=Fire::None;
        return -1;
    }
    bool fatal=roll<postPenetration(lethalChance(d.kill,d.score),d.effect);
    auto p=h->vehicle;
    int unit=mem<int>(p+0x74);
    int fireRoll=int(sample(d));
    if (!fatal) fireRoll=std::max(0,fireRoll-3*d.wear);
    d.fire=ignition(fatal,h->zone,d.response.armed,unit>=27 && unit<=30,fireRoll,d.effect);
    d.responseRoll=int(sample(d));
    return fatal && d.fire==Fire::None ? -1 : n;
}
int crewRoll(int n) {
    int roll=randomRoll(n);
    auto h=range::currentHit();
    if (!h || !h->detail.enhanced || !h->detail.penetrated) return roll;
    auto& d=h->detail;
    int slot=d.slot++;
    if (slot>=4) return roll;
    bool casualty=roll<crewRisk(d.crew,h->zone,slot,d.effect);
    if (casualty) d.casualties|=d.crewBefore & (1u<<slot);
    return casualty ? -1 : n;
}
void complete(range::Hit& h,bool dead) {
    auto& d=h.detail;
    if (!enabled()) return;
    if (d.penetrated && !dead) {
        d.response.crew=d.crewBefore & ~d.casualties;
        if (auto team=crew::skills(mem<unsigned>(h.vehicle))) {
            auto response=*team;
            if (!(d.response.crew&8)) { response.commander=-1; response.morale=0; }
            if (!(d.response.crew&1)) response.loader=-1;
            d.response.experience=response.firefighting();
            // Composure helps crews contain a serious fire or stay with a controllable one.
            if (d.fire==Fire::BurnOut) d.responseRoll=std::max(0,d.responseRoll-response.morale);
            if (d.fire==Fire::Contained) d.responseRoll+=response.morale;
        }
        d.fire=respond(d.fire,d.response,d.responseRoll);
    }
    if (h.protectedHit) return;
    auto s=state(h.vehicle,false);
    if (!s) return;
    if (d.penetrated) ++s->strikes;
    if (dead) {
        d.casualties=d.crewBefore;
        s->lost=true;
        s->burn={};
    } else if (d.fire!=Fire::None) {
        if (d.fire>s->burn.kind) s->projectile=h.projectile;
        LogPrintf("[DAMAGE] id=%u skill=%d survivors=%d stress=%d outcome=%d\n",s->id,
                  d.response.experience,crewCount(d.response.crew),d.response.strain(),int(d.fire));
        s->burn.ignite(d.fire,now(),h.zone,d.seed>>8);
        s->wear.damage(h.zone,true);
        event(h.vehicle,"fire");
    } else if (d.penetrated) s->wear.damage(h.zone,false);
    const bool player=s->id==mem<unsigned>(addr::g_PlayerVehicleId);
    if (auto td=data(h.vehicle); !dead && !s->leaveAt && td && outOfAction(td,player)) {
        if (player) {
            OverlayShowToast(aliveCrewCount(td) ? "Your tank is out of action. Ctrl+B to bail out" :
                                                  "Your crew is lost. Ctrl+B to abandon the tank",4500);
        } else if (!s->burn.active()) s->projectile=h.projectile;
        s->leaveAt=now()+400+(d.seed>>8)%501;
        event(h.vehicle,"out of action");
    }
    if (d.relayed) LogPrintf("[DAMAGE] Hit from another PC: id=%08X weapon=%d travel=%dm zone=%d score=%d %s\n",s->id,h.weapon,
                             d.travel/256,h.zone,d.score,dead ? "destroyed" : d.penetrated ? "penetrated" : d.rejected ? "stopped by ERA" : "held");
    if (dead || d.penetrated || d.rejected) share(*s);
}

// Battles run with Game\ as the working directory and the campaign screens
// from the game folder. Always use the game folder.
std::string gameFile(const char* name) {
    char path[MAX_PATH]{};
    DWORD len=GetModuleFileNameA(nullptr,path,MAX_PATH);
    while (len && path[len-1]!='\\' && path[len-1]!='/') --len;
    return std::string(path,len)+name;
}

namespace {
unsigned platoon[4];   // by real tank slot; 0 for a tank that stayed behind
CampaignSnapshot before;
bool linked, havePrior;
unsigned known; // co-op: tanks whose earlier wear has arrived
Repairs prior;
const std::string save=gameFile("m1tp2_repairs.bin"), temp=gameFile("m1tp2_repairs.tmp");
bool load(Repairs& r,uint32_t campaign) {
    r={};
    RepairStore all;
    all.read(save.c_str());
    const auto* own=all.find(campaign);
    if (own) r=*own;
    return own;
}
// The records of other campaigns stay in the file.
bool store(const Repairs& r) {
    RepairStore all;
    all.read(save.c_str());
    all.put(r);
    auto f=std::fopen(temp.c_str(),"wb");
    bool ok=f && all.write(f);
    if (f && std::fclose(f)) ok=false;
    if (ok && MoveFileExA(temp.c_str(),save.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileA(temp.c_str());
    return false;
}
void linkPlatoon() {
    unsigned self=mem<unsigned>(addr::g_PlayerVehicleId);
    if (!self || !before.valid) return;
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<unsigned>(addr::g_ObjectSlots+4*i);
        if (!valid(p) || mem<int>(p+0x38)!=8) continue;
        auto group=mem<unsigned>(p+0x288);
        if (!valid(group)) continue;
        auto ids=reinterpret_cast<const unsigned*>(group+0x7c);
        if (std::find(ids,ids+4,self)==ids+4) continue;
        // Spawn order differs from tank order when part of the platoon stays behind.
        std::fill_n(platoon,4,0u);
        bool partial=deploy::deployed()!=15;
        for (int j=0;j<4;j++) {
            int slot=partial ? deploy::slotOf(j) : j;
            if (slot>=0) platoon[slot]=ids[j];
        }
        linked=true;
        Repairs r;
        if (!load(r,before.repairKey) || !r.matches(before.repairKey,before.wins,before.losses,before.elapsedHours)) {
            char cwd[MAX_PATH]{};
            GetCurrentDirectoryA(MAX_PATH,cwd);
            LogPrintf("[DAMAGE] No repair record for this battle (file %d/%d/%dh, campaign %d/%d/%dh, key %s, cwd %s)\n",
                      r.wins,r.losses,r.hours,before.wins,before.losses,before.elapsedHours,
                      r.campaign==before.repairKey?"match":"differs",cwd);
            return;
        }
        // Advance repairs for any campaign hours elapsed since the last battle
        // before ranking hulls, so freshly repaired tanks do not trigger swaps.
        dynamic::spending::advanceTo(r,before.elapsedHours);
        dynamic::applyMissionRepairs(r);
        // The player's crew, then the others going out, take the best tanks.
        // Wear and repair time follow the tank to its new crew. In co-op everyone keeps the
        // tank picked in the lobby.
        int worn[4],hull[4]={0,1,2,3};
        const unsigned missing=missingTanks(r);
        for (int s=0;s<4;s++) worn[s]=missing&(1u<<s) ? noTank : hullDamage(r.tank[s]);
        if (!NetLanSessionActive() && deploy::assignHulls(worn,deploy::deployed(),hull)) {
            Repairs old=r;
            for (int c=0;c<4;c++) {
                r.tank[c]=old.tank[hull[c]];
                r.rest[c]=old.rest[hull[c]];
                r.wait[c]=old.wait[hull[c]];
                if (hull[c]!=c) LogPrintf("[DAMAGE] Crew %d takes tank %d (wear %d)\n",c+1,hull[c]+1,worn[hull[c]]);
            }
            if (hull[0]!=0) OverlayShowToast(missing&1 ? "Your crew takes over another tank. Your new one is still on its way." :
                                             "Your crew takes a ready tank. Your damaged tank stays with the repair crews.",5000);
        }
        deploy::hullsAssigned(hull);
        prior=r;
        havePrior=true;
        int pending=0;
        for (int j=0;j<4;j++) {
            auto v=object(platoon[j]);
            if (!data(v) || mem<int>(v+0x74)!=0) continue;
            if (r.tank[j].pending()) {
                if (auto s=state(v)) { s->wear=r.tank[j]; ++pending; }
            }
        }
        if (pending) {
            char text[100];
            std::snprintf(text,sizeof text,"Fire suppression repairs pending on %d platoon vehicle(s)",pending);
            OverlayShowToast(text,5000);
            LogPrintf("[DAMAGE] %s\n",text);
        }
        return;
    }
}
void flame(const Vehicle& s,unsigned p,float heat) {
    const int zone=s.lost ? s.blaze : s.burn.zone;
    float height=zone>=3 ? 2.12f : 1.52f;
    float yaw=mem<unsigned>(p+0x4c)*(6.2831853f/4294967296.f);
    float aft=zone==2 ? 2.3f : .5f;
    flames[flameCount++]={mem<int>(p+0x40)/256.f+aft*std::sin(yaw),
        mem<int>(p+0x44)/256.f+height,mem<int>(p+0x48)/256.f+aft*std::cos(yaw),
        heat,(now()%100000)*.01f+float(s.id%17)};
}
// Co-op: a tank gets a new id when its player takes it over, and again if the AI takes it back.
// Its record moves along. On a wingman's PC this is also where the wear from the last battle arrives.
void followPlatoon() {
    static unsigned next;
    if (int(next-now())>0 && next-now()<25) return;
    next=now()+25;
    int n=std::clamp(mem<int>(addr::g_ObjectCount),0,512);
    for (int i=0;i<n;i++) {
        auto p=mem<unsigned>(addr::g_ObjectSlots+4*i),td=data(p);
        if (!td || mem<int>(p+0x74)!=0 || (mem<unsigned>(td+0x30)&0xc000)!=0x8000 || !mem<uint8_t>(td+0x30)) continue;
        unsigned slot=mem<unsigned>(td+0xe8)-1,id=mem<unsigned>(p);
        if (slot>=4) continue;
        if (auto old=std::exchange(platoon[slot],id); old && old!=id) {
            Vehicle *a=nullptr,*b=nullptr;
            for (unsigned j=0;j<used;j++) { if (fleet[j].id==old) a=&fleet[j]; if (fleet[j].id==id) b=&fleet[j]; }
            if (a && !b) a->id=id;
            else if (a) *a=Vehicle{}; // the new owner has reported already
            LogPrintf("[DAMAGE] Tank %u is now %08X, was %08X\n",slot+1,id,old);
        }
        const auto* sent=coop::platoon();
        if (NetLanIsHost() || !sent || (known&(1u<<slot))) continue;
        known|=1u<<slot;
        if (!sent->wear[slot].pending()) continue;
        if (auto s=state(p)) {
            for (int c=0;c<3;c++) s->wear.heat[c]=std::max(s->wear.heat[c],sent->wear[slot].heat[c]);
            LogPrintf("[DAMAGE] Tank %u starts with wear %d\n",slot+1,hullDamage(s->wear));
        }
    }
}
// The fire the crew ran from burns on for a minute and a half and dies down.
void smoulder(const Vehicle& s,unsigned p) {
    constexpr unsigned burns=9000;
    const unsigned age=now()-s.leftAt;
    if (p && s.blaze>=0 && age<burns && flameCount<IM_ARRAYSIZE(flames)) flame(s,p,.95f*std::min(1.f,2.f*(1.f-float(age)/burns)));
}
// Another PC's vehicle. Show its fire until the owner reports how it ended.
void watch(Vehicle& s) {
    unsigned p=object(s.id),td=data(p);
    if (!td || !s.burn.active()) return;
    if (!mem<uint8_t>(td+0x30)) { s.lost=true; s.burn={}; return; }
    if (int(now()-s.burn.start-s.burn.duration)>300) { s.burn={}; return; }
    flame(s,p,s.burn.intensity(now()));
}
void advance(Vehicle& s,unsigned p,unsigned td) {
    auto& b=s.burn;
    bool own=s.id==mem<unsigned>(addr::g_PlayerVehicleId);
    if (!s.drill && range::protectedVehicle(s.id)) { b={}; event(p,"protection restored"); return; }
    if (!b.due(now())) {
        float heat=b.intensity(now());
        // FireWeapon sets +144 for the main gun. Never extend the same
        // deadline twice, or stretch a burst, a coax shot or an idle gun.
        auto& reload=mem<unsigned>(p+0x144);
        int left=int(reload-now());
        if (reload!=s.adjustedReload && left>=100 && left<=3000) {
            reload+=unsigned(left*.55f*heat);
            s.adjustedReload=reload;
        }
        if (own) cabin=heat;
        flame(s,p,heat);
        return;
    }
    auto kind=b.kind;
    const int zone=b.zone;
    b={};
    s.drill=false;
    int survivors=0;
    for (int j=0;j<4;j++) survivors+=mem<int>(td+0x20+4*j)!=-1;
    if (kind==Fire::Contained && survivors) {
        crew::fireOut(s.id);
        event(p,"extinguished");
        share(s);
        if (own) OverlayShowToast("Fire out");
        return;
    }
    if (kind==Fire::Contained || (kind==Fire::Evacuate && !survivors) ||
        (kind==Fire::CookOff && !loaded(td))) kind=Fire::BurnOut;
    unsigned priorDamage=mem<unsigned>(td+0xb4);
    if (!lose(p,td,kind)) { event(p,"loss failed"); return; }
    s.lost=true;
    if (kind==Fire::Evacuate) { s.blaze=zone; abandoned(s,td,true); }
    share(s);
    RadioOnDelayedLoss(s.id,priorDamage,s.projectile);
    const char* name=s.abandoned ? "abandoned" : kind==Fire::CookOff ? "cookoff" : "burnout";
    event(p,name);
    int remaining=0;
    for (int j=0;j<4;j++) remaining+=mem<int>(td+0x20+4*j)!=-1;
    LogPrintf("[DAMAGE] id=%u survivors before=%d after=%d\n",s.id,survivors,remaining);
    if (own) {
        flashed=!s.abandoned;
        flashAt=now();
        lossToast(s.id,s.abandoned?"Your crew bailed out of the fire":kind==Fire::CookOff?"Ammunition cook-off":"Your tank burned out");
    }
}
void getOut(Vehicle& s,unsigned p,unsigned td) {
    const bool burning=s.burn.active();
    const int zone=s.burn.zone;
    s.burn={};
    unsigned priorDamage=mem<unsigned>(td+0xb4);
    int survivors=aliveCrewCount(td);
    if (!lose(p,td,Fire::Evacuate)) { event(p,"loss failed"); return; }
    if (burning) s.blaze=zone;
    abandoned(s,td,burning);
    share(s);
    RadioOnDelayedLoss(s.id,priorDamage,s.projectile);
    event(p,"abandoned");
    LogPrintf("[DAMAGE] id=%u crew out, survivors before=%d after=%d\n",s.id,survivors,aliveCrewCount(td));
}
// The AI crew leaves a vehicle that is out of action. Player tanks wait for Ctrl+B.
void giveUp(Vehicle& s,unsigned p,unsigned td) {
    if (int(now()-s.leaveAt)<0 || s.id==mem<unsigned>(addr::g_PlayerVehicleId)) return;
    s.leaveAt=0;
    if (range::protectedVehicle(s.id) || !outOfAction(td,false)) return;
    getOut(s,p,td);
}
void runDrills() {
    for (const auto& d : std::exchange(drills,{})) {
        unsigned p=object(d.id),td=data(p);
        auto s=alive(td) && canDrill(d.id) ? state(p) : nullptr;
        if (!s || s->lost) continue;
        if (d.bail) { getOut(*s,p,td); continue; }
        s->drill=true;
        s->burn.ignite(d.kind,now(),4,unsigned(randomRoll(501)));
        event(p,"fire");
        share(*s);
    }
}
} // namespace

bool canDrill(uint32_t id) { return enabled() && range::active() && ours(id); }
bool oneTrack(uint32_t p) {
    const auto td=enabled() ? data(p) : 0;
    if (!alive(td) || (mem<unsigned>(td+0xb4)&3)!=1 || mem<int>(td+0x24)==-1) return false;
    const auto id=mem<unsigned>(p);
    return !(trackRepairActive && trackRepairId==id) && bailout::targets(id).empty();
}
void throwTrack(uint32_t id) {
    const auto p=canDrill(id) ? object(id) : 0;
    const auto td=data(p);
    if (!alive(td)) return;
    mem<unsigned>(td+0xb4)|=1u;
    trackRepairsDone=0;
    event(p,"track thrown");
}
void drill(uint32_t id,Fire kind,bool bail) { if (canDrill(id)) drills.push_back({id,kind,bail}); }

void start() {
    selected=ready && g_cfg.enhancedDamage;
    known=0;
    std::fill_n(platoon,4,0u);
    used=flameCount=ending=0;
    linked=flashed=havePrior=false;
    drills.clear();
    cabin=0;
    bailConfirmUntil=bailConfirmId=0;
    trackRepairActive=false;
    trackRepairStart=trackRepairDur=trackRepairId=trackRepairDmgBefore=0;
    trackRepairCrewBefore=trackRepairsDone=0;
    trackPromptMinor=false;
    std::memset(g_mpatShells, 0, sizeof g_mpatShells);
    before={};
    if (selected && CampaignIsActive()) CampaignGetSnapshot(before);
    LogPrintf("[DAMAGE] Enhanced damage %s\n",selected?"on":"off");
}
float fireIntensity(const void* vehicle) {
    if (!vehicle || !flameCount || !enabled()) return 0;
    auto p=reinterpret_cast<unsigned>(vehicle);
    if (!data(p)) return 0;
    auto s=state(p,false);
    return s && !s->lost && (s->drill || !range::protectedVehicle(s->id)) ? s->burn.intensity(now()) : 0;
}
void testFire(unsigned p,Fire kind) {
    if (!((range::automated() && range::active()) || campaign_worker::active()) || !enabled() || !data(p) ||
        range::protectedVehicle(mem<unsigned>(p))) return;
    if (auto s=state(p)) {
        s->burn.ignite(kind,now(),4,0);
        event(p,"test fire");
        share(*s);
    }
}
void testWear(unsigned p,int zone) {
    if (!enabled() || !data(p)) return;
    if (auto s=state(p)) {
        s->wear.damage(zone,true);
        event(p,"test wear");
        share(*s);
    }
}
void testKill(unsigned p) {
    if (!campaign_worker::active() || !data(p)) return;
    lose(p,data(p),Fire::BurnOut);
}
static void callBack(unsigned id); // the men at the track
// The stock game leaves the player at his station in a dead tank, where no key does anything. Take him outside
// once, like the crew that got out. The map (view 2) and the views he picks afterwards stay as they are.
static void leaveWreck() {
    static unsigned wreck=0,since=0;
    static bool done=false;
    const unsigned self=mem<unsigned>(addr::g_PlayerVehicleId),td=data(object(self)),t=now();
    if (!td || alive(td)) { wreck=since=0; return; }
    if (wreck!=self || t<since) { wreck=self; since=t; done=false; }
    if (done || t-since<150) return;
    done=true;
    const int view=mem<int>(addr::g_CurrentView);
    if (view==2 || view>=8) return;
    reinterpret_cast<void(__cdecl*)(int)>(0x437F30)(8);
    LogPrintf("[DAMAGE] Player leaves the wreck %u, view %d\n",self,view);
}
void requestBailOut() {
    unsigned self = mem<unsigned>(addr::g_PlayerVehicleId);
    if (!enabled() || !mem<int>(0x4810c0) || mem<int>(0x4810f8) || mem<int>(addr::g_GamePaused)) {
        LogPrintf("[DAMAGE] Ctrl+B ignored: damage=%d planner=%d paused=%d\n", enabled() ? 1 : 0,
                  mem<int>(0x4810f8), mem<int>(addr::g_GamePaused));
        return;
    }
    unsigned p = object(self), td = data(p);
    LogPrintf("[DAMAGE] Ctrl+B tick=%u id=%u alive=%d crew=%d confirm=%d\n", now(), self,
              td ? mem<uint8_t>(td + 0x30) : -1, td ? aliveCrewCount(td) : -1,
              bailConfirmUntil && bailConfirmId == self && now() <= bailConfirmUntil ? 1 : 0);
    if (!alive(td)) { lossToast(self, "This tank is already lost"); return; }
    if (range::protectedVehicle(self)) { OverlayShowToast("Vehicle protected in proving grounds", 2200); return; }
    const int survivors = aliveCrewCount(td); // none left still abandons the wreck, so the player gets the next tank
    uint32_t t = now();
    if (bailConfirmUntil == 0 || bailConfirmId != self || t > bailConfirmUntil) {
        bailConfirmId = self; // the second press counts for the same tank only
        bailConfirmUntil = t + 400; // 4 second confirm window
        OverlayShowToast("Press Ctrl+B again to order crew to bail out", 4000);
        return;
    }
    bailConfirmUntil = 0;
    if (std::exchange(trackRepairActive, false)) callBack(trackRepairId);
    auto s = state(p, true);
    const bool burning = s && s->burn.active();
    const int zone = burning ? s->burn.zone : -1;
    if (s) s->burn = {};
    unsigned priorDamage = mem<unsigned>(td + 0xB4);
    if (!lose(p, td, Fire::Evacuate)) { event(p, "bail failed"); return; }
    if (s) { s->blaze = zone; abandoned(*s, td, burning); share(*s); }
    RadioOnDelayedLoss(self, priorDamage, s ? s->projectile : 0);
    event(p, "manual bailout");
    LogPrintf("[DAMAGE] id=%u manual bailout survivors before=%d after=%d\n", self, survivors, aliveCrewCount(td));
    lossToast(self, survivors ? "Crew bailed out" : "Tank abandoned");
}

// The game only knows that a track is gone. It is the one on the side the round came from.
static const char* noteTrack(unsigned p) {
    auto s = state(p, true);
    if (!s) return "";
    if (!s->track) {
        const bool known = blow.id == s->id && now() - blow.tick < 30 && blow.side != 0;
        s->track = (known ? blow.side > 0 : randomRoll(2) == 0) ? 1 : -1;
        LogPrintf("[DAMAGE] tick=%u id=%u %s track is broken%s\n", now(), s->id, s->track > 0 ? "right" : "left", known ? "" : ", by chance");
    }
    return s->track > 0 ? "right" : "left";
}
static void sendOut(unsigned p, unsigned td) {
    unsigned men = 0;
    for (int j = 0; j < 4; ++j) if (mem<int>(td + 0x20 + 4 * j) != -1) men |= 1u << j;
    noteTrack(p);
    auto s = state(p, true);
    if (s) { s->outside = true; share(*s); }
    bailout::repair(mem<unsigned>(p), mem<int>(p + 0x74), men, s ? s->track : 0);
}
static void callBack(unsigned id) {
    for (unsigned i = 0; i < used; ++i) if (fleet[i].id == id && fleet[i].outside) { fleet[i].outside = false; share(fleet[i]); }
    bailout::goHome(id);
}

void requestTrackRepair() {
    if (!enabled() || !mem<int>(0x4810c0) || mem<int>(0x4810f8) || mem<int>(addr::g_GamePaused)) return;
    unsigned self = mem<unsigned>(addr::g_PlayerVehicleId);
    unsigned p = object(self), td = data(p);
    if (!td || !mem<uint8_t>(td + 0x30)) return;
    if (trackRepairActive) {
        trackRepairActive = false;
        callBack(trackRepairId);
        OverlayShowToast("Track repair cancelled - crew climbing back in", 2600);
        event(p, "track repair cancelled");
        return;
    }
    auto s = state(p, false);
    unsigned dmg = mem<unsigned>(td + 0xB4);
    if ((dmg & 1u) == 0) {
        OverlayShowToast("Track is intact", 2000);
        return;
    }
    if ((dmg & 2u) != 0) {
        OverlayShowToast("Engine/drivetrain hit - requires recovery vehicle", 3000);
        return;
    }
    if (s && s->burn.active()) {
        OverlayShowToast("Cannot repair track while on fire! (Ctrl+B to bail)", 3000);
        return;
    }
    if (trackRepairsDone >= 1 || (s && s->wear.heat[0] >= 3)) {
        OverlayShowToast("Track damage too severe for field repair", 3000);
        return;
    }
    int survivors = aliveCrewCount(td);
    if (mem<int>(td + 0x24) == -1) {
        OverlayShowToast("The driver is dead. The tank cannot move", 3000);
        return;
    }
    if (survivors < 2) {
        OverlayShowToast("Need at least 2 crew to repair track", 2600);
        return;
    }
    auto team = crew::skills(self);
    int exp = team ? std::max(0, team->driver) : 1;
    trackRepairDur = trackRepairTicks(survivors, exp);
    trackRepairStart = now();
    trackRepairId = self;
    trackRepairDmgBefore = dmg;
    trackRepairCrewBefore = survivors;
    trackRepairActive = true;
    char msg[128];
    std::snprintf(msg, sizeof msg, "%s to repair the %s track (%us) - Ctrl+R cancels",
                  mem<int>(p + 0x70) ? "Two men get out when the tank stops," : "Crew dismounting", noteTrack(p), trackRepairDur / 100u);
    OverlayShowToast(msg, 3600);
    event(p, "track repair start");
    sendOut(p, td);
}

void repairCrewKilled(uint32_t dead) {
    const unsigned self=mem<unsigned>(addr::g_PlayerVehicleId),p=object(self),td=data(p);
    if (!dead || !alive(td)) return;
    static constexpr const char* names[]={"loader","driver","gunner","commander"};
    std::string who;
    int n=0;
    for (int j=0;j<4;j++) if (dead>>j&1) {
        mem<int>(td+0x20+4*j)=-1;
        who+=(n++ ? " and " : "")+std::string(names[j]);
    }
    mem<int>(p+0x14c)=0; // the other PCs hear of it now
    trackRepairActive=false;
    callBack(self);
    auto s=state(p);
    if (s) share(*s);
    event(p,"repair crew hit");
    char text[160];
    std::snprintf(text,sizeof text,"Your %s %s killed at the track",who.c_str(),n>1 ? "were" : "was");
    if (s && !s->lost && !s->leaveAt && outOfAction(td,true)) {
        std::snprintf(text+std::strlen(text),sizeof text-std::strlen(text),". Ctrl+B to bail out");
        s->leaveAt=now()+400+unsigned(randomRoll(501));
        event(p,"out of action");
    }
    OverlayShowToast(text,6000);
}
void repairUnderFire(int weapon,float x,float y,float z,float fromX,float fromZ,uint32_t struck) {
    if (!enabled()) return;
    const unsigned self=mem<unsigned>(addr::g_PlayerVehicleId),p=object(self),td=data(p);
    if (!alive(td) || !ours(self)) return;
    const float gapX=x-mem<int>(p+0x40)/256.f,gapZ=z-mem<int>(p+0x48)/256.f;
    if (struck==self || (!struck && std::hypot(gapX,gapZ)<30)) {
        const auto right=crewman::hullFrame(p).right;
        const float wayX=struck ? fromX : gapX,wayZ=struck ? fromZ : gapZ,reach=std::hypot(wayX,wayZ);
        float side=reach>.01f ? (wayX*right.x+wayZ*right.z)/reach : 0.f;
        if (std::abs(side)<.26f) side=gapX*right.x+gapZ*right.z; // from ahead or behind: the half it landed on
        blow={self,now(),side};
    }
    if (bailout::repairs.empty() || range::protectedVehicle(self)) return;
    repairCrewKilled(bailout::hit(self,{x,y,z},{fromX,0,fromZ},weapon,struck==self,[] { return randomRoll(1000)/1000.f; }));
}

static void tickMpatProximity() {
    bool any = false;
    for (const auto& ms : g_mpatShells) any |= ms.active;
    if (!any) return;
    int objCount = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    using DetonateFn = void(__cdecl*)(unsigned shellObj, int32_t targetId);
    for (auto& ms : g_mpatShells) {
        if (!ms.active) continue;
        unsigned sh = object(ms.id);
        if (!sh || mem<int>(sh + 0x38) != 5 || mem<int>(sh + 0x74) != 24) {
            ms.active = false;
            continue;
        }
        Vec3f cur{mem<int>(sh + 0x40) / 256.f, mem<int>(sh + 0x44) / 256.f, mem<int>(sh + 0x48) / 256.f};
        if (!ms.seeded) {
            ms.origin = ms.prev = cur;
            ms.seeded = true;
            continue;
        }
        bool detonated = false;
        for (int i = 0; i < objCount; ++i) {
            unsigned tgt = mem<unsigned>(addr::g_ObjectSlots + 4 * i);
            if (!valid(tgt)) continue;
            int ttype = mem<int>(tgt + 0x38);
            if (ttype != 9 && ttype != 14) continue; // helicopters & fixed-wing aircraft only
            unsigned ttd = mem<uint32_t>(tgt + 0x288); // data() is for ground vehicles
            if (!valid(ttd) || !mem<uint8_t>(ttd + 0x30)) continue;
            if ((mem<unsigned>(ttd + 0x30) & 0xC000u) == ms.playerSide) continue;
            Vec3f tp{mem<int>(tgt + 0x40) / 256.f, mem<int>(tgt + 0x44) / 256.f, mem<int>(tgt + 0x48) / 256.f};
            Vec3f cpa{};
            if (!proximityCpa(ms.origin, ms.prev, cur, tp, kMpatArmDistM, kMpatProxRadM, cpa)) continue;
            if (cpa.x == cur.x && cpa.y == cur.y && cpa.z == cur.z) continue; // still closing in
            float dist = std::sqrt((cpa.x - tp.x) * (cpa.x - tp.x) + (cpa.y - tp.y) * (cpa.y - tp.y) +
                                   (cpa.z - tp.z) * (cpa.z - tp.z));
            mem<int>(sh + 0x40) = int(std::lround(cpa.x * 256.f));
            mem<int>(sh + 0x44) = int(std::lround(cpa.y * 256.f));
            mem<int>(sh + 0x48) = int(std::lround(cpa.z * 256.f));
            unsigned tid = mem<unsigned>(tgt);
            ms.active = false;
            LogPrintf("[MPAT] Proximity airburst shell=%u target=%u (type=%d) dist=%.1fm\n",
                      ms.id, tid, ttype, dist);
            // Close by, the burst does what a hit does. Farther out the stock splash is left, which rarely harms anything.
            const bool struck = randomRoll(100) < mpatLethality(dist);
            reinterpret_cast<DetonateFn>(0x409760u)(sh, struck ? int32_t(tid) : 0);
            mem<uint32_t>(sh + 0x38) = 0; // same cleanup as native 0x407065
            OverlayShowToast("MPAT airburst!", 1800);
            detonated = true;
            break;
        }
        if (!detonated) ms.prev = cur;
    }
}

void noteMpatShell(unsigned shellId, unsigned shooterId) {
    if (!shellId || !shooterId || !g_stats.inGlide3D) return;
    unsigned self = mem<unsigned>(addr::g_PlayerVehicleId);
    if (shooterId != self) return;
    unsigned p = object(self), td = data(p);
    if (!td || mem<int>(td + 0xF8) == 0) return; // Ground mode: keep stock impact fuze
    uint32_t side = mem<unsigned>(td + 0x30) & 0xC000u;
    for (auto& ms : g_mpatShells) {
        if (!ms.active) {
            ms = {true, false, shellId, side, {}, {}};
            LogPrintf("[MPAT] Armed proximity fuze (Air mode) shell=%u\n", shellId);
            return;
        }
    }
    g_mpatShells[0] = {true, false, shellId, side, {}, {}};
}

void frame() {
    if (g_stats.inGlide3D &&
        mem<int>(0x4810c0) && !mem<int>(0x4810f8) && !mem<int>(addr::g_GamePaused)) {
        tickMpatProximity();
    }
    if (!enabled()) { flameCount=0; cabin=0; trackPromptMinor=false; return; }
    if (!mem<int>(0x4810c0) || mem<int>(0x4810f8) || mem<int>(addr::g_GamePaused)) return;
    leaveWreck();
    if (!linked && before.valid) linkPlatoon();
    if (NetLanSessionActive()) followPlatoon();
    if (bailConfirmUntil && (now() > bailConfirmUntil || bailConfirmId != mem<unsigned>(addr::g_PlayerVehicleId) ||
                             !alive(data(object(bailConfirmId))))) bailConfirmUntil = 0;
    cabin=0;
    flameCount=0;
    runDrills();
    for (unsigned i=0;i<used;i++) {
        auto& s=fleet[i];
        if (!s.id || (s.lost && !s.abandoned)) continue;
        if (!ours(s.id)) { if (s.lost) smoulder(s,data(object(s.id)) ? object(s.id) : 0); else watch(s); continue; }
        unsigned p=object(s.id),td=data(p);
        if (s.lost) { // the stock code still kills crew with every hit on the wreck, but this crew has left it
            if (td && !alive(td)) {
                for (int j=0;j<4;j++) if (s.crew[j]!=-1) mem<int>(td+0x20+4*j)=s.crew[j];
                still(p,td);
                smoulder(s,p);
            }
            continue;
        }
        if (!td || mem<int>(p+0x74)!=s.unit || !mem<uint8_t>(td+0x30)) {
            s.lost=true;
            s.burn={};
        } else if (s.burn.active()) advance(s,p,td);
        else if (s.leaveAt) giveUp(s,p,td);
    }
    // Player field track repair progress & eligibility prompt.
    unsigned self = mem<unsigned>(addr::g_PlayerVehicleId);
    unsigned sp = object(self), std_ = data(sp);
    auto ss = std_ ? state(sp, false) : nullptr;
    trackPromptMinor = minorTrackEligible(ss, std_);
    if (ss && ss->track && !(mem<unsigned>(std_ + 0xB4) & 1u)) ss->track = 0;
    if (alive(std_) && (mem<unsigned>(std_ + 0xB4) & 3u) == 1u && (!ss || !ss->track)) {
        const char* side = noteTrack(sp);
        ss = state(sp, false);
        char text[160];
        std::snprintf(text, sizeof text, "The %s track is broken. The arrow keys still turn the hull: keep that side away from the enemy", side);
        if (oneTrack(sp)) OverlayShowToast(text, 7000);
    }
    if (trackRepairActive && bailout::waiting(self)) trackRepairStart = now(); // the work starts when they are out
    if (trackRepairActive) {
        if (!std_ || self != trackRepairId || !mem<uint8_t>(std_ + 0x30) ||
            (ss && ss->burn.active()) || aliveCrewCount(std_) < trackRepairCrewBefore ||
            (mem<unsigned>(std_ + 0xB4) & ~trackRepairDmgBefore) != 0) {
            trackRepairActive = false;
            callBack(trackRepairId);
            OverlayShowToast("Track repair aborted!", 2800);
            if (sp) event(sp, "track repair aborted");
        } else if (now() - trackRepairStart >= trackRepairDur) {
            mem<unsigned>(std_ + 0xB4) &= ~1u;
            trackRepairActive = false;
            ++trackRepairsDone;
            trackPromptMinor = false;
            OverlayShowToast("Track repaired - mobile again!", 3400);
            event(sp, "track repaired");
        } else {
            // The tank must not drive off before both are back inside.
            if (now() - trackRepairStart + bailout::homeTicks >= trackRepairDur) callBack(self);
            // Keep main gun from loading while crew works outside on the track.
            auto& reload = mem<unsigned>(sp + 0x144);
            if (int(reload - now()) < 120) reload = now() + 120;
        }
    }
}
static bool waitsForTanks() {
    CampaignSnapshot now;
    CampaignGetSnapshot(now);
    return g_cfg.campaignMode==CAMPAIGN_DYNAMIC && now.valid && now.difficulty!=2; // 2 = Easy
}
unsigned missingTanks(const Repairs& r) { return waitsForTanks() ? r.missing() : 0; }
unsigned missingTanks() {
    CampaignSnapshot now;
    CampaignGetSnapshot(now);
    Repairs r;
    if (!campaignRepairs(r)) return 0;
    dynamic::spending::advanceTo(r,now.elapsedHours);
    return missingTanks(r);
}
void finish(bool won,bool kia) {
    if (!selected || !linked || kia) return;
    linked=false;
    CampaignSnapshot after;
    CampaignGetSnapshot(after);
    if (!after.valid || after.repairKey!=before.repairKey || after.totalBattles!=before.totalBattles+1 ||
        after.elapsedHours<before.elapsedHours) return;
    Repairs r;
    r.campaign=after.repairKey;
    r.wins=after.wins; r.losses=after.losses; r.hours=after.elapsedHours;
    int recovered=0,pending=0,ordered=0;
    unsigned back=0; // abandoned, but the field is ours
    for (unsigned i=0;i<used;i++) {
        auto& s=fleet[i];
        if (s.unit!=0) continue;
        auto slot=std::find(platoon,platoon+4,s.id);
        if (slot==platoon+4) continue;
        if (s.abandoned && won) ++recovered;
        auto& w=r.tank[slot-platoon];
        w=recover(s.wear,s.lost,s.abandoned,won,r.hours-before.elapsedHours);
        if (w.pending()) ++pending;
        if (s.abandoned && won) back|=1u<<(slot-platoon);
    }
    int rested=0;
    for (int s=0;s<4;s++) {
        if (platoon[s] || !havePrior) continue;
        r.tank[s]=prior.rested(s,r.hours,r.rest[s]);
        r.wait[s]=prior.waiting(s,r.hours);
        if (r.tank[s].pending()) ++pending;
        ++rested;
    }
    if (rested) LogPrintf("[DAMAGE] %d tank(s) repaired in the rear\n",rested);
    // The debrief knows every tank that was lost, also those that no fire took.
    const auto* debrief=reinterpret_cast<const deploy::SlotResult*>(0x87AA14);
    // The stock game pulls a platoon that lost three tanks back for more than a day. The new ones come meanwhile.
    const int delivery=Repairs::newTankHours(before.difficulty);
    if (r.hours-before.elapsedHours<delivery && waitsForTanks()) for (int s=0;s<4;s++)
        if (platoon[s] && debrief[s].status==3 && !(back&(1u<<s))) r.wait[s]=uint8_t(delivery);
    r.keepOne();
    if (const unsigned missing=missingTanks(r)) ordered=deploy::count(missing);
    if (!store(r)) {
        LogPrintf("[DAMAGE] Cannot save repair record\n");
        return;
    }
    char text[128];
    int at=std::snprintf(text,sizeof text,"Platoon recovery   %d retrieved   /   %d with suppression repairs pending",recovered,pending);
    if (ordered) std::snprintf(text+at,sizeof text-at,"   /   %d new tank(s) on the way",ordered);
    LogPrintf("[DAMAGE] %s\n",text);
    if (pending || recovered || ordered) OverlayShowToast(text,5500);
}

void hear(const Report& r) {
    if (!enabled() || !r.valid() || ours(r.id)) return;
    Vehicle* s=nullptr;
    for (unsigned i=0;i<used;i++) if (fleet[i].id==r.id) s=&fleet[i];
    if (!s) {
        if (used>=512) return;
        s=&fleet[used++];
        *s={r.id,int(r.unit)};
    }
    const bool burning=s->burn.active();
    if (r.abandoned && !s->abandoned) { s->leftAt=now()-r.age; if (burning) s->blaze=s->burn.zone; }
    // Not for a wreck that was there before this player joined.
    if (r.abandoned && !s->abandoned && r.age<300) bailout::leave(r.id,int(r.unit),r.spare&15u,burning);
    const bool outside=!r.lost && !r.abandoned && (r.spare&16u);
    if (!r.abandoned && r.spare>>5&3) bailout::fall(r.id,r.spare>>5&3u);
    if (outside && !s->outside) bailout::repair(r.id,int(r.unit),r.spare&15u,r.spare&128u ? 1 : -1);
    else if (!outside && s->outside) bailout::goHome(r.id);
    s->outside=outside;
    s->unit=int(r.unit); s->strikes=int(r.strikes); s->wear=r.wear;
    s->lost=r.lost; s->abandoned=r.abandoned;
    std::memcpy(s->panels.spent,r.spent,sizeof r.spent);
    s->burn={};
    if (r.kind && !r.lost) s->burn={Fire(r.kind),now()-r.age,r.duration,int(r.zone)};
    LogPrintf("[DAMAGE] From its owner: id=%08X unit=%d %s wear=%d hits=%d\n",s->id,s->unit,
              r.abandoned ? "abandoned" : r.lost ? "lost" : r.kind ? "burning" : burning ? "fire out" : "damaged",
              hullDamage(s->wear),s->strikes);
}
void resend() {
    if (!enabled()) return;
    for (unsigned i=0;i<used;i++) {
        const auto& s=fleet[i];
        if (s.strikes || s.lost || s.outside || s.burn.active() || hullDamage(s.wear)) share(s);
    }
}
void remember(int slot,uint32_t id) { if (slot>=0 && slot<4 && !platoon[slot]) platoon[slot]=id; }
bool platoonWear(Wear out[4]) {
    if (selected && before.valid && !linked) return false;
    for (int i=0;i<4;i++) {
        out[i]=havePrior ? prior.tank[i] : Wear{};
        // A player who joins later needs the tank as it is now.
        for (unsigned j=0;platoon[i] && j<used;j++) if (fleet[j].id==platoon[i])
            for (int c=0;c<3;c++) out[i].heat[c]=std::max(out[i].heat[c],fleet[j].wear.heat[c]);
    }
    return true;
}

bool warning() {
    if (!enabled()) return false;
    int view=mem<int>(addr::g_CurrentView);
    return view>=0 && view<=7 && view!=2 &&
           (cabin>0 || trackRepairActive || trackPromptMinor || bailConfirmUntil>0 ||
            (flashed && now()-flashAt<42));
}
void draw() {
    if (!warning()) return;
    auto dl=ImGui::GetForegroundDrawList();
    int vx,vy,vw,vh;
    VideoGetViewport(true,vx,vy,vw,vh);
    float x0=float(vx),y0=float(vy),w=float(vw),h=float(vh);
    ImVec2 top{x0,y0},bottom{x0+w,y0+h};
    if (flashed && now()-flashAt<42) {
        int a=int(185*(1.f-(now()-flashAt)/42.f));
        dl->AddRectFilled(top,bottom,IM_COL32(255,189,91,a));
    }
    if (cabin>0) {
        float t=(now()%100000)*.01f;
        int a=int((95+12*std::sin(18*t)+8*std::sin(33*t))*cabin);
        auto glow=IM_COL32(255,76,10,a);
        auto dark=IM_COL32(38,33,30,int(165*cabin));
        dl->AddRectFilled(top,bottom,IM_COL32(63,57,48,int(78*cabin*cabin)));
        dl->PushClipRect(top,bottom,true);
        dl->AddRectFilledMultiColor({x0,y0+.67f*h},bottom,0,0,glow,glow);
        dl->AddRectFilledMultiColor(top,{x0+w,y0+.33f*h},dark,dark,0,0);
        for (int i=0;i<16;i++) {
            float f=std::fmod(.29f*t+i*.38197f,1.f);
            float x=(i%2 ? .92f : .08f)+.07f*std::sin(t+i);
            int opacity=int(14*cabin*std::sin(f*3.14159f));
            ImVec2 centre{x0+x*w,y0+(1.f-f)*h};
            for (int j=1;j<=6;j++)
                dl->AddCircleFilled(centre,(.08f+.13f*f)*h*(j/6.f),IM_COL32(48,40,35,opacity));
        }
        const unsigned own=data(object(mem<unsigned>(addr::g_PlayerVehicleId)));
        const char* alert=bailConfirmUntil>0 ? "PRESS Ctrl+B AGAIN TO BAIL OUT"
                         : own && !aliveCrewCount(own) ? "CREW LOST   [Ctrl+B Abandon Tank]"
                         : cabin>.82f ? "FIRE SPREADING   [Ctrl+B Bail Out]"
                                      : "CREW FIGHTING FIRE   [Ctrl+B Bail Out]";
        auto size=ImGui::CalcTextSize(alert);
        ImVec2 at{x0+(w-size.x)*.5f,y0+.15f*h};
        dl->AddRectFilled({at.x-10,at.y-5},{at.x+size.x+10,at.y+size.y+5},IM_COL32(41,15,4,212),4);
        dl->AddText(at,IM_COL32(255,186,76,255),alert);
        dl->PopClipRect();
        return;
    }
    if (trackRepairActive && trackRepairDur > 0) {
        float frac = std::clamp(float(now() - trackRepairStart) / float(trackRepairDur), 0.f, 1.f);
        unsigned remSec = (trackRepairDur - std::min(trackRepairDur, now() - trackRepairStart) + 99u) / 100u;
        char buf[96];
        if (bailout::waiting(trackRepairId)) std::snprintf(buf, sizeof buf, "WAITING FOR THE TANK TO STOP   [Ctrl+R Cancel | Ctrl+B Bail Out]");
        else std::snprintf(buf, sizeof buf, "REPAIRING TRACK  %us   [Ctrl+R Cancel | Ctrl+B Bail Out]", remSec);
        auto size = ImGui::CalcTextSize(buf);
        float barW = std::max(size.x + 20.f, 260.f);
        ImVec2 at{x0 + (w - size.x) * .5f, y0 + .15f * h};
        float bx0 = x0 + (w - barW) * .5f;
        dl->AddRectFilled({bx0, at.y - 6}, {bx0 + barW, at.y + size.y + 12}, IM_COL32(18, 22, 16, 218), 4);
        dl->AddRectFilled({bx0 + 8, at.y + size.y + 4}, {bx0 + 8 + (barW - 16) * frac, at.y + size.y + 9},
                          IM_COL32(255, 212, 74, 240), 2);
        dl->AddText(at, IM_COL32(255, 226, 118, 255), buf);
    } else if (bailConfirmUntil > 0) {
        const char* alert = "PRESS Ctrl+B AGAIN TO BAIL OUT";
        auto size = ImGui::CalcTextSize(alert);
        ImVec2 at{x0 + (w - size.x) * .5f, y0 + .15f * h};
        dl->AddRectFilled({at.x - 10, at.y - 5}, {at.x + size.x + 10, at.y + size.y + 5}, IM_COL32(41, 15, 4, 220), 4);
        dl->AddText(at, IM_COL32(255, 166, 76, 255), alert);
    } else if (trackPromptMinor) {
        const auto s = state(object(mem<unsigned>(addr::g_PlayerVehicleId)), false);
        char alert[112];
        std::snprintf(alert, sizeof alert, "%s TRACK BROKEN   [Arrows Turn Hull | Ctrl+R Field Repair | Ctrl+B Bail Out]",
                      s && s->track > 0 ? "RIGHT" : "LEFT");
        auto size = ImGui::CalcTextSize(alert);
        ImVec2 at{x0 + (w - size.x) * .5f, y0 + .15f * h};
        dl->AddRectFilled({at.x - 10, at.y - 5}, {at.x + size.x + 10, at.y + size.y + 5}, IM_COL32(22, 24, 18, 206), 4);
        dl->AddText(at, IM_COL32(255, 214, 92, 255), alert);
    }
}
bool campaignRepairs(Repairs& r) {
    CampaignSnapshot now;
    CampaignGetSnapshot(now);
    return now.valid && load(r,now.repairKey) && r.matches(now.repairKey,now.wins,now.losses,now.elapsedHours);
}
bool advanceRepairs(int hours) {
    if (hours<=0) return false;
    Repairs r;
    if (!campaignRepairs(r)) return false;
    int pending=0;
    for (int s=0;s<4;s++) {
        int total=hours+int(r.rest[s]);
        r.tank[s].repair(total/12);
        r.rest[s]=uint8_t(total%12);
        r.wait[s]=uint8_t(std::max(0,int(r.wait[s])-hours));
        if (r.tank[s].pending()) ++pending;
    }
    if (!store(r)) return false;
    LogPrintf("[DAMAGE] Rested +%dh (%d tank(s) still awaiting repairs)\n",hours,pending);
    return true;
}
} // namespace m1::damage
