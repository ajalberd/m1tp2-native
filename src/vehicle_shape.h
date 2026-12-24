#pragma once
// True size and heading of every vehicle, for the player's laser and for shells.
//
// The stock test (0x43F980) uses one box for all of them: 4 x 4 m, 3 m high, always square to the
// map. A tank seen side-on is 8 m long, so a beam or a sabot laid on its nose or tail went through.
#include <algorithm>
#include <cmath>

namespace m1::shape {
struct Box { short halfWidth, front, back, bottom, top; }; // game units, 256 to the metre; front is -z
struct Vehicle { short unit; Box hull, turret; short mount[3]; };

// Measured from the game's own models, without ground shadows, gun barrels and rotor discs.
// Aircraft have a body and a tail boom or wing in place of hull and turret.
inline constexpr Vehicle vehicles[] = {
    {0, {460,-1024,998,0,409}, {429,-563,857,0,390}, {0,345,-89}}, // M1A2 ABRAMS
    {1, {396,-832,857,0,512}, {358,-460,358,0,217}, {51,512,89}}, // M2A3 IFV
    {2, {396,-832,857,0,512}, {358,-460,358,0,217}, {51,512,89}}, // M3A3 CFV
    {3, {396,-832,857,0,512}, {384,-230,243,0,384}, {51,512,89}}, // M5 ADV
    {4, {384,-908,1126,-12,896}, {0,0,0,0,0}, {0,0,0}}, // M4 TOC
    {5, {281,-601,576,0,652}, {0,0,0,0,0}, {0,0,0}}, // HMMWV M2
    {6, {281,-601,576,0,652}, {0,0,0,0,0}, {0,0,0}}, // HMMWV M19
    {7, {281,-601,576,0,652}, {0,0,0,0,0}, {0,0,0}}, // HMMWV TOW
    {8, {281,-576,588,0,460}, {268,-218,307,0,435}, {0,307,320}}, // AVENGER ADV
    {9, {307,-806,949,0,448}, {204,-243,371,0,153}, {0,448,281}}, // LAV-25
    {10, {307,-806,949,0,448}, {256,-435,166,0,332}, {0,448,281}}, // LAV-AT
    {11, {307,-806,793,0,448}, {384,-230,243,0,384}, {0,448,345}}, // LAV-ADV
    {12, {307,-806,793,0,627}, {0,0,0,0,0}, {0,0,0}}, // LAV-M
    {13, {307,-806,819,0,627}, {0,0,0,0,0}, {0,0,0}}, // LAV-TOC
    {14, {384,-921,934,0,716}, {179,-332,217,0,153}, {204,614,-230}}, // AAV-7A1 APC
    {15, {345,-627,665,0,742}, {0,0,0,0,0}, {0,0,0}}, // M-113A3 APC
    {16, {345,-627,665,0,498}, {256,-435,166,0,332}, {0,498,76}}, // M-901 ITOW
    {17, {345,-627,665,0,704}, {0,0,0,0,0}, {0,0,0}}, // M-577 TOC
    {18, {345,-627,665,0,524}, {0,0,0,0,0}, {0,0,0}}, // M-106 SPM
    {19, {384,-857,793,0,448}, {486,-268,921,0,332}, {0,448,166}}, // M-109A6 SPG
    {20, {384,-908,870,-12,665}, {0,0,0,0,0}, {0,0,0}}, // MLRS
    {21, {281,-934,947,0,729}, {0,0,0,0,0}, {0,0,0}}, // M-939 TRUCK
    {22, {320,-1280,1216,0,755}, {0,0,0,0,0}, {0,0,0}}, // M-985 HEMTT
    {23, {320,-1280,1280,0,755}, {0,0,0,0,0}, {0,0,0}}, // M-978 HEMTT
    {24, {716,-819,460,0,1676}, {0,0,0,0,0}, {0,0,0}}, // SA-3
    {25, {576,-448,448,0,1344}, {0,0,0,0,0}, {0,0,0}}, // P15 FLAT FACE
    {26, {243,-576,576,0,217}, {128,-256,-25,51,281}, {0,115,0}}, // ZPU-23 AAA
    {27, {460,-908,921,0,396}, {460,-512,448,0,396}, {0,396,25}}, // T-90E MBT
    {28, {512,-1011,1100,0,627}, {524,-486,499,0,384}, {0,435,0}}, // T-80U MBT
    {29, {460,-908,921,0,396}, {499,-345,640,0,396}, {0,396,25}}, // T-72B1 MBT
    {30, {460,-908,1062,0,486}, {409,-371,576,0,384}, {0,396,25}}, // T-72M1 MBT
    {31, {384,-870,883,0,486}, {294,-294,281,0,204}, {0,486,-38}}, // BMP-3 IFV
    {32, {409,-896,896,0,422}, {256,-281,268,0,115}, {0,422,332}}, // BMP-2 IFV
    {33, {396,-896,896,0,422}, {256,-256,256,0,89}, {0,422,192}}, // BMP-1 IFV
    {34, {371,-947,1024,0,537}, {204,-153,192,0,256}, {0,537,-115}}, // BTR-90 APC
    {35, {371,-947,1024,0,537}, {179,-179,192,0,115}, {0,537,-115}}, // BTR-80 APC
    {36, {371,-832,819,0,396}, {204,-204,217,0,89}, {153,396,-179}}, // MT-LB APC
    {37, {371,-832,819,0,486}, {0,0,0,0,0}, {0,0,0}}, // MT-LB TOC
    {38, {307,-691,691,0,473}, {179,-102,192,0,217}, {0,473,0}}, // BRDM-3 TD
    {39, {307,-691,691,0,473}, {204,-204,217,0,89}, {0,473,25}}, // BRDM-2
    {40, {409,-1024,1011,0,448}, {358,-499,576,0,550}, {0,448,-64}}, // 2S6 ADV
    {41, {384,-844,806,0,435}, {409,-832,486,0,576}, {0,435,-128}}, // ZSU-23/4 ADV
    {42, {345,-1472,1088,0,768}, {0,0,0,0,0}, {0,0,0}}, // ZIL TRUCK
    {43, {345,-1472,1088,0,768}, {0,0,0,0,0}, {0,0,0}}, // ZIL FUELER
    {44, {320,-1280,1280,0,755}, {0,0,0,0,0}, {0,0,0}}, // SM-240 SPG
    {45, {512,-1011,1100,0,627}, {422,-742,601,0,345}, {0,435,0}}, // 2S19 SPG
    {46, {345,-1472,1472,0,1036}, {0,0,0,0,0}, {0,0,0}}, // SRBM TEL
    {47, {435,-1472,1484,0,806}, {0,0,0,0,0}, {0,0,0}}, // BM9A52 MLRS
    {48, {281,-806,819,0,640}, {204,-563,166,0,345}, {0,320,537}}, // BM-24 MLRS
    {49, {371,-832,819,0,396}, {217,-217,281,243,320}, {0,396,371}}, // SA-13 ADV
    {50, {409,-1024,1011,0,576}, {409,-716,448,0,768}, {0,576,-192}}, // SA-15 ADV
    {51, {473,-1075,1075,0,473}, {409,-550,857,0,320}, {0,473,-207}}, // CHALLENGER II
    {52, {435,-934,832,0,512}, {243,-396,320,0,691}, {-38,512,0}}, // WARRIOR II
    {53, {460,-972,998,0,435}, {345,-470,793,0,345}, {0,435,-25}}, // LEOPARD 2A5
    {54, {409,-870,870,0,512}, {294,-204,256,0,320}, {0,512,102}}, // MARDER II
    {55, {601,-1280,900,-1088,-170}, {160,900,2816,-740,-330}, {0,0,0}}, // AH-64A
    {56, {601,-1280,900,-1088,-170}, {160,900,2816,-740,-330}, {0,0,0}}, // AH-64D
    {57, {601,-1254,900,-645,0}, {215,900,2099,-762,-76}, {0,0,0}}, // RAH-66
    {58, {435,-1139,700,-1036,-204}, {294,700,2252,-900,-400}, {0,0,0}}, // AH-1W
    {59, {281,-896,700,-678,89}, {150,700,1830,-486,30}, {0,0,0}}, // OH-58D
    {60, {371,-1190,800,-960,-166}, {191,800,2713,-820,-100}, {0,0,0}}, // H-60
    {61, {716,-1804,900,-1036,0}, {345,900,3980,-1000,300}, {0,0,0}}, // H-53
    {62, {533,-2060,2073,-243,409}, {2240,-770,770,-307,250}, {0,0,0}}, // A-10
    {63, {450,-1894,1868,-534,200}, {1177,-256,900,-450,-30}, {0,0,0}}, // AV-8B
    {64, {450,-1894,1868,-534,200}, {1177,-256,900,-450,-30}, {0,0,0}}, // MV-22
    {65, {512,-358,358,-230,281}, {0,0,0,0,0}, {0,0,0}}, // UAV
    {66, {850,-1625,900,-947,-38}, {200,900,2355,-627,200}, {0,0,0}}, // Mi-24F
    {67, {600,-1446,800,-908,0}, {200,800,2854,-600,0}, {0,0,0}}, // Mi-28
    {68, {700,-1817,900,-652,499}, {384,900,2201,-400,499}, {0,0,0}}, // Ka-36
    {69, {630,-1500,900,-1164,0}, {175,900,3648,-660,300}, {0,0,0}}, // Mi-8
    {70, {300,-1868,1856,-614,300}, {1894,-768,768,-614,-88}, {0,0,0}}, // SU-25
    {80, {384,-870,883,0,486}, {294,-294,281,0,204}, {0,486,-38}}, // BMP-3 IFV
    {81, {409,-896,896,0,422}, {256,-281,268,0,115}, {0,422,332}}, // BMP-2 IFV
    {82, {396,-896,896,0,422}, {256,-256,256,0,89}, {0,422,192}}, // BMP-1 IFV
    {83, {371,-947,1024,0,537}, {204,-153,192,0,256}, {0,537,-115}}, // BTR-90 APC
    {84, {371,-947,1024,0,537}, {179,-179,192,0,115}, {0,537,-115}}, // BTR-80 APC
    {85, {371,-832,819,0,396}, {204,-204,217,0,89}, {153,396,-179}}, // MT-LB APC
    {86, {409,-896,896,0,422}, {256,-281,268,0,115}, {0,422,332}}, // BMP-2
    {87, {396,-896,896,0,422}, {256,-256,256,0,89}, {0,422,192}}, // BMP-1
    {88, {460,-908,1062,0,486}, {409,-371,576,0,384}, {0,396,25}}, // T-72 TARGET
    {89, {396,-832,857,0,512}, {358,-460,358,0,217}, {51,512,89}}, // M2A3 IFV
    {90, {281,-601,576,0,652}, {0,0,0,0,0}, {0,0,0}}, // HMMWV M2
    {91, {307,-806,949,0,448}, {204,-243,371,0,153}, {0,448,281}}, // LAV-25
    {92, {384,-921,934,0,716}, {179,-332,217,0,153}, {204,614,-230}}, // AAV-7A1 APC
    {93, {345,-627,665,0,742}, {0,0,0,0,0}, {0,0,0}}, // M-113A3 APC
};
inline const Vehicle* of(int unit) {
    for (const auto& s : vehicles) if (s.unit == unit) return &s;
    return nullptr;
}

// Gun ahead of the turret front, for its shadow. 0 for guns too thin to show.
inline int gunLength(int unit) {
    switch (unit) {
        case 0: return 860;                                      // M1A2
        case 27: case 28: case 29: case 30: case 88: return 960; // T-90, T-80, T-72
        case 51: case 53: return 900;                            // Challenger 2, Leopard 2
        case 19: case 45: return 1100;                           // 155 and 152 mm howitzers
        case 1: case 2: case 9: case 31: case 32: case 52: case 54: case 80: case 81: return 420; // 25 to 40 mm, BMP-3
        default: return 0;
    }
}

struct V3 { double x, y, z; };
inline double dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
struct Pose { V3 at, right, up, back; }; // right, up and back are unit vectors

inline Pose upright(V3 at, double yaw) {
    const double c = std::cos(yaw), s = std::sin(yaw);
    return {at, {c, 0, -s}, {0, 1, 0}, {s, 0, c}};
}

// Distance along the line to the box, or a negative number for a miss. dir is a unit vector.
inline double enter(const Box& b, const Pose& p, V3 from, V3 dir) {
    if (!b.halfWidth) return -1;
    const V3 d{from.x - p.at.x, from.y - p.at.y, from.z - p.at.z};
    double in = 0, out = 1e12;
    auto slab = [&](V3 axis, double lo, double hi) {
        const double o = dot(d, axis), v = dot(dir, axis);
        if (std::abs(v) < 1e-12) return o >= lo && o <= hi;
        const double a = (lo - o) / v, c = (hi - o) / v;
        in = std::max(in, std::min(a, c));
        out = std::min(out, std::max(a, c));
        return in <= out;
    };
    return slab(p.right, -b.halfWidth, b.halfWidth) && slab(p.up, b.bottom, b.top) &&
           slab(p.back, b.front, b.back) ? in : -1;
}

inline bool aircraft(int unit) { return unit >= 55 && unit <= 70; }

inline double enter(const Vehicle& s, const Pose& hull, double turretYaw, V3 from, V3 dir) {
    const double a = enter(s.hull, hull, from, dir);
    if (!s.turret.halfWidth) return a;
    V3 m = hull.at;
    const double k[] = {double(s.mount[0]), double(s.mount[1]), double(s.mount[2])};
    m.x += hull.right.x*k[0] + hull.up.x*k[1] + hull.back.x*k[2];
    m.y += hull.right.y*k[0] + hull.up.y*k[1] + hull.back.y*k[2];
    m.z += hull.right.z*k[0] + hull.up.z*k[1] + hull.back.z*k[2];
    const double b = enter(s.turret, aircraft(s.unit) ? hull : upright(m, turretYaw), from, dir);
    return a < 0 ? b : b < 0 ? a : std::min(a, b);
}

// The stock damage code reads the armor zone from the point of impact as seen from the middle of the
// target: within 60 degrees of the heading is the front, over 30 degrees up is the turret. That only
// works for its small box. Give it the point that box would have shown for this direction and height.
inline V3 facing(V3 dir, bool turret) {
    const double flat = std::max(1e-6, std::hypot(dir.x, dir.z)), arm = 2.2 * 256;
    return {-dir.x / flat * arm, turret ? arm : arm * .3, -dir.z / flat * arm};
}
// Ordinary hits: same height and distance, turned to the side the round came from. Otherwise a hit on
// the flank a couple of metres ahead of the middle counts as frontal armor, and one behind it as rear.
inline V3 turnToward(V3 offset, double fromX, double fromZ) {
    const double flat = std::hypot(fromX, fromZ), arm = std::hypot(offset.x, offset.z);
    if (flat < 256) return offset;
    return {fromX / flat * arm, offset.y, fromZ / flat * arm};
}
} // namespace m1::shape
