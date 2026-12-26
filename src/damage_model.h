#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace m1::damage {
// All values are game balance parameters in native score units and 100 Hz ticks.
inline int chance(int score, int low, int high) {
    return std::clamp((score-low)*100/(high-low),0,100);
}
inline int band(int score, int roll) {
    if (roll < chance(score,88,112)) return std::max(101,score);
    if (roll < chance(score,70,90)) return std::clamp(score,81,100);
    return std::min(score,80);
}
inline float kinetic(int nearPower,int farPower,int start,int end,int travel) {
    if (end <= start || nearPower <= farPower) return float(nearPower);
    float t = std::max(0.f,float(travel-start)/(end-start));
    // Preserve both table anchors and continue with a positive, decaying tail.
    float loss = float(nearPower-farPower);
    if (t <= 1) return nearPower-loss*t;
    return farPower > 0 ? farPower/(1.f+(t-1.f)*loss/farPower) : 0.f;
}
inline float aspect(uint32_t rel,int zone) {
    if (zone == 6) return 1.f; // top attack
    float c = std::cos(float(rel)*(6.28318530718f/4294967296.f));
    float oblique = (zone%3 == 1) ? c*c : 1.f-c*c;
    return 1.f-.32f*std::clamp(oblique,0.f,.75f);
}
inline int rejection(int base, int spent) {
    return base*(4-std::clamp(spent,0,4))/4;
}
inline int lethalChance(int base,int score) {
    return base*(45+chance(score,88,170)*55/100)/100;
}
inline int crewChance(int base,int zone,int slot) {
    // The native loop visits +20 through +2c. The last two are turret stations.
    int weight = zone>=3 ? (slot>=2 ? 95 : 40) : (slot>=2 ? 45 : 90);
    if (zone==2) weight=35;
    return base*weight/100;
}
enum class Fire : uint8_t { None, Contained, Evacuate, BurnOut, CookOff };
// A through-shot in a lightly armored vehicle still applies the native
// component mask. Less energy stays inside than with a bursting round.
enum class Effect { Normal, Through, Chemical, Multipurpose };
inline Effect effect(int weapon,int frontArmor,int faceArmor) {
    if (frontArmor>120 || faceArmor>120) return Effect::Normal;
    switch (weapon) {
        case 22: case 26: case 38: case 39: return Effect::Through;
        case 23: case 27: case 40: case 43: return Effect::Chemical;
        case 24: return Effect::Multipurpose;
        default: return Effect::Normal;
    }
}
// 120 and 125 mm main gun rounds.
inline constexpr bool tankRound(int weapon) {
    return (weapon>=22 && weapon<=27) || (weapon>=38 && weapon<=40) || weapon==43;
}
// Thin vehicles that carry missiles, rockets, ammunition or fuel by unit role:
// missile carriers, air defense, rocket launchers and trucks. A shaped charge
// inside one sets off the load. Sabot can still pass straight through.
inline constexpr bool volatileLoad(int role,int frontArmor,int shapedCharge) {
    return (role==26 || role==31 || role==46 || role==51) && frontArmor<=120 && shapedCharge>=250;
}
inline int postPenetration(int chance,Effect type) {
    return chance*(type==Effect::Through ? 68 : type==Effect::Chemical ? 95 : 100)/100;
}
inline int crewRisk(int base,int zone,int slot,Effect type) {
    int risk=crewChance(base,zone,slot);
    return std::min(95,risk*(type==Effect::Through ? 60 : type==Effect::Multipurpose ? 115 : 100)/100);
}
inline int crewCount(unsigned mask) {
    int n=0;
    for (unsigned bit=1;bit<=8;bit<<=1) n+=!!(mask&bit);
    return n;
}
struct Response {
    int experience=1, wear=0, strikes=0;
    unsigned systems=0, crew=15;
    bool armed=true;
    int strain() const {
        bool gun=armed && (crew&12) && !(systems&64);
        return 6*(4-crewCount(crew)) + 5*!!(systems&3) + 8*!gun +
               4*std::min(strikes,3) + 3*wear - 5*(experience-1);
    }
};
// The native lethal roll is still decisive for catastrophic hits. Only
// potentially survivable fires get a suppression and evacuation decision.
inline Fire ignition(bool lethal,int zone,bool loaded,bool exposed,int roll,Effect type) {
    bool rack=zone==1 || zone>=3;
    if (lethal) {
        if (loaded && rack && roll<(exposed ? 38 : type==Effect::Through ? 5 : 13))
            return Fire::CookOff;
        return roll<55 ? Fire::BurnOut : Fire::None;
    }
    int chance=(zone==2 ? 35 : rack ? 18 : 8);
    if (type==Effect::Through) chance/=2;
    if (type==Effect::Multipurpose) chance+=5;
    return roll<chance ? Fire::Contained : Fire::None;
}
inline Fire respond(Fire fire,const Response& r,int roll) {
    if (fire==Fire::None || fire==Fire::CookOff) return fire;
    if (!r.crew) return Fire::BurnOut;
    int strain=r.strain();
    if (fire==Fire::Contained)
        return roll<std::clamp(3+strain,1,55) ? Fire::Evacuate : Fire::Contained;
    // A serious fire can be contained by a capable crew, or force a bailout.
    int suppress=std::clamp(15-strain/2,2,24);
    if (roll<suppress) return Fire::Contained;
    return roll<suppress+std::clamp(13+strain,4,65) ? Fire::Evacuate : Fire::BurnOut;
}
// Front/rear split left/right. Each side has independent forward and aft
// panels. Use the impact offset in the hull or turret's own coordinate frame.
inline int panel(int zone,uint32_t yaw,int dx,int dz) {
    float a=yaw*(6.28318530718f/4294967296.f);
    float lateral=dx*std::cos(a)-dz*std::sin(a);
    float aft=dx*std::sin(a)+dz*std::cos(a);
    return (lateral>=0) + ((zone==6 || zone%3==1) && aft>=0 ? 2 : 0);
}
struct Panels {
    uint8_t spent[7][4]{};
    void stop(int zone,int index) {
        auto& count=spent[zone][index];
        count=uint8_t(std::min(4,count+2));
    }
};
struct Burn {
    Fire kind{};
    uint32_t start{}, duration{};
    int zone{};
    bool active() const { return kind != Fire::None; }
    void ignite(Fire next,uint32_t now,int hitZone,unsigned variation) {
        if (next<=kind) return; // repeated hits cannot reset or postpone the deadline
        unsigned ticks = (next==Fire::Contained ? 700 : next==Fire::Evacuate ? 400 : 850) + variation%501;
        if (active()) ticks=std::min(ticks, duration-std::min(duration,now-start));
        *this={next,now,ticks,hitZone};
    }
    float intensity(uint32_t now) const {
        if (!active() || !duration) return 0;
        float t=std::min(1.f,float(now-start)/duration);
        if (kind==Fire::Contained) return .42f+.4f*std::min(t*3.f,1.f)-.72f*t*t;
        return .45f+.55f*t;
    }
    bool due(uint32_t now) const { return active() && now-start>=duration; }
};
constexpr int compartment(int zone) { return zone>=3 ? 2 : zone==2 ? 1 : 0; }
struct Wear {
    uint8_t era[7]{}; // legacy repair-file layout. ERA panels reset each battle.
    uint8_t heat[3]{}; // suppression wear in hull, engine bay and turret
    void damage(int zone,bool fire) {
        auto& level=heat[compartment(zone)];
        level=uint8_t(std::min(3,level+(fire?2:1)));
    }
    bool pending() const { return heat[0] || heat[1] || heat[2]; }
    void repair(int work) {
        for (auto& level:heat) level=uint8_t(std::max(0,int(level)-work));
        for (auto& tile:era) tile=uint8_t(std::max(0,int(tile)-work));
    }
    bool valid() const {
        for (auto tile:era) if (tile>4) return false;
        for (auto level:heat) if (level>3) return false;
        return true;
    }
};
inline Wear recover(Wear wear,bool lost,bool abandoned,bool won,int hours) {
    if (lost && !(abandoned && won)) return {}; // replacement
    wear.repair(int(won)+hours/12);
    return wear;
}
// Field track repair duration (100 Hz ticks) when a crew dismounts to re-pin a thrown/minor track.
inline unsigned trackRepairTicks(int crewSurvivors, int experience) {
    int sec = 26 - 4 * std::max(0, experience - 1) + (crewSurvivors <= 2 ? 8 : 0);
    return unsigned(std::clamp(sec, 14, 36)) * 100u;
}
struct Vec3f { float x, y, z; };
// Percent chance that an MPAT airburst this far from an aircraft counts as a hit: certain to 5 m, none from 15 m.
inline int mpatLethality(float metres) { return int(std::clamp((15.f - metres) * 10.f, 0.f, 100.f)); }
// Swept segment A->B closest-point proximity check against airborne target T (all in meters).
// Returns true iff CPA is at least `armDist` from launch origin O and within `radius` of T.
inline bool proximityCpa(Vec3f o, Vec3f a, Vec3f b, Vec3f t,
                         float armDist, float radius, Vec3f& outCpa) {
    float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    float len2 = dx * dx + dy * dy + dz * dz;
    float u = (len2 > 1e-4f)
        ? std::clamp(((t.x - a.x) * dx + (t.y - a.y) * dy + (t.z - a.z) * dz) / len2, 0.f, 1.f)
        : 0.f;
    Vec3f c{a.x + u * dx, a.y + u * dy, a.z + u * dz};
    float fx = c.x - o.x, fy = c.y - o.y, fz = c.z - o.z;
    if (fx * fx + fy * fy + fz * fz < armDist * armDist) return false;
    float rx = c.x - t.x, ry = c.y - t.y, rz = c.z - t.z;
    if (rx * rx + ry * ry + rz * rz > radius * radius) return false;
    outCpa = c;
    return true;
}
struct Repairs {
    uint32_t magic=0x314d4445, campaign{};
    int wins{},losses{},hours{};
    Wear tank[4]{};
    // Hours toward the next repair step for tanks that stayed behind.
    // Appended in the deployment update. Older files end before this.
    uint8_t rest[4]{};
    // Hours until a new tank replaces a destroyed one. 0: the tank is there. Older files end before this.
    uint8_t wait[4]{};
    static constexpr int replacement = 24;
    // Hours by campaign difficulty: 0 Hard, 1 Medium, 2 Easy.
    static constexpr int newTankHours(int difficulty) { return difficulty>=2 ? 0 : difficulty==1 ? 12 : replacement; }
    bool matches(uint32_t key,int w,int l,int h) const {
        if (magic!=0x314d4445 || campaign!=key || !key || w+l==0 ||
            w!=wins || l!=losses || h<hours || hours<0) return false;
        for (auto& t:tank) if (!t.valid()) return false;
        for (auto h:rest) if (h>=12) return false;
        for (auto h:wait) if (h>replacement) return false;
        return true;
    }
    static constexpr size_t legacySize() { return offsetof(Repairs,rest); }
    static constexpr size_t olderSize() { return offsetof(Repairs,wait); }
    uint8_t waiting(int slot,int now) const { return uint8_t(std::max(0,int(wait[slot])-std::max(0,now-hours))); }
    unsigned missing() const {
        unsigned mask=0;
        for (int s=0;s<4;s++) if (wait[s]) mask|=1u<<s;
        return mask;
    }
    // The first new tank comes at once if there is none left at all.
    void keepOne() { if (missing()==15) wait[0]=0; }
    // A tank left out of the battle keeps repairing on the campaign clock.
    Wear rested(int slot,int now,uint8_t& carry) const {
        Wear w=tank[slot];
        int h=std::max(0,now-hours)+rest[slot];
        w.repair(h/12);
        carry=uint8_t(h%12);
        return w;
    }
};

