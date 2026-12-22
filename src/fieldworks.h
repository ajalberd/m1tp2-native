#pragma once
#include "foliage_mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace m1::fieldworks {
using plants::Vec;

// Plan coordinates in metres. Angle is clockwise from map east (+X toward +Z).
enum class Kind { Trench, Net, Revetment };
struct Placement {
    Kind kind;
    float x,z,dx,dz,length;
    uint32_t revealed=0;    // net: spotted until this tick after firing
    bool fired=false;
    // Local u runs along the placement, v to its right hand in plan.
    Vec local(Vec p) const {
        float a=p.x-x,b=p.z-z;
        return {a*dx+b*dz,p.y,b*dx-a*dz};
    }
    bool under(Vec p) const {
        auto q=local(p);
        return kind==Kind::Net && std::abs(q.x)<=6 && std::abs(q.z)<=4;
    }
    // A unit manning this position fires over its own bank.
    bool mans(Vec p) const {
        auto q=local(p);
        return kind==Kind::Trench?std::abs(q.x)<=length*.5f+2 && std::abs(q.z)<=8:
               kind==Kind::Revetment && q.x>=-9 && q.x<=8 && std::abs(q.z)<=6;
    }
};
inline std::vector<Placement> active;  // current battle
inline size_t fromMap=0;               // the first ones come from the map file
inline uint32_t loads=0;               // counts the worlds loaded
constexpr float concealRange=800;      // nets fail inside this distance
constexpr unsigned revealTicks=1500;   // and for 15 s after a shot

inline bool reveal(float x,float z,uint32_t now) {
    bool any=false;
    for (auto& p:active) if (p.under({x,0,z})) { p.revealed=now+revealTicks; p.fired=any=true; }
    return any;
}

struct Knot { float at,height; };
// Trench section across v, and revetment section outward from the fighting bay.
inline constexpr Knot trenchCross[]={{-3,-.12f},{-1.45f,.84f},{-1,.86f},{-.75f,.07f},
                                     {.75f,.07f},{1,1.26f},{1.66f,1.28f},{3.7f,-.12f}};
inline constexpr Knot bermCross[]={{0,-.05f},{.65f,1.3f},{1.5f,1.4f},{4.2f,-.12f}};
constexpr float bayRear=-7.5f,bayFront=5,bayHalf=3; // open to the rear
inline float bermTaper(float u) { return std::clamp((u-bayRear)/3,0.f,1.f); }

// Height of dug earth above the terrain, below zero where there is none.
inline float soil(const Placement& p,float u,float v) {
    auto rise=[](const auto& knots,float at) {
        for (size_t i=1;i<std::size(knots);i++) if (at<=knots[i].at && at>=knots[i-1].at) {
            auto a=knots[i-1],b=knots[i];
            return a.height+(b.height-a.height)*(at-a.at)/(b.at-a.at);
        }
        return -1.f;
    };
    if (p.kind==Kind::Trench) return std::abs(u)<=p.length*.5f?rise(trenchCross,v):-1.f;
    if (p.kind==Kind::Net || u<bayRear) return -1;
    float h=rise(bermCross,std::max(std::abs(v)-bayHalf,u-bayFront));
    return h>0?h*bermTaper(u):h;
}

// First point where a round enters the bank. Rounds leaving the sheltered
// floor pass, so occupants can fire over their own parapet.
template<class Ground>
bool blocks(const Placement& p,Vec from,Vec to,Ground ground,float& entry) {
    if (p.kind==Kind::Net) return false;
    Vec a=p.local(from),b=p.local(to);
    bool trench=p.kind==Kind::Trench;
    float lo=0,hi=1;
    auto slab=[&](float x,float y,float low,float high) {
        if (x==y) return x>=low && x<=high;
        float s=(low-x)/(y-x),t=(high-x)/(y-x);
        lo=std::max(lo,std::min(s,t));
        hi=std::min(hi,std::max(s,t));
        return lo<=hi;
    };
    float half=p.length*.5f;
    if (!(trench?slab(a.x,b.x,-half,half):slab(a.x,b.x,bayRear,bayFront+4.2f)) ||
        !(trench?slab(a.z,b.z,-3,3.7f):slab(a.z,b.z,-bayHalf-4.2f,bayHalf+4.2f))) return false;
    if (lo==0) {
        bool floor=trench?std::abs(a.z)<=1:std::abs(a.z)<=bayHalf && a.x<=bayFront;
        if (floor && from.y-ground(from.x,from.z)<2.6f) return false;
    }
    auto at=[](float x,float y,float t) { return x+(y-x)*t; };
    float dx=b.x-a.x,dy=b.y-a.y,dz=b.z-a.z;
    float len=std::sqrt(dx*dx+dy*dy+dz*dz)*(hi-lo);
    int n=std::clamp(int(std::ceil(len/.25f)),1,2400);
    bool buried=lo==0; // a muzzle already in the bank must first clear it
    for (int i=0;i<=n;i++) {
        float t=lo+(hi-lo)*i/n;
        float height=at(from.y,to.y,t)-ground(at(from.x,to.x,t),at(from.z,to.z,t));
        if (height>soil(p,at(a.x,b.x,t),at(a.z,b.z,t))) buried=false;
        else if (!buried) { entry=t; return true; }
    }
    return false;
}

