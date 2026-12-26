#pragma once
// Prepared positions in a campaign battle. An attack meets enemy strongpoints, dug-in
// armor and manned trenches. On a hold the line belongs to the player.
// The planner is shared by the briefing map and the battle file, so both
// always agree. The runtime in strongpoint.cpp builds what was planned.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace m1::strongpoint {
// Only a recon flight brings back exact numbers.
inline constexpr int exactIntel = 95;
inline std::string dugInText(int n,const char* what,int intel) {
    return (intel>=exactIntel ? std::to_string(n) : n<=3 ? "A few" : "Several")+" "+what+" dug in";
}
// A manned trench with a bunker at one or both ends, facing the attacker.
struct Post {
    float x = 0, z = 0;     // world metres, middle of the trench
    float fx = 0, fz = 1;   // unit vector toward the attacker
    bool at = false;        // AT bunker as well as the MG nest
    bool net = false;       // camouflage over the trench
    int bunkers() const { return at ? 2 : 1; }
    // u runs along the trench to the defenders' left, v toward the attacker.
    std::pair<float,float> point(float u,float v) const { return {x+fz*u+fx*v, z-fx*u+fz*v}; }
    // v1.2 battle file heading. Zero faces north (-Z) and positive turns west.
    int heading() const {
        return (360+int(std::lround(std::atan2(-fx,-fz)*57.29577951)))%360;
    }
};
inline constexpr int maxPosts = 2, maxDug = 3, maxTrenches = 4;
// Enemy vehicles that hold ground near the objective, each in its own revetment.
struct Dug {
    float x = 0, z = 0, fx = 0, fz = 1;
    int vehicles = 0;       // zero when no site was found
    int bays = 0, nets = 0; // how many have a revetment, and how many of those a net
    bool tanks = false;
    int pid = 0;            // the platoon type, for an outpost that is not part of the formation
};
// A trench from the map file with an infantry squad in it.
struct Trench {
    static constexpr int squad = 5;
    float x = 0, z = 0, fx = 0, fz = 1;
    std::pair<float,float> men[squad]{};
    bool friendly = false;
};
// The longer the enemy digs, the more vehicles go under earth, then under nets.
inline void digIn(Dug& d,int level,int index) {
    d.bays = level<=0 ? 0 : level==1 ? std::min(index ? 0 : 2,d.vehicles) : d.vehicles;
    d.nets = level>=3 || (level==2 && !index) ? d.vehicles : 0;
}
inline constexpr float trenchLength = 46, bunkerOffset = 30;
// Enemy guns in support of an attack on the player's line. The stock battery only
// fires when a platoon leader happens to ask, which is almost never.
struct Barrage {
    int missions = 0;       // high explosive, each aimed at where our vehicles stand
    int rounds = 0;         // per mission
    int first = 0, gap = 0; // seconds
    bool smoke = false;     // screens the approach
    float x = 0, z = 0, fx = 0, fz = 1; // the line, and the way to the enemy
};
// Bought with CP: our guns open the battle.
inline Barrage preparation() {
    Barrage b;
    b.missions = 5;
    b.rounds = 10;
    b.first = 20;
    b.gap = 40;
    return b;
}
// Enemy attack helicopters on a hold wait this far in front of our line, in reach of their missiles.
inline constexpr float flightStation=2500;
// Extra enemy platoons on a hold, beyond the formation the map shows.
inline int echelon(int difficulty) { return difficulty<=0 ? 0 : difficulty==1 ? 3 : 4; }
inline Barrage barrage(int difficulty,bool silenced) {
    Barrage b;
    if (silenced || difficulty<=0) return b;
    const bool hard=difficulty>=2;
    b.missions = hard ? 7 : 5;
    b.rounds = hard ? 12 : 8;
    b.first = hard ? 35 : 45;
    b.gap = hard ? 65 : 80;
    b.smoke = true;
    return b;
}
// One crewed element, each with its own PLATOON line.
enum class Crew { Rifles, Mg, At, Trench };
struct Plan {
    Post posts[maxPosts]{};
    int count = 0;
    int level = 0;
    bool friendly = false;  // the posts are ours, on a hold
    Dug dug[maxDug]{};
    int dugCount = 0;
    Trench trenches[maxTrenches]{};
    int trenchCount = 0;
    Barrage guns;
    Barrage prep;           // NATO guns, wherever the enemy stands
    bool assault = false;   // the enemy attacks in bounds, half of each tank platoon firing from a halt
    int bunkers() const {
        int n = 0;
        for (int i=0;i<count;i++) n += posts[i].bunkers();
        return n;
    }
    // The player's own tanks get revetments on a prepared line, then nets.
    bool ownBays() const { return friendly && level>=2; }
    bool ownNets() const { return friendly && level>=3; }
    void armor(int& bays,int& nets,bool& tanks) const {
        bays = nets = 0;
        tanks = true;
        for (int i=0;i<dugCount;i++) {
            bays += dug[i].bays;
            nets += dug[i].nets;
            if (dug[i].bays) tanks &= dug[i].tanks;
        }
    }
    // Enemy vehicles and infantry in prepared cover. Empty when there is nothing to report.
    void describeCover(char* out,size_t cap,int intel) const {
        int bays,nets,held=0;
        bool tanks;
        armor(bays,nets,tanks);
        for (int i=0;i<trenchCount;i++) held += !trenches[i].friendly;
        out[0] = 0;
        if (!bays && !held) return;
        if (intel<knownIntel) { std::snprintf(out,cap,bays ? friendly ? "Dug-in armor suspected ahead of your line" : "Dug-in armor suspected near the objective" : "Trenches may be manned"); return; }
        int n = 0;
        if (bays) n = std::snprintf(out,cap,"%s",dugInText(bays,tanks ? "tanks" : "vehicles",intel).c_str());
        if (nets) n += std::snprintf(out+n,cap-n,nets==bays ? " under nets" : ", some under nets");
        if (bays && friendly) n += std::snprintf(out+n,cap-n," ahead of your line");
        if (held) std::snprintf(out+n,cap-n,n ? ", manned trenches" : "Manned trenches");
    }
    // Text for the briefing and the overview. Weak intel hides the weapons.
    void describe(char* out,size_t cap,int intel) const {
        if (friendly) {
            if (!count) std::snprintf(out,cap,"No prepared positions, you fight in the open");
            else std::snprintf(out,cap,"Trench, MG%s%s%s",level>=2 ? " and AT bunkers" : " bunker",
                               ownBays() ? ", tank revetments" : "",ownNets() ? ", nets" : "");
            return;
        }
        if (!count) { std::snprintf(out,cap,"No prepared positions reported"); return; }
        int at = 0;
        for (int i=0;i<count;i++) at += posts[i].at;
        const char* s = count==1 ? "" : "s";
        if (intel<knownIntel) std::snprintf(out,cap,"Suspected strongpoint%s on the approach",s);
        else if (intel<exactIntel) std::snprintf(out,cap,"%s with MG%s bunkers",count==1 ? "A strongpoint" : "A few strongpoints",at ? " and AT" : "");
        else if (!at) std::snprintf(out,cap,"%d strongpoint%s: trench, %d MG bunker%s",count,s,count,s);
        else std::snprintf(out,cap,"%d strongpoint%s: trench%s, %d MG and %d AT bunker%s",count,s,
                           count==1?"":"es",count,at,at==1?"":"s");
    }
    static constexpr int knownIntel = 60;
};

