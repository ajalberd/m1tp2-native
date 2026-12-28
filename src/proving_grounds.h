#pragma once
#include "vehicle_damage.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace m1::range {
// IDs from v1.2 platoon and unit tables. Use the real platoon for the role,
// side and orders. The range limits its membership while building the battle.
// lead is the stock first unit of the platoon row when it differs from unit.
struct Enemy {
    const char* name;
    int platoon, unit, lead = 0;
    constexpr int first() const { return lead ? lead : unit; }
};
inline constexpr Enemy enemies[] = {
    {"BTR-90",51,34}, {"ZSU-23/4 (moving)",56,41}, {"BMP-2",45,32}, {"BMP-3",43,31},
    {"T-72B1",39,29}, {"T-80U",37,28}, {"T-90E",35,27}, {"2S6",55,40},
    {"BTR-80",53,35}, {"BMP-1",47,33}, {"T-72 target (unarmed)",103,88},
    {"BRDM-2",60,39}, {"BRDM-3 TD (AT-5)",57,38}, {"ZSU-23/4 (stationary)",56,41},
    {"MG bunker",98,72,71}, {"AT bunker",98,71}, {"Infantry platoon",98,71},
    {"SA-3 launcher",70,24}, {"P15 Flat Face radar",71,25,37}, {"ZPU-23 AAA",105,26},
    {"SA-13",56,49,41}, {"SA-15",72,50}, {"T-72M1",41,30}, {"MT-LB",49,36},
    {"SRBM TEL",67,46}, {"BM9A52 Smerch",74,47}, {"BM-24 MLRS",75,48},
    {"2S19 howitzer",77,45}, {"SM-240 mortar",76,44}, {"ZIL truck",68,42}, {"ZIL fueler",69,43},
    // Enemy, then friendly aircraft. New entries go last to keep saved setups valid.
    {"Mi-24F Hind",61,66}, {"Mi-28 Havoc",62,67}, {"Ka-36",63,68}, {"Mi-8 transport",64,69}, {"Su-25",65,70},
    {"AH-64A Apache",17,55}, {"AH-64D Longbow",18,56}, {"A-10",19,62}, {"UAV",20,65},
    {"OH-58D Kiowa",21,59}, {"RAH-66 Comanche",22,57}, {"AH-1W Cobra",23,58}, {"AV-8B Harrier",24,63}
};
inline constexpr bool isBunker(int enemy) { return enemy == 14 || enemy == 15; }
// Farthest the bunker crews open fire, in 100 m cells.
inline constexpr int bunkerReach(int enemy) { return enemy == 14 ? 10 : 7; }
inline constexpr bool isInfantry(int enemy) { return enemy == 16; }
inline constexpr bool onFoot(int enemy) { return enemy >= 14 && enemy <= 16; }
inline constexpr bool isStatic(int enemy) { return isBunker(enemy) || (enemy >= 17 && enemy <= 19); }
inline constexpr int firstAircraft = 31, firstFriendly = 36;
inline constexpr bool isFlying(int enemy) { return enemy >= firstAircraft; }
inline constexpr bool isFriendly(int enemy) { return enemy >= firstFriendly; }
// Tank groups split into support and moving elements, BTR-90s unload and pull back.
inline constexpr bool isTank(int enemy) { return (enemy >= 4 && enemy <= 6) || enemy == 22; }
inline constexpr bool hasDrill(int enemy) { return enemy == 0 || isTank(enemy); }
// Types the campaign sends into an attack: tanks, carriers and scouts.
inline constexpr bool canFight(int enemy) {
    return hasDrill(enemy) || enemy == 2 || enemy == 3 || enemy == 8 || enemy == 9 || enemy == 11 || enemy == 12 || enemy == 23;
}
// A stock SA-3 battery has five launchers. Other groups stay at platoon size.
inline constexpr int maxCount(int enemy) { return isInfantry(enemy) ? 1 : enemy == 17 ? 5 : 4; }
// Selection list order. Every type appears once.
struct Category { const char* name; std::vector<int> types; };
inline const Category categories[] = {
    {"Armor",{4,22,5,6,10,3,2,9,0,8,23}}, {"Scouts and tank destroyers",{11,12}},
    {"Infantry and bunkers",{16,14,15}}, {"Air defense",{1,13,7,20,21,17,18,19}},
    {"Artillery and missiles",{24,25,26,27,28}}, {"Supply",{29,30}},
    {"Enemy aircraft",{31,32,33,34,35}}, {"Friendly aircraft",{36,37,38,39,40,41,42,43}}
};
struct Cover { const char* name; };
inline constexpr Cover covers[] = {
    {"None"}, {"Camouflage net"}, {"Trench"}, {"Tank revetment"}, {"Revetment and net"}
};
inline constexpr int coverCount(int enemy) { return isFlying(enemy) || enemy == 1 ? 1 : onFoot(enemy) ? 3 : 5; }
struct Site { const char* name; const char* world; int x, z; };
inline constexpr Site sites[] = {
    {"Iraq / level desert range","iraq",1140,1485}, {"Poland / training ridge","poland",210,1625},
    {"NTC / desert","ntc",1365,1485}
};
struct Sky { const char* name; int hour, preset; };
inline constexpr Sky skies[] = {
    {"Midday",12,0}, {"Overcast",12,4}, {"Dawn",6,6}, {"Dusk",18,7},
    {"Twilight",20,8}, {"Night",23,10}, {"Sandstorm",12,11}
};
inline constexpr bool canRoute(int enemy) { return !isStatic(enemy) && !isFlying(enemy) && enemy != 1; }
// What a force does. Attack and Defend are the orders of a campaign platoon, Route follows waypoints.
// In all three the campaign tactics are on. The numbers are saved.
enum Movement { Hold, Patrol, Drill, Attack, Defend, Route };
// 100 m cells from the player's start, to the right and ahead.
struct Way { int x = 0, z = 0; };
inline constexpr int maxWays = 4, maxText = 250; // the setup has to fit the co-op message
// One force of a single type. Aircraft can fly for either side. Distance is in 100 m cells.
struct Group {
    int enemy = 2, count = 2, distance = 12, bearing = 20;
    int move = Hold;
    int cover = 0;
    std::vector<Way> ways{};
    bool tactical() const { return move >= Attack && (move != Route || !ways.empty()); }
    bool valid() const {
        return unsigned(enemy) < sizeof(enemies)/sizeof(*enemies) &&
               count >= 1 && count <= maxCount(enemy) && distance >= 1 && distance <= 60 &&
               bearing >= 0 && bearing < 360 && move >= Hold && move <= Route &&
               !(move && move != Drill && (isStatic(enemy) || isFlying(enemy) || cover)) &&
               ((move != Attack && move != Defend) || canFight(enemy)) &&
               ways.size() <= maxWays && (ways.empty() || move == Route) &&
               std::all_of(ways.begin(),ways.end(),[](Way w){ return std::abs(w.x)<=60 && std::abs(w.z)<=60; }) &&
               cover >= 0 && cover < coverCount(enemy);
    }
};
inline constexpr int maxGroups = 7;
// One entry per exercise PLATOON line, in battle file order. unit 0 keeps the stock roster.
// force 0 is the main target, then the groups in order.
struct Roster { int platoon, unit, count, force; }; // unit -1: the platoon's stock vehicles. 0 is the M1A2
// The setup itself is the main target.
struct Setup : Group {
    Setup() { enemy = 0; count = 1; bearing = 0; }
    int site = 0, sky = 0;
    bool protect = true, targets = true, unlimited = true, returnFire = true;
    std::vector<Group> groups;
    int forces() const { return 1+int(groups.size()); }
    Group& force(int i) { return i ? groups[i-1] : *this; }
    const Group& force(int i) const { return i ? groups[i-1] : *this; }
    bool ordered(int i) const { auto& f=force(i); return f.move == Drill && hasDrill(f.enemy); }
    // A single tank moves only when another one covers it. Of several singles the first covers.
    bool covering(int i) const {
        if (!isTank(force(i).enemy) || force(i).count>1) return false;
        for (int k=0;k<forces();++k)
            if (k!=i && isTank(force(k).enemy) && (k<i || force(k).count>1 || !ordered(k))) return false;
        return true;
    }
    bool drillable(int i) const {
        int tanks=0;
        for (int k=0;k<forces();++k) if (isTank(force(k).enemy)) tanks+=force(k).count;
        return hasDrill(force(i).enemy) && (!isTank(force(i).enemy) || tanks>1);
    }
    bool drill(int i = 0) const { return ordered(i) && drillable(i); }
    // The main target must be an enemy. Removing it promotes the next one.
    int heir() const {
        for (int i=0;i<int(groups.size());++i) if (!isFriendly(groups[i].enemy)) return i;
        return -1;
    }
    bool removable(int i) const { return i || heir() >= 0; }
    void remove(int i) {
        if (!removable(i)) return;
        if (!i) { i = heir()+1; static_cast<Group&>(*this) = groups[i-1]; }
        groups.erase(groups.begin()+i-1);
    }
    bool valid() const {
        return Group::valid() && !isFriendly(enemy) && groups.size() <= maxGroups &&
               std::all_of(groups.begin(),groups.end(),[](const Group& g){ return g.valid(); }) &&
               unsigned(site) < sizeof(sites)/sizeof(*sites) && unsigned(sky) < (site == 0 ? 7u : 6u) && fits();
    }
    bool fits() const { return encode().size() <= maxText; }
    std::string encode() const {
        char buf[128];
        std::snprintf(buf, sizeof buf, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                      enemy,count,site,sky,distance,bearing,protect,targets,unlimited,returnFire);
        std::string text = buf;
        auto way = [&](const Group& g) { for (auto w : g.ways) text += "@"+std::to_string(w.x)+","+std::to_string(w.z); };
        const int drive = move == Patrol ? 2 : move == Drill ? 1 : move; // the first two are swapped in old setups
        if (cover || drive) text += ","+std::to_string(drive);
        if (cover) text += ","+std::to_string(cover);
        way(*this);
        for (auto& g : groups) {
            std::snprintf(buf, sizeof buf, ";%d,%d,%d,%d,%d",g.enemy,g.count,g.distance,g.bearing,g.move);
            text += buf;
            if (g.cover) text += ","+std::to_string(g.cover);
            way(g);
        }
        return text;
    }
    bool decode(const char* text) {
        Setup s;
        int a,b,c,d,m=0;
        auto way = [](const char* p,Group& g) {
            for (const char* end = p+std::strcspn(p,";"); (p = std::strchr(p,'@')) && p<end; ++p) {
                Way w;
                if (g.ways.size() == maxWays || std::sscanf(p,"@%d,%d",&w.x,&w.z) != 2) return false;
                g.ways.push_back(w);
            }
            return true;
        };
        if (std::sscanf(text, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", &s.enemy,&s.count,&s.site,&s.sky,
                        &s.distance,&s.bearing,&a,&b,&c,&d,&m,&s.cover) < 10 || !way(text,s)) return false;
        for (auto p = std::strchr(text,';'); p; p = std::strchr(p+1,';')) {
            Group g;
            if (s.groups.size() == maxGroups ||
                std::sscanf(p, ";%d,%d,%d,%d,%d,%d",&g.enemy,&g.count,&g.distance,&g.bearing,&g.move,&g.cover) < 5 || !way(p+1,g)) return false;
            s.groups.push_back(g);
        }
        s.move = m == 2 ? Patrol : m == 1 ? Drill : m;
        if (!s.valid()) return false;
        s.protect = a; s.targets = b; s.unlimited = c; s.returnFire = d;
        if (s.encode() != text) return false;
        *this = s;
        return true;
    }
    bool any(bool (*match)(int)) const {
        return match(enemy) || std::any_of(groups.begin(),groups.end(),[&](const Group& g){ return match(g.enemy); });
    }
    std::vector<Roster> rosters() const {
        std::vector<Roster> out;
        for (int i=0;i<forces();++i) {
            auto& f=force(i);
            // Bunkers and drill elements each have a PLATOON line of their own.
            const int lines=isBunker(f.enemy) || drill(i) ? f.count : 1;
            for (int n=0;n<lines;++n)
                out.push_back({enemies[f.enemy].platoon,isInfantry(f.enemy) ? -1 : enemies[f.enemy].unit,f.count/lines,i});
        }
        return out;
    }
    // LAN: the whole platoon with its artillery, so that every player has a tank.
    std::string battle(bool aiGunner = false,int ally = 0,bool lan = false) const {
        if (!valid()) return {};
        auto& map = sites[site];
        auto& e = enemies[enemy];
        auto& light = skies[sky];
        // The text format uses 100 m cells. Positive native heading rotates west.
        double angle = bearing * .017453292519943295;
        int x = map.x + int(std::lround(distance*std::sin(angle)));
        int z = map.z - int(std::lround(distance*std::cos(angle)));
        // In requisition trials the observer is behind the test platoon.
        int ox=map.x-(ally?int(std::lround(32*std::sin(angle))):0);
        int oz=map.z+(ally?int(std::lround(32*std::cos(angle))):0);
        char buf[512];
        std::snprintf(buf,sizeof buf,
            "TITLE: Proving Grounds\r\nBATTLEFIELD: %s %d %d 0 %d %d 0\r\n"
            "SIDE: 0\r\nMACHINE: 1\r\nRUNAI: RED\r\n"
            "PLATOON: %d %d %d 0 %d %d %d 1 2\r\nORDER_HALT:\r\n%s\r\n",
            map.world,map.x,map.z,light.hour,light.preset,lan ? 0 : 104,ox,oz,lan ? 0 : 6,ox,oz,
            aiGunner ? "ORDER_FIRE:" : "ORDER_HOLDFIRE:");
        std::string text=buf;
        if (lan) text+="SUPPORT: 84 0 0 0 0 0 0 2 3\r\nSUPPORT: 85 0 0 0 0 0 0 2 9\r\n"
                       "SUPPORT: 86 0 0 0 0 0 0 2 5\r\nSUPPORT: 87 0 0 0 0 0 0 2 1\r\n";
        if (ally) {
            std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 12\r\nORDER_HALT:\r\nORDER_FIRE:\r\n",
                          ally,map.x,map.z,(360-bearing)%360,map.x,map.z);
            text+=buf;
        }
        auto cell=[](double n){ return int(std::lround(n)); };
        // Lateral position n of a line facing the player, distinct on any bearing.
        auto lateral=[](int n,double c,double s) {
            return (n%2 ? 1 : -1)*((n+1)/2)/std::max(std::abs(c),std::abs(s));
        };
        auto post=[&](const Group& g,int slot) {
            double turn=g.bearing*.017453292519943295,gc=std::cos(turn),gs=std::sin(turn);
            int px=map.x+cell(g.distance*gs),pz=map.z-cell(g.distance*gc);
            if (isFlying(g.enemy)) {
                // Aircraft start in flight. Enemies make for the player, friends for the main target.
                const bool ours=isFriendly(g.enemy);
                int tx=ours?x:map.x,tz=ours?z:map.z;
                int heading=int(std::lround(std::atan2(double(px-tx),double(pz-tz))*57.29577951308232));
                std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 %d\r\nORDER_FIRE:\r\n",
                              enemies[g.enemy].platoon,px,pz,(heading+360)%360,tx,tz,slot);
                text+=buf;
                return;
            }
            const bool patrol=g.move==Patrol || g.enemy==1;
            int span=std::clamp(g.distance/2,2,6);
            int dx=patrol?cell(span*gc):0,dz=patrol?cell(span*gs):0;
            for (int i=0;i<(isBunker(g.enemy)?g.count:1);i++) {
                double spread=lateral(i,gc,gs);
                int ax=px+cell(spread*gc),az=pz+cell(spread*gs);
                // 8 is the star of the campaign SAM site, 6 the platoon default.
                std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d %d %d %d 1 %d\r\n",enemies[g.enemy].platoon,
                              ax,az,(540-g.bearing)%360,g.enemy==17?8:6,ax+dx,az+dz,slot);
                text+=buf;
                if (patrol) {
                    std::snprintf(buf,sizeof buf,"ADDWAYPT: %d %d\r\nADDWAYPT: %d %d\r\nADDWAYPT: %d %d\r\n"
                                  "ORDER_MODE_WAYPT:\r\nORDER_TRVL_ASSAULT:\r\nORDER_ADV_MED:\r\n",
                                  ax-dx,az-dz,ax+dx,az+dz,ax-dx,az-dz);
                    text+=buf;
                } else text+="ORDER_HALT:\r\n";
                text+="ORDER_FIRE:\r\n";
            }
        };
        // The orders a campaign battle gives. The stock planner (LOGIC, 0x40FAC0) runs once at the start. A defender
        // takes the best ground within 500 m. An attack goes in stages: 3 km out in column, 2 km, in wedge to 500 m, then
        // fast to 1 km past the objective. Closer in the first stage would lie behind it, so the rest is written out here.
        auto campaign=[&](const Group& g,int slot) {
            const double turn=g.bearing*.017453292519943295,gc=std::cos(turn),gs=std::sin(turn);
            const int px=map.x+cell(g.distance*gs),pz=map.z-cell(g.distance*gc);
            std::vector<Way> to=g.ways;
            const bool staged=g.move==Attack && g.distance<=30;
            if (staged) for (int d:{20,5,-10}) if (d<g.distance) to.push_back({cell(d*gs),cell(d*gc)});
            const Way first=g.move==Defend ? Way{px-map.x,map.z-pz} : to.empty() ? Way{} : to[0];
            std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 %d\r\n",enemies[g.enemy].platoon,px,pz,
                          (540-g.bearing)%360,map.x+first.x,map.z-first.z,slot);
            text+=buf;
            if (to.empty()) {
                text+=g.move==Defend ? "LOGIC: LOGIC_MAIN_DEFENSE\r\n" : isTank(g.enemy) ? "LOGIC: LOGIC_TANK_ASSAULT\r\n" : "LOGIC: LOGIC_MECH_ASSAULT\r\n";
                return;
            }
            text+="ORDER_FIRE:\r\nORDER_MODE_WAYPT:\r\nORDER_ADV_MED:\r\nORDER_TRVL_ENGAGE:\r\nORDER_FORM_WEDGE:\r\n";
            for (size_t i=1;i<to.size();++i) {
                if (staged && i+1==to.size()) text+="ORDER_ADV_FAST:\r\nORDER_TRVL_ASSAULT:\r\n";
                std::snprintf(buf,sizeof buf,"ADDWAYPT: %d %d\r\n",map.x+to[i].x,map.z-to[i].z);
                text+=buf;
            }
        };
        auto maneuvers=[&](int f,int slot) {
            auto& g=force(f);
            const double turn=g.bearing*.017453292519943295,c=std::cos(turn),s=std::sin(turn);
            const bool carrier=g.enemy==0,single=g.count==1 && !carrier;
            // Singles move away from the main target's bearing, groups outward from their middle.
            const int off=(g.bearing-bearing+540)%360-180;
            for (int i=0;i<g.count;i++) {
                // Each element has its own stock order. The first destination
                // is in PLATOON, subsequent destinations in ADDWAYPT.
                const double spread=lateral(i,c,s);
                const int px=map.x+cell(g.distance*s)+cell(spread*c),pz=map.z-cell(g.distance*c)+cell(spread*s);
                const bool moving=carrier || (single ? !covering(f) : i>=(g.count==4?2:1));
                const int side=((single ? off>0 : i%2) ? 1 : -1)*std::clamp(g.distance/2,2,6);
                const int depth=carrier ? 2 : -std::min(2,g.distance/4);
                const int dx=moving?cell(side*c+depth*s):0,dz=moving?cell(side*s-depth*c):0;
                std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 %d\r\n",
                              enemies[g.enemy].platoon,px,pz,(540-g.bearing)%360,px+dx,pz+dz,slot);
                text+=buf;
                text+=moving ? "ORDER_MODE_WAYPT:\r\nORDER_TRVL_BYPASS:\r\nORDER_ADV_MED:\r\n" : "ORDER_HALT:\r\n";
                text+="ORDER_FIRE:\r\n";
            }
        };
        int slot=0,friendly=2; // the player's platoon is friendly slot 2
        for (int i=0;i<forces();++i) {
            const int at=isFriendly(force(i).enemy)?++friendly:++slot;
            if (drill(i)) maneuvers(i,at); else if (force(i).tactical()) campaign(force(i),at); else post(force(i),at);
        }
        std::snprintf(buf,sizeof buf,
            "BRIEFING:\r\nProving Grounds - %s\r\n%d x %s at about %d m, bearing %03d degrees.\r\n"
            "F12 opens range controls and the impact log.\r\n",light.name,count,e.name,distance*100,bearing);
        text+=buf;
        for (auto& g : groups) {
            std::snprintf(buf,sizeof buf,"%d x %s%s at about %d m, bearing %03d degrees%s%s.\r\n",
                          g.count,isFriendly(g.enemy)?"friendly ":"",enemies[g.enemy].name,g.distance*100,g.bearing,g.move && g.move!=Defend?", moving":"",g.cover?", under cover":"");
            text+=buf;
        }
        return text;
    }
};

