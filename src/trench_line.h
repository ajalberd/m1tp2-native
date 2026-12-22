#pragma once
// Finds the trenches drawn in fieldworks.txt that are worth manning in a battle.
#include "fieldworks.h"
#include "strongpoint.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace m1::strongpoint {
// Sections whose ends meet form one position. Only those with the higher bank towards
// the opponent are used, so crossings and communication trenches stay empty.
// toward(x,z) returns the unit vector from a point to the opponent.
template<class Toward>
std::vector<Trench> findTrenches(const std::vector<fieldworks::Placement>& works,Toward toward) {
    std::vector<const fieldworks::Placement*> parts;
    for (const auto& w:works) if (w.kind==fieldworks::Kind::Trench) parts.push_back(&w);
    std::vector<int> group(parts.size());
    for (size_t i=0;i<parts.size();i++) group[i]=int(i);
    auto end=[&](size_t i,int side) {
        const auto& p=*parts[i];
        return std::pair<float,float>{p.x+side*p.dx*p.length*.5f,p.z+side*p.dz*p.length*.5f};
    };
    for (size_t i=0;i<parts.size();i++) for (size_t j=0;j<i;j++) {
        bool joined=false;
        for (int a:{-1,1}) for (int b:{-1,1}) {
            auto p=end(i,a),q=end(j,b);
            joined|=std::hypot(p.first-q.first,p.second-q.second)<2.5f;
        }
        if (joined && group[i]!=group[j]) {
            const int from=group[i],to=group[j];
            for (auto& g:group) if (g==from) g=to;
        }
    }
    std::vector<Trench> out;
    for (size_t g=0;g<parts.size();g++) {
        std::vector<const fieldworks::Placement*> front;
        Trench t;
        float total=0;
        for (size_t i=0;i<parts.size();i++) if (group[i]==int(g)) {
            const auto& p=*parts[i];
            const auto d=toward(p.x,p.z);
            if (-p.dz*d.first+p.dx*d.second<.35f) continue;
            front.push_back(&p);
            total+=p.length;
            t.x+=p.x*p.length; t.z+=p.z*p.length;
        }
        if (total<10) continue;
        t.x/=total; t.z/=total;
        const auto d=toward(t.x,t.z);
        t.fx=d.first; t.fz=d.second;
        auto across=[&](const fieldworks::Placement* p) { return p->x*t.fz-p->z*t.fx; };
        std::sort(front.begin(),front.end(),[&](auto* a,auto* b) { return across(a)<across(b); });
        const float spread=std::min(total,90.f);
        for (int k=0;k<Trench::squad;k++) {
            float at=(total-spread)*.5f+spread*(k+.5f)/Trench::squad;
            for (const auto* p:front) {
                if (at>p->length && p!=front.back()) { at-=p->length; continue; }
                const float u=(std::min(at,p->length)-p->length*.5f)*(p->dx*t.fz-p->dz*t.fx<0 ? -1.f : 1.f);
                t.men[k]={p->x+p->dx*u,p->z+p->dz*u};
                break;
            }
        }
        out.push_back(t);
    }
    return out;
}
} // namespace m1::strongpoint