// Level 0 to 3. A dug-in sector gets a stronger line. Shelling wears it down.
inline int strength(int fortified,int damage,int difficulty) {
    int n = fortified+(difficulty>=2)-(damage>=50);
    return std::clamp(n,0,difficulty<=0 ? 1 : 3);
}

// Grid arguments are 100 m cells. open(x,z,radius) rejects water, forest and
// built-up sites. height(x,z) is relative, higher ground is preferred.
template<class Open,class Height>
Plan plan(int blueX,int blueZ,int objX,int objZ,int level,unsigned seed,Open open,Height height) {
    Plan out;
    out.level = std::clamp(level,0,3);
    const float dx=(blueX-objX)*100.f,dz=(blueZ-objZ)*100.f,length=std::hypot(dx,dz);
    // The line has to stand clear of the start and of the 1 km objective.
    constexpr float clearStart=1300,clearObjective=1050;
    if (length<clearStart+clearObjective) return out;
    const float fx=dx/length,fz=dz/length;
    const int want=out.level>=2 ? 2 : 1;
    for (int n=0;n<want;n++) {
        float best=-1e9f;
        Post pick;
        bool found=false;
        const int side=(seed&1)!=0 ? 1 : -1;
        for (int depth=0;depth<4;depth++) for (int step=-10;step<=10;step++) {
            // The second position sits further back on the other flank.
            const float along=n ? 1050.f+depth*100 : 1200.f+depth*100;
            const float across=step*80.f;
            if (along>length-clearStart) continue;
            if (!n && std::abs(across)>400) continue;
            Post p;
            p.x=objX*100.f+fx*along+fz*across;
            p.z=objZ*100.f+fz*along-fx*across;
            if (n && std::hypot(p.x-out.posts[0].x,p.z-out.posts[0].z)<600) continue;
            if (!open(p.x,p.z,150.f)) continue;
            // Face the start, which is what the crews have to cover.
            const float ax=blueX*100.f-p.x,az=blueZ*100.f-p.z,l=std::hypot(ax,az);
            if (l<clearStart) continue;
            p.fx=ax/l; p.fz=az/l;
            float score=height(p.x,p.z)*4-std::abs(across)*.02f-depth*3.f+(across*side>0 ? 6 : 0);
            if (score>best) { best=score; pick=p; found=true; }
        }
        if (!found) break;
        pick.at=n ? out.level>=3 : out.level>=1;
        pick.net=out.level>=2;
        out.posts[out.count++]=pick;
    }
    return out;
}