// Ready-made mixes. Terrain, sky and live controls stay as they are.
struct Preset { const char* name; int enemy, count, distance, bearing; std::vector<Group> groups; };
inline const Preset presets[] = {
    {"SA-3 site",17,5,14,0,{{18,2,16,0},{19,2,13,15},{2,2,12,345}}},
    {"Combined arms",4,4,16,0,{{2,3,14,345},{13,2,18,10},{16,1,11,15}}},
    {"Supply convoy",11,2,12,340,{{29,4,14,0,true},{30,2,16,10,true},{8,2,13,20,true}}},
    {"Missile depot",24,4,18,0,{{26,4,18,20},{19,2,16,10},{16,1,14,350}}},
    {"Air defense belt",17,5,20,0,{{21,2,16,340},{20,2,15,20},{7,2,13,5},{19,2,12,350}}},
    {"Fortified line",14,3,6,0,{{15,2,7,35},{16,1,10,330,false,2},{4,2,13,345,false,3},{2,2,14,15,false,1}}},
    {"Dug-in tanks",4,3,14,0,{{5,2,17,15,false,4},{16,1,12,350,false,2},{13,1,18,0,false,1}}},
    {"Close air support",4,4,20,0,{{2,3,22,20},{1,2,18,345},{38,2,30,180},{37,2,12,160}}},
    {"SAM suppression",17,5,25,0,{{18,1,27,0},{21,1,22,340},{43,2,35,180},{36,2,12,170}}},
    {"Helicopter raid",3,4,20,0,{{31,3,30,345},{32,2,32,15}}},
    {"Air battle",31,3,30,0,{{35,2,45,10},{38,2,30,180},{36,2,10,180}}},
};
inline void apply(const Preset& p,Setup& s) {
    s.enemy=p.enemy; s.count=p.count; s.distance=p.distance; s.bearing=p.bearing;
    s.groups=p.groups; s.cover=0; s.move=Hold; s.ways.clear();
    // Where something is emplaced the rest defends it.
    const bool site=s.any([](int e){ return isStatic(e) || (e>=24 && e<=28); });
    for (int i=0;i<s.forces();++i)
        if (auto& g=s.force(i); !g.move && !g.cover && canFight(g.enemy)) g.move=site ? Defend : Attack;
}

