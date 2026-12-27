#pragma once
#include "damage_model.h"
#include <string>
namespace m1::damage {
struct Impact {
    int travel{}, offset{}, ceRoll=-1, keRoll=-1;
    int score{}, kill{}, crew{}, slot{};
    int effective{}, spent{}, wear{};
    int dx{},dz{},section{},responseRoll{};
    Effect effect{};
    Response response{};
    bool rejected{};
    unsigned seed{}, casualties{}, crewBefore{};
    Fire fire{};
    bool direct{}, enhanced{}, penetrated{}, detonates{};
    bool relayed{}; // struck by a round from another PC
};
// Fires, wear and used armor panels of one vehicle, for the other PCs in a co-op battle.
struct Report {
    uint32_t id{}, unit{}, age{}, duration{}, zone{}, strikes{};
    uint8_t kind{}, lost{}, abandoned{}, spare{};
    Wear wear{};
    uint8_t spent[7][4]{};
    bool valid() const {
        if (!id || unit>=94 || age>10000000 || duration>3000 || zone>6 || strikes>1000 ||
            kind>uint8_t(Fire::CookOff) || lost>1 || abandoned>1 || !wear.valid()) return false;
        for (auto& z:spent) for (auto n:z) if (n>4) return false;
        return true;
    }
};
struct Flame { float x,y,z,heat,phase; };
inline Flame flames[512];
inline unsigned flameCount;
void install();
void start();
void frame();
void requestBailOut();
void requestTrackRepair();
// A round came down here, in metres. It can kill the men who fix the track. from: the way it came from.
void repairCrewKilled(uint32_t seats); // bits, of the player's tank
void repairUnderFire(int weapon,float x,float y,float z,float fromX,float fromZ,uint32_t struck);
void noteMpatShell(unsigned shellId, unsigned shooterId);
void testFire(unsigned vehicle,Fire kind);
// Practice range: a fire, or with bail the crew gets out, on a vehicle this PC runs. Protection
// from hits stays on, but does not put this fire out.
bool canDrill(uint32_t id);
void drill(uint32_t id,Fire kind,bool bail);
// One track is broken, the engine and the other one still work, and nobody stands beside it: the hull can turn.
bool oneTrack(uint32_t vehicle);
void throwTrack(uint32_t id); // practice range too, to try the repair
// Campaign autopilot only: suppression wear on a vehicle's compartment.
void testWear(unsigned vehicle,int zone);
// Campaign autopilot only: trigger native vehicle destruction via 0x408FC0.
void testKill(unsigned vehicle);
void finish(bool won,bool kia);
bool enabled();
void hear(const Report& r);        // from the PC that owns the vehicle
void resend();                     // a player has joined and knows of no hits, fires or wrecks yet
void remember(int slot, uint32_t id); // the id a tank had before this PC took it over
bool platoonWear(Wear out[4]);     // host: false until the repair record is loaded
float fireIntensity(const void* vehicle);
bool warning();
void draw();
// The saved repair record, if it belongs to the open campaign as it is now.
bool campaignRepairs(Repairs& r);
// Tanks of the player's platoon still on their way, bit s = tank s+1. A destroyed tank takes 12 or 24 h to replace in the
// Dynamic campaign, except on Easy.
unsigned missingTanks(const Repairs& r);
unsigned missingTanks();
// Advance repairs on disk by `hours` (for Rest & Refit) without changing native elapsedHours.
bool advanceRepairs(int hours);
// Full path of a file in the game folder (battles run with Game\ as the working folder).
std::string gameFile(const char* name);
// Repair state used to rank tanks: total suppression wear, 0 = ready.
inline int hullDamage(const Wear& w) { return w.heat[0]+w.heat[1]+w.heat[2]; }
constexpr int noTank = 100; // in place of the damage, so that no crew picks a tank that is not there
}
namespace m1::range { struct Hit; }
namespace m1::damage {
int resolve(range::Hit& hit,int stock);
void complete(range::Hit& hit,bool dead);
int terminal(uint32_t vehicle);
int killRoll(int n);
int crewRoll(int n);
}