// The player's line on a hold: one position beside the platoon, two on a strong line.
template<class Open,class Height>
Plan planLine(int blueX,int blueZ,float fx,float fz,int level,unsigned seed,Open open,Height height) {
    Plan out;
    out.friendly = true;
    out.level = std::clamp(level,1,3);
    const int first=(seed&1)!=0 ? 1 : -1;
    for (int n=0;n<(out.level>=3 ? 2 : 1);n++) {
        float best=-1e9f;
        Post pick;
        for (int step=0;step<8;step++) for (int ahead=-1;ahead<=2;ahead++) {
            const float u=(n ? -first : first)*(190.f+step*35),v=ahead*40.f;
            Post p;
            p.x=blueX*100.f+fz*u+fx*v; p.z=blueZ*100.f-fx*u+fz*v;
            p.fx=fx; p.fz=fz;
            if (!open(p.x,p.z,60.f)) continue;
            const float score=height(p.x,p.z)*4-step*4.f-std::abs(ahead)*2.f;
            if (score>best) { best=score; pick=p; pick.at=true; }
        }
        if (!pick.at) continue;
        pick.at=out.level>=2 && !n;
        pick.net=out.level>=3;
        out.posts[out.count++]=pick;
    }
    return out;
}

// Written by the director with the battle file, read when the battle spawns.
inline Plan planned;
inline constexpr int riflePlatoon = 98, friendlyRifles = 101;
inline constexpr int callsign = 8; // free between the OOB (0..6) and garrisons (12..22)
inline constexpr int cell(float metres) { return int(metres/100.f+.5f); }

// Spawn hook. x and z are world units and move to the planned position.
bool beginSpawn(int platoon,int& x,int& z,int& tx,int& tz);
void endSpawn(uint32_t group);
// Any other platoon, to find the ones that get revetments.
void spawned(int x,int z,uint32_t group);
void newBattle();
void frame();
// The player gave a platoon order. Anything but fire, hold fire and halt
// takes the dug-in platoon out of its revetments for good. Driving off takes out his own tank only.
constexpr bool movesOut(unsigned order) { return order<1 || order>3; }
void ordered(unsigned vehicle,unsigned order);
// An opponent at (dx,dz) metres from a dug-in hull facing (fx,fz) is past its flank: the
// walls and the front armor no longer cover that side.
inline bool flanked(float fx,float fz,float dx,float dz) {
    const float range=std::hypot(dx,dz);
    return range>1 && fx*dx+fz*dz<.26f*range; // 75 degrees off the front
}
// The garrison of the place ahead of a hold keeps quiet until someone comes this close or fires at it.
inline constexpr float openFireRange = 2000, noticeFire = 60; // metres
bool holdsFire(uint32_t unit);
// A round of ours came down at (x,z).
void firedOn(float x,float z);
// True for a unit in prepared cover, which stays where it is.
bool hold(uint32_t unit);
bool held(uint32_t id); // the same question without the move
void leave(uint32_t id); // one tank of the player's platoon goes, the others stay
void sentTo(uint32_t id); // a waypoint or a battle drill for one vehicle. The leader takes the platoon along
bool dugIn(uint32_t id); // a tank of the player's platoon, in its revetment
bool flankedFrom(uint32_t id,float x,float z); // the same, and that place is past its flank
extern bool ownControls; // the player's hands are on his own tank, so a speed order is not for the platoon
void bunkerStruck(uint32_t shelter,bool light=false);
// Enemy posts whose bunkers were all destroyed in the battle that just ended.
int broken();
// Every bunker of every enemy strongpoint is destroyed.
bool cleared();
} // namespace m1::strongpoint