// ApplyHit computes a dimensionless armor score before it changes the vehicle.
// Reproduce only its component, kill and crew rolls for protected targets.
// Never invoke the wreck, ejection, message or vehicle-destruction paths.
struct Outcome { uint32_t bits = 0; bool killed = false; unsigned crew = 0; };
template<class Roll>
Outcome predict(int score, uint32_t mask, int killChance, int crewChance, Roll roll) {
    Outcome out;
    if (score > 100) {
        out.bits = mask;
        out.killed = roll() < killChance;
        if (!out.killed)
            for (int i = 0; i < 4; ++i) if (roll() < crewChance) out.crew |= 1u << i;
    } else if (score > 80 && mask) {
        for (unsigned i = 0; i < 32; ++i)
            if (roll() < 25) out.bits |= mask & (1u << i);
    }
    return out;
}

// The last setup, next to the settings file. The launcher and the F12 panel both start from it.
inline constexpr const char* setupFile = "m1tp2_range.txt";
inline bool load(Setup& s, const std::string& folder = "") {
    char text[512]{};
    FILE* f = std::fopen((folder+setupFile).c_str(),"rb");
    if (!f) return false;
    const auto size = std::fread(text,1,sizeof text-1,f);
    std::fclose(f);
    text[size] = 0;
    text[std::strcspn(text,"\r\n")] = 0;
    return s.decode(text);
}
inline void save(const Setup& s, const std::string& folder = "") {
    if (!s.valid()) return;
    if (FILE* f = std::fopen((folder+setupFile).c_str(),"wb")) {
        std::fprintf(f,"%s\n",s.encode().c_str());
        std::fclose(f);
    }
}

