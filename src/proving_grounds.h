#pragma once
#include "vehicle_damage.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace m1::range {
// IDs from v1.2 platoon and unit tables. Use the real platoon for the role,
// side and orders. The range limits its membership while building the battle.
struct Enemy { const char* name; int platoon, unit; };
inline constexpr Enemy enemies[] = {
    {"BTR-90",51,34}, {"ZSU-23/4 (moving)",56,41}, {"BMP-2",45,32}, {"BMP-3",43,31},
    {"T-72B1",39,29}, {"T-80U",37,28}, {"T-90E",35,27}, {"2S6",55,40},
    {"BTR-80",53,35}, {"BMP-1",47,33}, {"T-72 target (unarmed)",103,88},
    {"BRDM-2",60,39}, {"BRDM-3 TD (AT-5)",57,38}, {"ZSU-23/4 (stationary)",56,41}
};
struct Site { const char* name; const char* world; int x, z; };
inline constexpr Site sites[] = {
    {"Iraq / open desert","iraq",1140,1485}, {"Poland / training ridge","poland",210,1625},
    {"NTC / desert","ntc",1365,1485}
};
struct Sky { const char* name; int hour, preset; };
inline constexpr Sky skies[] = {
    {"Midday",12,0}, {"Overcast",12,4}, {"Dawn",6,6}, {"Dusk",18,7},
    {"Twilight",20,8}, {"Night",23,10}, {"Sandstorm",12,11}
};
struct Setup {
    int enemy = 0, count = 1, site = 0, sky = 0, distance = 12, bearing = 0;
    bool protect = true, targets = true, unlimited = true, returnFire = true;
    bool maneuver = false;
    bool split() const { return maneuver && ((enemy>=4 && enemy<=6) || enemy==0); }
    bool valid() const {
        return unsigned(enemy) < sizeof(enemies)/sizeof(*enemies) && count >= 1 && count <= 4 &&
               unsigned(site) < sizeof(sites)/sizeof(*sites) && unsigned(sky) < (site == 0 ? 7u : 6u) &&
               distance >= 1 && distance <= 60 && bearing >= 0 && bearing < 360;
    }
    std::string encode() const {
        char buf[128];
        std::snprintf(buf, sizeof buf, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
                      enemy,count,site,sky,distance,bearing,protect,targets,unlimited,returnFire);
        return std::string(buf)+(maneuver ? ",1" : "");
    }
    bool decode(const char* text) {
        Setup s;
        int a,b,c,d;
        if (std::sscanf(text, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", &s.enemy,&s.count,&s.site,&s.sky,
                        &s.distance,&s.bearing,&a,&b,&c,&d) != 10 || !s.valid()) return false;
        s.protect = a; s.targets = b; s.unlimited = c; s.returnFire = d;
        s.maneuver = s.encode()+",1" == text;
        if (s.encode() != text) return false;
        *this = s;
        return true;
    }
    std::string battle(bool aiGunner = false,int ally = 0) const {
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
            "PLATOON: 104 %d %d 0 6 %d %d 1 2\r\nORDER_HALT:\r\n%s\r\n",
            map.world,map.x,map.z,light.hour,light.preset,ox,oz,ox,oz,
            aiGunner ? "ORDER_FIRE:" : "ORDER_HOLDFIRE:");
        std::string text=buf;
        if (ally) {
            std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 12\r\nORDER_HALT:\r\nORDER_FIRE:\r\n",
                          ally,map.x,map.z,(360-bearing)%360,map.x,map.z);
            text+=buf;
        }
        // Give each independent element its own stock order. The first
        // destination is in PLATOON, subsequent destinations in ADDWAYPT.
        int elements=split()?count:1;
        auto cell=[](double n){ return int(std::lround(n)); };
        double c=std::cos(angle),s=std::sin(angle);
        for (int i=0;i<elements;i++) {
            int side=i%2 ? 1 : -1;
            int offset=side*((i+1)/2);
            // Keep adjacent spawns distinct even on diagonal bearings.
            double spread=offset/std::max(std::abs(c),std::abs(s));
            int px=x+cell(spread*c),pz=z+cell(spread*s);
            bool carrier=enemy==0 && maneuver;
            bool moving=enemy==1 || carrier || i>=(elements==4?2:1);
            int span=std::clamp(distance/2,2,6);
            int lateral=enemy==1 ? span : side*span;
            int depth=carrier ? 2 : enemy==1 ? 0 : -std::min(2,distance/4);
            int dx=moving?cell(lateral*c+depth*s):0;
            int dz=moving?cell(lateral*s-depth*c):0;
            std::snprintf(buf,sizeof buf,"PLATOON: %d %d %d %d 6 %d %d 1 1\r\n",
                          e.platoon,px,pz,(540-bearing)%360,px+dx,pz+dz);
            text+=buf;
            if (enemy==1) {
                std::snprintf(buf,sizeof buf,"ADDWAYPT: %d %d\r\nADDWAYPT: %d %d\r\nADDWAYPT: %d %d\r\n",
                              px-dx,pz-dz,px+dx,pz+dz,px-dx,pz-dz);
                text+=buf;
            }
            if (!moving) text+="ORDER_HALT:\r\n";
            else {
                text+="ORDER_MODE_WAYPT:\r\n";
                text+=enemy==1 ? "ORDER_TRVL_ASSAULT:\r\n" : "ORDER_TRVL_BYPASS:\r\n";
                text+="ORDER_ADV_MED:\r\n";
            }
            text+="ORDER_FIRE:\r\n";
        }
        std::snprintf(buf,sizeof buf,
            "BRIEFING:\r\nProving Grounds - %s\r\n%d x %s at about %d m, bearing %03d degrees.\r\n"
            "F12 opens range controls and the impact log.\r\n",light.name,count,e.name,distance*100,bearing);
        text+=buf;
        return text;
    }
};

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

void install();
bool active();
bool automated();
bool captureFrame();
void shot(uint32_t shooter, uint32_t projectile, int weapon);
bool holdFire(const void* vehicle);
void onFrame();
void driveInput(int scan,bool dispatched);
struct Anchor { float x, y, distance; };
using Project = bool (*)(float x, float y, float z, Anchor&);
void collectLabels(Project project);
void draw(bool menu, int width, int height);
void menuItem();
const char* battleOverride();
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
void damageEvent(uint32_t p,const char* event,uint32_t projectile);
void beginHit(Hit& event);
bool endHit(Hit& event, bool dead, uint32_t newBits);
} // namespace m1::range