// Men on the trench floor only suffer bursts close by or straight above.
inline bool shelters(Vec man,Vec burst) {
    for (const auto& p:active) {
        auto q=p.local(man);
        if (p.kind!=Kind::Trench || std::abs(q.x)>p.length*.5f || std::abs(q.z)>2.5f) continue;
        return std::hypot(man.x-burst.x,man.z-burst.z)>3;
    }
    return false;
}

inline bool conceals(const Placement& p,Vec from,Vec to,uint32_t now) {
    if (!p.under(to) || p.under(from) || (p.fired && int32_t(p.revealed-now)>0)) return false;
    return std::hypot(from.x-to.x,from.z-to.z)>concealRange;
}

inline std::vector<Placement> load(const std::string& path,float x0,float z0,float span) {
    std::vector<Placement> out;
    if (path.empty()) return out;
    FILE* f=std::fopen(path.c_str(),"r");
    if (!f) return out;
    char line[160],extra;
    while (std::fgets(line,sizeof line,f)) {
        int x,z,a,b;
        auto valid=[](int v){return v>=0 && v<=192000;};
        Placement p{};
        if (std::sscanf(line,"TRENCH %d %d %d %d %c",&x,&z,&a,&b,&extra)==4 &&
            valid(x) && valid(z) && valid(a) && valid(b)) {
            float len=std::hypot(float(a-x),float(b-z));
            if (len<4 || len>500) continue;
            p={Kind::Trench,(x+a)*.5f,(z+b)*.5f,(a-x)/len,(b-z)/len,len};
        } else if (std::sscanf(line,"NET %d %d %d %c",&x,&z,&a,&extra)==3 &&
                   valid(x) && valid(z) && a>=0 && a<360) {
            float yaw=a*.01745329252f;
            p={Kind::Net,float(x),float(z),std::cos(yaw),std::sin(yaw),12.f};
        } else if (std::sscanf(line,"REVET %d %d %d %c",&x,&z,&a,&extra)==3 &&
                   valid(x) && valid(z) && a>=0 && a<360) {
            float yaw=a*.01745329252f;
            p={Kind::Revetment,float(x),float(z),std::cos(yaw),std::sin(yaw),18.f};
        } else continue;
        float r=p.length*.5f+5;
        if (p.x+r>=x0 && p.x-r<=x0+span && p.z+r>=z0 && p.z-r<=z0+span) out.push_back(p);
    }
    std::fclose(f);
    return out;
}