void install();
bool active();
bool loading();        // walking the stock menus into or out of the range
uint32_t menuTarget(); // what the main menu's dialog call goes to
// Co-op practice. The host picks the setup, every PC runs with it and all of them share one hit feed.
bool lan();
const Setup& next(); // the setup on the panel
bool beginLan(const Setup& s, bool host);
void endLan();
struct Line { uint32_t kind = 0; char text[224]{}; }; // kind: 0 no damage, 1 damaged, 2 destroyed, 3 event
void hear(const Line& line);  // from another PC
void follow(const Setup& s);  // the host changed protection, ammunition or fire
void openPanel();
void finish();   // host: end the exercise for everyone
void testLive(); // LAN check: the host turns target protection off
bool levelIraqRange();
bool prepareBunkerDrill(void* vehicle);
// Sound of an MG bunker, in campaign battles too.
void nestShot(uint32_t shooter, int weapon);
void bunkerHit(unsigned round,uint32_t shelter);
void strikeBunker(uint32_t shelter,int ammo,unsigned round); // what the hit does, on the host in co-op
bool automated();
bool captureFrame();
void shot(uint32_t shooter, uint32_t projectile, int weapon);
bool holdFire(const void* vehicle, bool arc = true);
void ordered(unsigned order); // the player gave his platoon an order
void onFrame();
void driveInput(int scan,bool dispatched);
struct Anchor { float x, y, distance; };
using Project = bool (*)(float x, float y, float z, Anchor&);
void collectLabels(Project project);
void draw(bool menu, int width, int height);
void menuItem();
const char* battleOverride();
// Swap a platoon row to the exercise roster while the battle file spawns it.
bool beginSpawn(int platoon);
void endSpawn(uint32_t group);
struct Hit {
    uint32_t vehicle, owner, projectile;
    int weapon, zone = -1, score = 0;
    bool splash, protectedHit = false;
    Outcome result{};
    damage::Impact detail{};
    Hit* previous = nullptr;
};
Hit* currentHit();
bool protectedVehicle(uint32_t id);
bool protectsTargets();
// On the range the campaign tactics are only for the forces with campaign orders. True for every unit in a battle.
bool tactics();                   // some force has them
bool tactical(uint32_t vehicle);
bool attacks(uint32_t vehicle);   // on the range, and told to attack
void damageEvent(uint32_t p,const char* event,uint32_t projectile);
void beginHit(Hit& event);
bool endHit(Hit& event, bool dead, uint32_t newBits);
} // namespace m1::range
