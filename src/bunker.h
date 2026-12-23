#pragma once
#include "foliage_mesh.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace m1::bunker {
using plants::Vec;

// What a round does to a shelter. Kinetic penetrators only stun the crew, our coax
// and .50 cal keep heads down while they fire, and autocannon does nothing. Each side has its own ammunition rows.
enum class Effect { None, Suppress, Stun, Breach };
inline Effect effect(int weapon,bool friendly) {
    if (friendly) {
        if (weapon==38 || weapon==39) return Effect::Stun;                     // 125 mm sabot
        return (weapon>=9 && weapon<=18) || (weapon>=40 && weapon<=43) ? Effect::Breach : Effect::None;
    }
    if (weapon==36 || weapon==48 || weapon==49) return Effect::Suppress;
    if (weapon==22 || weapon==26) return Effect::Stun;                         // 120 mm sabot
    return (weapon>=1 && weapon<=7) || (weapon>=23 && weapon<=27) ? Effect::Breach : Effect::None;
}
// The gun shakes on its mount: half width of the fire in degrees, sideways. Up and down it is 0.6 of that.
inline constexpr float scatter=.35f;
inline constexpr bool beltFed(int weapon) { return weapon==67 || weapon==63; } // PKM, SAW

// A stationary emplacement. Local +Z points through the firing slit.
struct Site {
    uint32_t id = 0, lastHit = 0;
    Vec base{};
    float fx = 0, fz = 1;
    bool reinforced = false, stunned = false, friendly = false;
    int breaches = 0;
    unsigned rounds=0, lastReport=0, reloadUntil=0;
    bool empty=false;
    float aim=0;         // gun direction from the slit axis, radians toward local +X
    unsigned aimedAt=0;
    unsigned openUntil=0;              // fires on tanks beyond openRange until then
    uint32_t firingAt=0, shotAt=0;     // the vehicle under fire, 0 between belts. The host shares it
    unsigned threatAt=0;               // next chance to hit the commander of the player's own tank
    bool reloading(unsigned now) const { return reloadUntil && int32_t(reloadUntil-now)>0; }
    static constexpr int beltSize=100;
    static constexpr unsigned shotTicks=10, reloadTicks=400;
    static constexpr int gunReach=1050;  // metres, so that one placed at 1000 fires. A gun on a fixed mount outranges the squad's, which stops at 625

    // A machine gun does nothing to a buttoned-up tank but show where it stands. Beyond this distance the crew
    // waits for something it can hurt: light vehicles, men, or a commander in his hatch.
    static constexpr float openRange=400;
    bool holds(float dist,bool armored,bool exposed,unsigned now) {
        if (!armored) return false;
        if (dist<=openRange || exposed || (lastHit && now-lastHit<3000)) openUntil=now+600;
        return int32_t(openUntil-now)<=0;
    }

    bool destroyed() const { return breaches >= (reinforced ? 2 : 1); }
    bool suppressed(uint32_t now) const { return stunned && now-lastHit < 800; }
    void strike(int ammo, uint32_t now, bool protectedTarget) {
        const auto hit = effect(ammo,friendly);
        if (destroyed() || hit == Effect::None) return;
        // Machine guns buy four seconds and never shorten a longer stun.
        if (hit != Effect::Suppress) lastHit = now;
        else if (!stunned || int32_t(now-400-lastHit) > 0) lastHit = now-400;
        stunned = true;
        if (hit == Effect::Breach && !protectedTarget) ++breaches;
    }
    Vec world(float x,float y,float z) const {
        return {base.x+x*fz+z*fx,base.y+y,base.z-x*fx+z*fz};
    }
    Vec local(Vec p) const {
        float x=p.x-base.x, z=p.z-base.z;
        return {x*fz-z*fx,p.y-base.y,x*fx+z*fz};
    }
    // The gun pivots behind the wall. The slit's side walls and roof limit it to
    // 40 degrees either way and about 14 degrees up or down.
    static constexpr float pivot=.45f, sightY=1.4f, halfArc=.698f, maxSlope=.25f;
    bool bearing(Vec p,float& angle) const {
        auto q=local(p);
        float z=q.z-pivot;
        angle=std::atan2(q.x,z);
        return std::abs(angle)<=halfArc && std::abs(q.y-sightY)<=maxSlope*std::hypot(q.x,z);
    }
    bool covers(Vec p) const { float a; return bearing(p,a); }
    void track(Vec p,unsigned now) {
        float want,step=std::min(.1f,(now-aimedAt)*.012f);
        aimedAt=now;
        if (bearing(p,want)) aim+=std::clamp(want-aim,-step,step);
    }
    Vec barrel(float reach,float y) const {
        return world(std::sin(aim)*reach,y,pivot+std::cos(aim)*reach);
    }
    // Segment vs. oriented shelter core. Decorative earth and loose bags are outside it.
    bool intersect(Vec from,Vec to,float& entry) const {
        if (!id || destroyed()) return false;
        Vec a=local(from),b=local(to);
        float lo=0,hi=1;
        auto slab=[&](float x,float y,float bottom,float top) {
            if (x==y) return x>=bottom && x<=top;
            float u=(bottom-x)/(y-x),v=(top-x)/(y-x);
            lo=std::max(lo,std::min(u,v));
            hi=std::min(hi,std::max(u,v));
            return lo<=hi;
        };
        if (!slab(a.x,b.x,-2.55f,2.55f) || !slab(a.y,b.y,-.15f,reinforced?2.6f:2.3f)
            || !slab(a.z,b.z,-1.9f,1.9f) || lo==0) return false;
        entry=lo;
        return true;
    }
};
inline std::vector<Site> sites;  // current exercise
inline Site* find(uint32_t id) {
    for (auto& s:sites) if (id && s.id==id) return &s;
    return nullptr;
}
// Nearest shelter a round enters.
inline Site* struck(Vec from,Vec to,float& entry) {
    Site* hit=nullptr;
    float t;
    for (auto& s:sites) if (s.intersect(from,to,t) && (!hit || t<entry)) { hit=&s; entry=t; }
    return hit;
}