// One record per campaign, the latest first. Older files hold a single one, in any of its sizes.
struct RepairStore {
    static constexpr int capacity = 8;
    Repairs slot[capacity]{};
    int used=0;
    bool read(const char* path) {
        *this={};
        FILE* f=std::fopen(path,"rb");
        if (!f) return false;
        uint8_t data[capacity*sizeof(Repairs)+1];
        const size_t got=std::fread(data,1,sizeof data,f);
        std::fclose(f);
        if (got==Repairs::legacySize() || got==Repairs::olderSize()) used=1;
        else if (got && got<sizeof data && got%sizeof(Repairs)==0) used=int(got/sizeof(Repairs));
        else return false;
        std::memcpy(static_cast<void*>(slot),data,got);
        return true;
    }
    const Repairs* find(uint32_t campaign) const {
        for (int i=0;i<used;i++) if (slot[i].campaign==campaign) return &slot[i];
        return nullptr;
    }
    void put(const Repairs& r) {
        int at=0;
        while (at<used && slot[at].campaign!=r.campaign) ++at;
        if (at==used) { if (used<capacity) ++used; else --at; } // the oldest makes room
        for (;at>0;--at) slot[at]=slot[at-1];
        slot[0]=r;
    }
    bool write(FILE* f) const { return std::fwrite(slot,sizeof(Repairs),size_t(used),f)==size_t(used); }
};
} // namespace m1::damage
