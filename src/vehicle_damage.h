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
};
struct Flame { float x,y,z,heat,phase; };
inline Flame flames[512];
inline unsigned flameCount;
void install();
void start();
void frame();
void requestBailOut();
void requestTrackRepair();
void noteMpatShell(unsigned shellId, unsigned shooterId);
void testFire(unsigned vehicle,Fire kind);
// Campaign autopilot only: suppression wear on a vehicle's compartment.
void testWear(unsigned vehicle,int zone);
// Campaign autopilot only: trigger native vehicle destruction via 0x408FC0.
void testKill(unsigned vehicle);
void finish(bool won,bool kia);
bool enabled();
float fireIntensity(const void* vehicle);
bool warning();
void draw();
// The saved repair record, if it belongs to the open campaign as it is now.
bool campaignRepairs(Repairs& r);
// Advance repairs on disk by `hours` (for Rest & Refit) without changing native elapsedHours.
bool advanceRepairs(int hours);
// Full path of a file in the game folder (battles run with Game\ as the working folder).
std::string gameFile(const char* name);
// Repair state used to rank tanks: total suppression wear, 0 = ready.
inline int hullDamage(const Wear& w) { return w.heat[0]+w.heat[1]+w.heat[2]; }
}
namespace m1::range { struct Hit; }
namespace m1::damage {
int resolve(range::Hit& hit,int stock);
void complete(range::Hit& hit,bool dead);
int terminal(uint32_t vehicle);
int killRoll(int n);
int crewRoll(int n);
}
