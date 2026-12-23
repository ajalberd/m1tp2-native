#pragma once
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace m1::crew {
// Personnel records are 54 bytes, with four records per 236-byte tank.
// Stock debrief 0x40f092 copies TD+2c,28,24,20 in this order.
enum Role { Commander, Gunner, Driver, Loader };
inline constexpr int seat(int role) { return 0x2c-4*role; }
inline constexpr int offset(int tank,int role) { return 0x58+236*tank+54*role; }
inline constexpr int position(int tank,int role) {
    constexpr int command[]={1,3,4,2};
    return role ? 1+4*role+tank : command[tank];
}
struct Member {
    char name[32];
    uint8_t portrait[4], medals[6], identity[4], post, award, advancement, practice,
            specialty, rating, rank, status;
    bool valid(int tank,int role) const {
        return post==position(tank,role) && rank>=1 && rank<=10 && status<=3 &&
               award<=10 && advancement<=10 && practice<=50 && rating<=90 &&
               std::memchr(name,0,sizeof name);
    }
    bool same(const Member& b) const {
        return post==b.post && !std::memcmp(name,b.name,sizeof name) &&
               !std::memcmp(identity,b.identity,4) && !std::memcmp(portrait,b.portrait,4);
    }
    int honors() const {
        int n=0;
        for (int k=1;k<=5;k++) n+=medals[k]*k;
        return std::min(6,n);
    }
    int level() const {
        if (status==1) return -1;
        // Replacement flag from the personnel screen. Restrict first deployment.
        return std::min(status==3 ? 1 : 3,rating/20);
    }
    void replacement() {
        // Preserve the native name, billet, rank and award attributes.
        int other=2*(award+advancement);
        practice=std::min({int(practice),12,std::max(0,39-other)});
        rating=other+practice;
    }
    int learn(int bonus) {
        if (status==1 || bonus<=0 || practice>=50) return 0;
        int gain=std::min(bonus,50-practice);
        practice+=gain;
        rating=practice+2*(award+advancement); // original 0x453d40
        return gain;
    }
};
static_assert(sizeof(Member)==54 && offsetof(Member,practice)==0x31 && offsetof(Member,rating)==0x33);

inline int reward(uint8_t* dest,const Member& original,int tank,int role,int bonus) {
    Member m;
    std::memcpy(&m,dest,sizeof m);
    if (!m.valid(tank,role) || !m.same(original) || original.status==1) return 0;
    int gain=m.learn(std::min(bonus,3));
    if (gain) {
        dest[offsetof(Member,practice)]=m.practice;
        dest[offsetof(Member,rating)]=m.rating;
    }
    return gain;
}
struct Performance {
    int contacts{}, hits{}, reloads{}, saves{};
    float distance{};
    bool valid() const {
        auto n=[](int v) { return v>=0 && v<=100000; };
        return n(contacts) && n(hits) && n(reloads) && n(saves) && distance>=0 && distance<=1e7f;
    }
    Performance plus(const Performance& o) const {
        return {contacts+o.contacts,hits+o.hits,reloads+o.reloads,saves+o.saves,distance+o.distance};
    }
    int bonus(int role,bool won) const {
        switch(role) {
            case Commander: return (contacts>0)+(contacts>=3)+(won && contacts>0);
            case Gunner: return (hits>0)+(hits>=3)+(hits>=6);
            case Driver: return (distance>=250)+(distance>=1000)+(distance>=2500);
            default: return (reloads>=2)+(reloads>=5)+(saves>0);
        }
    }
};
struct Skills {
    int commander=1, gunner=1, driver=1, loader=1;
    int morale=0, lead=0;
    int reaction() const { return std::clamp(340-57*commander-33*gunner-5*lead,65,450); }
    float spot() const { return std::clamp(.72f+.09f*commander+.012f*lead,.55f,1.f); }
    float aim() const { return std::max(.08f,1.f-.28f*gunner-.025f*morale); }
    int loadPercent(unsigned variation,bool change) const {
        return std::clamp(114-9*loader+(change?12-3*loader:0)+
                          int(variation%9)-4-morale,78,145);
    }
    // Ease up to a crest that masks the lower hull while leaving
    // the sight above the ground line toward an acquired target.
    bool useCrest(float goal,float rise) const {
        return driver>=2 && goal<=driver*9.f && rise>=.95f && rise<=2.1f;
    }
    int firefighting() const {
        return std::clamp((std::max(0,commander)+std::max(0,loader)+1)/2+
                          (morale>=4)-(loader<0 || commander<0),0,3);
    }
};
inline Skills effective(const Member* members,unsigned living=15) {
    auto grade=[&](int r){return (living & (8u>>r)) ? members[r].level() : -1;};
    int honors=0;
    for (int i=0;i<4;i++) if (grade(i)>=0) honors+=members[i].honors();
    int lead=grade(0)<0 ? 0 : std::min(6,members[0].honors()+int(members[0].rank>=7));
    return {grade(0),grade(1),grade(2),grade(3),std::min(6,(honors+lead+1)/2),lead};
}
void install();
void start();
void frame();
void finish(uint8_t* campaign,bool won,bool kia);
void reset();
void draw(const uint8_t* campaign);
void shot(unsigned id,int weapon);
void hit(unsigned shooter,unsigned target,int weapon);
void fireOut(unsigned id);
bool rosters(Member out[4][4]);                  // host: the crews in this battle
void handOver(unsigned slot); // host: a wingman has left, the AI takes the tank
void hear(unsigned slot,const Performance& p);   // host: what a wingman's crew has done so far
const Skills* skills(unsigned id);
} // namespace m1::crew
