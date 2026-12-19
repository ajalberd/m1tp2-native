// Offline Proving Grounds analysis. Build with the game's damage model header.
#include "../src/damage_model.h"
#include <array>
#include <random>

using namespace m1::damage;
using U=uint32_t;
constexpr int samples=1<<18;
struct Draw {
    unsigned char ce, ke, kill, bandRoll, fire, response, crew[4];
    U bits;
};
static Draw draw(U x,U target,U projectile) {
    U seed=x^target^(projectile*0x9e3779b9u);
    auto game=[&]()->unsigned char {
        x=x*214013u+2531011u;
        return (((x>>16)&255)*100)>>8;
    };
    auto local=[&]()->unsigned char {
        seed=seed*1664525u+1013904223u;
        return (seed>>8)%100;
    };
    Draw d{};
    d.ce=game(); d.ke=game();
    d.bandRoll=local(); d.fire=local(); d.response=local();
    // Marginal equipment checks and penetration rolls start at the same RNG state.
    for (int i=0;i<32;i++) {
        auto r=game();
        if (!i) d.kill=r;
        else if (i<=4) d.crew[i-1]=r;
        if (r<25) d.bits|=1u<<i;
    }
    return d;
}
static Draw draws[samples];
extern "C" __declspec(dllexport) int init() {
    std::mt19937 gen(20261218);
    for (auto& d:draws) {
        U x=gen(), target=0x1000002u+gen()%4, projectile=0x1000007u+gen()%4096;
        d=draw(x,target,projectile);
    }
    return samples;
}
struct Case {
    int blast,ce,ke,ceBlock,keBlock,zone,kill,crew,mask,loaded,exposed;
    int weapon,front,face,experience,strikes,priorBits,liveCrew;
};
struct Hit { int score,effective,immediate,fire,casualties,bits; };
static Hit hit(const Case& c,const Draw& d,int wear=0) {
    int score=std::max(d.ce<c.ceBlock?0:c.ce,d.ke<c.keBlock?0:c.ke);
    bool enhanced=score>c.blast;
    int effect=enhanced ? std::max(c.blast,band(score,d.bandRoll)) : c.blast;
    Hit h{std::max(score,c.blast),effect};
    if (effect<=80) return h;
    if (effect<=100) { h.bits=c.mask&d.bits; return h; }
    auto type=m1::damage::effect(c.weapon,c.front,c.face);
    bool fatal=d.kill<(enhanced?postPenetration(lethalChance(c.kill,score),type):c.kill);
    Fire f=enhanced ? ignition(fatal,c.zone,c.loaded,c.exposed,
                   std::max(0,d.fire-(fatal?0:3*wear)),type) : Fire::None;
    h.immediate=fatal && f==Fire::None;
    h.bits=h.immediate?127:c.mask;
    for (int i=0;i<4;i++)
        if (h.immediate || d.crew[i]<(enhanced?crewRisk(c.crew,c.zone,i,type):c.crew))
            h.casualties|=1<<i;
    const Response crew{c.experience,wear,c.strikes,U(c.priorBits|c.mask),
                        U(c.liveCrew & ~h.casualties),bool(c.loaded)};
    h.fire=int(respond(f,crew,d.response));
    return h;
}
extern "C" __declspec(dllexport) void replay(const Case* c,U seed,U target,U projectile,int wear,Hit* out) {
    *out=hit(*c,draw(seed,target,projectile),wear);
}
extern "C" __declspec(dllexport) void countHits(const Case* c,int* n) {
    for (const auto& d:draws) {
        Hit h=hit(*c,d);
        n[0]+=h.effective<=80;
        n[1]+=h.effective>80 && h.effective<=100;
        n[2]+=h.effective>100;
        n[3]+=h.immediate;
        n[4]+=!!h.fire;
        auto f=Fire(h.fire);
        if ((f==Fire::Contained || f==Fire::Evacuate) && h.casualties==15) f=Fire::BurnOut;
        n[5]+=f==Fire::Contained;
        n[6]+=f==Fire::Evacuate;
        n[7]+=f==Fire::BurnOut;
        n[8]+=f==Fire::CookOff;
        n[9]+=!h.immediate && (f==Fire::None || f==Fire::Contained) && h.bits!=0;
    }
}
// Only the kinetic score varies with travel. High scores share one outcome
// once both penetration and lethality have saturated, unless blast dominates.
extern "C" __declspec(dllexport) void powers(int* w,int* z,int zone,int degrees,int* out) {
    U rel=U((zone%3==1?90:0)+degrees)*(uint64_t(1)<<32)/360;
    float a=aspect(rel,zone);
    out[0]=int(w[5]*100.f/(z[1]+1)*a+.5f);
    for (int i=100;i<=6000;i++)
        out[i]=int(kinetic(w[3],w[4],w[1],w[2],256*i)*100/(z[0]+1)*a+.5f);
}