template<class Batch,class Ground>
void mesh(const Placement& p,Batch& out,Ground ground,bool close,bool desert,bool thermal,bool night) {
    auto pos=[&](float u,float v,float h) {
        float x=p.x+u*p.dx-v*p.dz, z=p.z+u*p.dz+v*p.dx;
        return Vec{x,ground(x,z)+h,z};
    };
    auto quad=[&](Vec a,Vec b,Vec c,Vec d,Vec col,float light=1.f) {
        if (thermal) col={.26f,.26f,.26f};
        else if (night) light*=.46f;
        Vec tint{col.x*light,col.y*light,col.z*light};
        for (auto v:{a,b,c,a,c,d}) out.push_back({v,tint});
    };
    const Vec dirt=desert?Vec{.61f,.545f,.44f}:Vec{.37f,.31f,.22f};
    const Vec wood{.35f,.295f,.235f};
    // Faceted piles of loose spoil and staggered sandbags.
    auto mound=[&](float center,float across,float y,float width,float depth,float height,Vec col) {
        auto ring=[&](int corner,bool upper) {
            float k=upper?.65f:1.f;
            return pos(center+(corner<2?width:-width)*k,
                       across+(corner==0 || corner==3?depth:-depth)*k,y+(upper?height:0));
        };
        for (int j=0;j<4;j++)
            quad(ring(j,false),ring((j+1)%4,false),ring((j+1)%4,true),ring(j,true),col,.69f+j*.08f);
        quad(ring(0,true),ring(1,true),ring(2,true),ring(3,true),col,1.07f);
    };
    // Irregular heap of dumped spoil.
    auto heap=[&](float center,float across,float radius,float height,int seed) {
        auto rim=[&](int i,bool upper) {
            i%=7;
            float a=i*.8976f+seed,r=radius*(.78f+.44f*float((i*11+seed*5)%8)/7)*(upper?.5f:1.f);
            return pos(center+std::cos(a)*r*1.3f,across+std::sin(a)*r,upper?height*(.68f+.07f*((i+seed)%4)):-.14f);
        };
        auto peak=pos(center+.12f*radius,across,height);
        for (int i=0;i<7;i++) {
            float light=.80f+.12f*std::sin(i*.8976f+seed);
            quad(rim(i,false),rim(i+1,false),rim(i+1,true),rim(i,true),dirt,light);
            quad(rim(i,true),rim(i+1,true),peak,peak,dirt,light+.17f);
        }
    };
    const Vec bag{.61f,.565f,.455f};
    if (p.kind==Kind::Revetment) {
        // Three mitred berms around a vehicle bay, tapering at the open rear.
        auto corner=[](int k,float d) {
            return Vec{k==1 || k==2?bayFront+d:bayRear,0,(k<2?-1:1)*(bayHalf+d)};
        };
        constexpr float shade[]={.5f,1.08f,.86f};
        for (int e=0;e<3;e++) {
            int n=close?(e==1?6:9):3;
            for (int i=0;i<n;i++) for (int j=0;j<3;j++) {
                auto edge=[&](int step,int k) {
                    auto a=corner(e,bermCross[k].at),b=corner(e+1,bermCross[k].at);
                    float t=float(step)/n,u=a.x+(b.x-a.x)*t,h=bermCross[k].height;
                    if (h>0) h*=bermTaper(u);
                    if (close && step && step<n && (k==1 || k==2)) h+=.022f*((step*17+e*5)%7-3)*bermTaper(u);
                    return pos(u,a.z+(b.z-a.z)*t,h);
                };
                quad(edge(i,j),edge(i+1,j),edge(i+1,j+1),edge(i,j+1),dirt,
                     shade[j]*(e==1?1.f:e?.9f:.94f)*(1-.03f*((i*5+e)%4)));
            }
        }
        if (!close) return;
        for (int i=-4;i<=4;i++) if (i<-1 || i>1) // leave the gun line clear
            mound(bayFront+1.05f,i*.62f,1.3f,.24f,.3f,.27f+.03f*((i+4)%3),bag);
        for (int i=0;i<16;i++) {
            float along=float(i*7%16)/16,scatter=float((i*29+7)%31)/31;
            int side=i%3-1;
            float u=side?bayRear+2+along*13:bayFront+3.5f+scatter;
            float v=side?side*(bayHalf+3.4f+scatter):(along-.5f)*11;
            heap(u,v,.45f+.55f*scatter,.2f+.35f*scatter,i);
        }
        // Vehicle tracks worn into the bay floor.
        for (float side:{-1.4f,1.4f}) for (int i=0;i<12;i++)
            quad(pos(bayRear-3+i,side-.28f,.05f),pos(bayRear-2.3f+i,side-.28f,.05f),
                 pos(bayRear-2.3f+i,side+.28f,.05f),pos(bayRear-3+i,side+.28f,.05f),dirt,.62f);
        return;
    }
    if (p.kind==Kind::Trench) {
        // Joined sections follow both terrain triangles. The floor sits just
        // above the stock heightfield, with a higher forward parapet.
        int n=int(std::ceil(p.length/(close?2.f:8.f)));
        constexpr float shade[]={.8f,1,.41f,.25f,.52f,1.08f,.85f};
        for (int i=0;i<n;i++) {
            float u=p.length*(float(i)/n-.5f),v=p.length*(float(i+1)/n-.5f);
            for (int j=0;j<7;j++) {
                auto edge=[&](float along,int k) {
                    int section=along==u?i:i+1;
                    float wobble=.032f*((section*17)%9-4);
                    float offset=(k==0 || k==7)?wobble*4:0.f;
                    float rise=(k==1 || k==2 || k==5 || k==6)?wobble:0.f;
                    return pos(along,trenchCross[k].at+offset,trenchCross[k].height+rise);
                };
                quad(edge(u,j),edge(v,j),edge(v,j+1),edge(u,j+1),dirt,shade[j]*(1-.034f*(i%3)));
            }
            if (!close) continue;
            float scatter=float((i*37+19)%83)/83.f;
            if (i%7!=3) heap((u+v)*.5f,2.9f+.6f*scatter,.6f+.7f*scatter,.35f+.6f*scatter,i);
            if (i%5==1) heap(u,-2.6f-.3f*scatter,.5f+.4f*scatter,.3f+.2f*scatter,i+3);
            if (i%6<2) for (int j=0;j<3;j++)
                mound(u+(j+.5f)*(v-u)/3,1.38f,1.12f,(v-u)*.166f,.36f,.42f+.04f*(j%2),bag);
            for (float side:{-1.f,1.f}) {
                float h=side>0?1.3f:.91f;
                quad(pos(u,.74f*side,.04f),pos(u+.14f,.74f*side,.04f),
                     pos(u+.14f,.94f*side,h),pos(u,.94f*side,h),wood);
                for (int j=0;j<3;j++) {
                    float w=side*(.79f+j*.069f),y=.12f+j*(h-.12f)/3;
                    quad(pos(u,w,y),pos(v,w,y),pos(v,w+.068f*side,y+(h-.12f)/3-.04f),
                         pos(u,w+.068f*side,y+(h-.12f)/3-.04f),wood,.73f+j*.1f);
                }
            }
            for (int k=0;k<4;k++) {
                float a=u+(v-u)*k*.25f,b=a+(v-u)*.21f;
                quad(pos(a,-.52f,.095f),pos(b,-.52f,.095f),pos(b,.52f,.095f),pos(a,.52f,.095f),wood,.8f);
            }
        }
        return;
    }

    // Six uprights, tied corners and two sagging spans. Omitted cells leave
    // real sight holes through the mesh without requiring sorted transparency.
    const Vec dry[]={{.45f,.42f,.32f},{.57f,.525f,.41f},{.36f,.345f,.26f},{.65f,.585f,.465f}};
    const Vec green[]={{.33f,.35f,.23f},{.43f,.42f,.28f},{.24f,.27f,.17f},{.33f,.35f,.23f}};
    const auto& cloth=desert?dry:green;
    auto canopy=[&](float u,float v) {
        float a=std::abs(u)/6.f,b=v/4.f;
        return pos(u,v,3.8f-.76f*a-.94f*a*(1-a)-.5f*(1-b*b));
    };
    for (float u:{-6.f,0.f,6.f}) for (float v:{-4.f,4.f}) {
        auto top=canopy(u,v);
        auto foot=pos(u,v,-.16f);
        for (int axis=0;axis<2;axis++) {
            Vec shift=axis?Vec{.07f,0,0}:Vec{0,0,.07f};
            auto move=[&](Vec a,float k){return Vec{a.x+k*shift.x,a.y,a.z+k*shift.z};};
            quad(move(foot,-1),move(foot,1),move(top,1),move(top,-1),wood);
            if (close && u!=0) {
                auto stake=pos(u*1.27f,v*1.32f,0);
                quad(move(stake,-.23f),move(stake,.23f),move(top,.23f),move(top,-.23f),wood);
            }
        }
    }
    int n=close?24:6, m=close?16:4;
    for (int i=0;i<n;i++) for (int j=0;j<m;j++) {
        int k=(i*31+j*13+i*j*17)%97;
        if (close && k%8==3 && i && j && i<n-1 && j<m-1) continue;
        float u=12.f*i/n-6,v=8.f*j/m-4;
        float a=u+12.f/n,b=v+8.f/m;
        auto color=cloth[(i/3+j/2+k/41)%4];
        quad(canopy(u,v),canopy(a,v),canopy(a,b),canopy(u,b),color,.95f-.04f*(k%4));
        if (!close || k%4==0) continue;
        for (float side:{-4.f,4.f}) if (v==side || b==side) {
            Vec l=canopy(u,side),r=canopy(a,side),ll=l,rr=r;
            ll.y-=.44f+.1f*(k%6); rr.y-=.42f+.1f*(k%5);
            quad(l,r,rr,ll,color,.76f);
        }
    }
}
} // namespace m1::fieldworks