// Bake directional shading into the low-poly faces for the infrastructure pass.
// Each clipped rectangle can taper, twist in plan and slope across its width.
template<class Batch>
void mesh(const Site& s,Batch& out,bool detail,bool thermal,bool night) {
    auto tone=[](Vec c,float k) { return Vec{c.x*k,c.y*k,c.z*k}; };
    auto block=[&](float x,float z,float bottom,float top,float w,float d,Vec color,
                   float taper=1.f,float bevel=.07f,float yaw=0.f,float slope=0.f) {
        float c=std::cos(yaw),sn=std::sin(yaw);
        Vec p[16];
        for (int i=0;i<16;i++) {
            float u=(i%8==0 || i%8==3 || i%8==4 || i%8==7)?1-bevel:1;
            float v=u==1?1-bevel:1;
            float k=i<8?1.f:taper;
            float a=(i%8<4?1:-1)*w*.5f*u*k;
            float b=((i+2)%8<4?1:-1)*d*.5f*v*k;
            p[i]=s.world(x+c*a-sn*b,(i<8?bottom:top)+a*slope,z+sn*a+c*b);
        }
        auto tri=[&](int a,int b,int e,float light) {
            Vec col=tone(color,light);
            if (thermal) {
                float heat=color.x<.13f?.74f:.23f;
                col=tone({heat,heat,heat},light);
            } else if (night) col=tone(col,.47f);
            for (int j:{a,b,e}) out.push_back({p[j],col});
        };
        constexpr float shade[]={.74f,.61f,.57f,.52f,.56f,.73f,.86f,.83f};
        for (int i=0;i<8;i++) {
            int j=(i+1)%8;
            tri(i,j,j+8,shade[i]); tri(i,j+8,i+8,shade[i]);
            if (i>0 && i<7) tri(8,8+i,9+i,1.f);
        }
    };
    // Sampled from the stock desert houses, tent and earthwork textures.
    const Vec earth{.65f,.585f,.475f}, spoil{.68f,.615f,.50f}, canvas{.61f,.565f,.455f};
    const Vec plaster{.655f,.615f,.525f}, timber{.35f,.295f,.235f}, tin{.50f,.485f,.445f};
    const Vec rust{.42f,.335f,.255f}, soot{.25f,.225f,.20f}, metal{.17f,.175f,.155f};
    const Vec black{.06f,.054f,.046f};
    const bool at=s.reinforced;
    const float scorch=s.breaches?.68f:1.f;
    auto vary=[](int i) { return .9f+.2f*float((i*37+11)%17)/16; };

    // Dug earth thrown up around the shelter, faceted and uneven. It stays
    // below the slit across the front and climbs over the walls elsewhere.
    constexpr int around=30;
    auto bank=[&](float front,float side,float rear) {
        Vec ring[4][around];
        for (int i=0;i<around;i++) {
            float a=6.2831853f*i/around,sn=std::sin(a),c=std::cos(a);
            float square=1/std::max(std::abs(sn)/2.5f,std::abs(c)/1.85f); // shelter outline
            float wide=std::clamp((std::abs(sn*square)-1.75f)/.6f,0.f,1.f);
            float top=c>0?front+(side-front)*wide:rear+(side-rear)*std::abs(sn);
            float j=float((i*29+7)%13)/12-.5f,k=float((i*17+3)%11)/10-.5f;
            const float out[]={0,.75f+.3f*j,1.9f+.6f*k,3.2f+.8f*j};
            const float up[]={top,top*(.93f+.1f*k),top*(.42f+.14f*j),-.5f};
            for (int r=0;r<4;r++) ring[r][i]=s.world(sn*(square+out[r]),up[r],c*(square+out[r]));
        }
        auto face=[&](Vec a,Vec b,Vec e,float tint) {
            Vec u{b.x-a.x,b.y-a.y,b.z-a.z},v{e.x-a.x,e.y-a.y,e.z-a.z};
            Vec n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
            float len=std::max(1e-4f,std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z));
            float side=std::abs(n.y)/len,lit=(n.x*s.fz-n.z*s.fx)/len*(n.y<0?-1.f:1.f);
            float light=(.55f+.42f*side+.13f*lit)*tint;
            Vec col=thermal?Vec{.24f*light,.24f*light,.24f*light}:tone(earth,light*(night?.47f:1.f)*scorch);
            for (auto p:{a,b,e}) out.push_back({p,col});
        };
        for (int r=0;r<3;r++) for (int i=0;i<around;i++) {
            int n=(i+1)%around;
            face(ring[r][i],ring[r][n],ring[r+1][n],vary(i+r*7));
            face(ring[r][i],ring[r+1][n],ring[r+1][i],vary(i*3+r));
        }
    };
    auto bag=[&](float x,float y,float z,int seed,float yaw=0.f,float w=.68f) {
        block(x,z,y,y+.25f,w,.44f,tone(canvas,vary(seed)*scorch),.88f,.42f,yaw+.1f*(vary(seed*5)-1)*5);
    };

    if (s.destroyed()) {
        bank(.45f,.9f,.8f);
        block(0,0,.1f,.6f,5.2f,3.9f,soot,.8f,.22f);
        for (int i=0;i<16;i++)
            block(float(i*17%13-6)*.45f,float(i*7%9-4)*.5f,.35f,.75f+.12f*(i%4),
                  .7f+.17f*(i%5),.5f+.1f*(i%4),i%3?tone(at?plaster:earth,.72f):soot,.7f,.3f,i*.8f,.3f*(i%3-1));
        // Collapsed roof leaning into the pit.
        if (at) {
            block(-1.25f,.35f,.8f,1.14f,2.7f,2.6f,tone(plaster,.72f),1,.06f,.34f,.26f);
            block(1.35f,-.25f,.68f,1.02f,2.2f,2.7f,tone(plaster,.62f),1,.06f,-.3f,-.28f);
            for (int i=0;i<5;i++) block(-.1f+.13f*i,.9f-.4f*i,.9f,1.5f+.1f*(i%3),.04f,.04f,rust,1,.1f,0,0);
        } else {
            for (int i=0;i<6;i++)
                block(-2+i*.8f,.1f*(i%3)-.1f,.72f+.05f*(i%2),.9f+.05f*(i%2),.19f,3.3f,tone(timber,.7f),1,.1f,.5f*(vary(i*7)-1)*5,.1f);
            block(.9f,.5f,.95f,1.f,1.9f,1.5f,tone(rust,.8f),1,.04f,.4f,.24f);
        }
        for (int i=0;i<9;i++) bag(-3+i*.72f,.42f+.1f*(i%3),2.2f+.35f*(i%4),i,i*1.1f);
        return;
    }

    const Vec wall=tone(at?plaster:timber,scorch);
    bank(at?.62f:.8f,at?1.35f:1.95f,at?1.45f:2.f);
    block(0,0,-.3f,1.09f,5.1f,3.8f,wall);
    block(0,-.28f,1.06f,1.88f,5.f,3.4f,black);
    for (int side:{-1,1}) block(side*1.96f,0,1.05f,1.88f,1.2f,3.8f,wall);
    // Barrel and muzzle follow the target inside the slit.
    auto gun=[&](float reach,float bottom,float top,float w,float d,Vec color) {
        block(std::sin(s.aim)*reach,s.pivot+std::cos(s.aim)*reach,bottom,top,w,d,color,1,.07f,-s.aim);
    };
    gun(1.56f,1.32f,at?1.56f:1.43f,at?.25f:.12f,1.35f,metal);
    if (at) {
        // Poured slab with a crumbled parapet and soot above the opening.
        block(0,0,1.82f,2.42f,5.6f,4.15f,wall,1,.05f);
        block(0,-.05f,2.4f,2.56f,5.3f,3.85f,tone(wall,.93f),.97f,.06f);
    } else {
        // Timber lintel, corrugated sheet, then a thick cap of spoil.
        block(0,0,1.8f,2.f,5.5f,4.05f,wall,1,.04f);
        block(0,.02f,1.98f,2.06f,5.75f,4.4f,tin,1,.03f);
        block(0,-.15f,2.04f,2.44f,5.5f,3.9f,tone(earth,1.02f*scorch),.68f,.3f);
    }
    if (!detail) return;

    gun(at?2.19f:1.79f,1.27f,at?1.61f:1.48f,at?.36f:.24f,at?.16f:.28f,canvas);
    if (at) gun(2.29f,1.31f,1.57f,.28f,.06f,black);
    for (int i=0;i<22;i++) { // loose stone and spoil at the toe
        float a=6.2831853f*float(i*7%22)/22+.1f*(i%3),r=3.1f+.13f*(i*5%9);
        block(std::sin(a)*(r+.6f),std::cos(a)*r,-.2f,.05f+.05f*(i%4),.4f+.09f*(i%4),.42f,
              tone(i%3?spoil:earth,vary(i)),.6f,.35f,i*.7f);
    }
    if (at) {
        for (int i=0;i<12;i++) { // broken plaster edge
            float x=-2.6f+i*.47f,h=.05f+.045f*((i*7)%4);
            block(x,2.04f,2.42f-h*.6f,2.42f+h,.34f+.05f*(i%3),.16f,tone(plaster,vary(i*3)*1.04f*scorch),.8f,.2f);
        }
        for (int i=0;i<9;i++) // soot fans up from the slit
            block(-1.2f+i*.3f,2.08f,1.82f,1.98f+.035f*((i*5)%6),.34f,.02f,tone(plaster,(.5f+.05f*(i%4))*scorch),.8f,.1f);
        for (int side:{-1,1}) {
            block(side*1.97f,1.915f,1.2f,1.8f-.12f*(side>0),.62f,.05f,tone(plaster,.8f*scorch),.82f,.2f); // spalled face
            block(side*1.38f,1.92f,1.09f,1.82f,.05f,.05f,rust,1,.1f);
            for (int j=0;j<3;j++) block(side*(1.65f+.24f*j),1.93f,.98f-.13f*j,1.0f-.13f*j,.3f,.02f,tone(plaster,.55f),1,.1f);
        }
        for (int i=0;i<4;i++) // exposed reinforcement
            block(1.55f+i*.25f,2.09f,2.03f+.05f*(i%2),2.55f+.08f*(i%3),.032f,.032f,rust);
        for (int i=0;i<5;i++) bag(-2.1f+i*.62f,2.55f,1.35f-.08f*(i%2),i+3);
        for (int row=0;row<2;row++) for (int i=-4+row;i<=4;i++)
            bag(i*.6f-(row?.3f:0.f),.5f+row*.215f,2.32f-row*.1f,i*3+row*13+40);
    } else {
        for (int i=-7;i<=7;i++) block(i*.36f,2.08f,1.81f,1.98f,.17f,.14f,tone(timber,vary(i+9)),1,.3f); // roof poles
        for (int i=-14;i<=14;i++) // corrugations along the exposed edge
            block(i*.2f,2.2f,1.97f,2.08f,.1f,.07f,tone(i%5==2?rust:tin,i%2?.8f:1.12f),1,.2f);
        for (int side:{-1,1}) block(side*1.4f,1.97f,.95f,1.84f,.17f,.17f,tone(timber,.9f),1,.2f);
        for (int i=0;i<9;i++) bag(-2.45f+i*.61f,2.09f+.02f*(i%2),1.86f,i+20);
        for (int i=0;i<4;i++) bag(-1.4f+i*.63f+.3f*(i>1),2.31f,1.72f,i+31);
        for (int row=0;row<5;row++) for (int i=-4;i<=4;i++) {
            float x=i*.6f+(row%2?.3f:0.f);
            if (row>=2 && std::abs(x)<1.62f) continue; // keep the field of fire open
            bag(x,.58f+row*.215f,2.34f-row*.07f,i*3+row*13+40);
        }
    }
}
} // namespace m1::bunker
