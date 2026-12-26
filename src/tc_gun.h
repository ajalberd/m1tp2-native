#pragma once
#include "tc_spotter.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The commander works his .50 cal while the player is in the gunner's sight. In the hatch (F7) and at the
// binoculars (Z there) the player is the commander.
namespace m1::tc_gun {
constexpr int weapon = 36;          // "50cal SLAP" in the weapon table
constexpr float reach = 1800;       // metres, against vehicles
constexpr float footReach = 1300;   // men are smaller
constexpr int cycle = 10;           // 1/100 s between rounds, 550 a minute with the wait for the next frame
constexpr int keep = 100;           // rounds left for the player's own use of the gun

// How much the commander wants this target, lower is better. Zero: not for a machine gun.
inline float want(int unitType, int objType, float dist, bool aimsAtUs, bool current) {
    float w = 0;
    if (objType == 13) w = .6f;
    else switch (tc_spotter::classifyUnit(unitType, objType)) {
        case tc_spotter::TargetClass::Mbt:
        case tc_spotter::TargetClass::Ifv: return 0;
        case tc_spotter::TargetClass::Atgm: w = .7f; break;
        default: w = objType == 14 ? 0.f : 1.f;
    }
    return w * (100 + dist) * (aimsAtUs ? .7f : 1.f) * (current ? .7f : 1.f);
}
// He sees less far at night and in dust. lowVis: 0 = clear day, 1 = night.
// On the move he waits for somewhat closer targets, three quarters of the distance at 10 m/s.
inline float sees(float lowVis, float speed = 0) {
    return reach * (1 - .4f * std::clamp(lowVis, 0.f, 1.f)) * (1 - .025f * std::clamp(speed, 0.f, 10.f));
}
// Half width of his fire in degrees. The mount has no stabilizer, so the tank's own movement costs him most.
// aim: 0.08 for the best crews, about 1 for green ones. speed and targetSpeed in m/s.
inline float error(float aim, float speed, float targetSpeed) {
    return .5f * (.6f + aim) * (1 + .15f * std::min(speed, 15.f)) + .04f * std::min(targetSpeed, 20.f);
}

// Small arms that infantry turn on a commander who is out of his hatch. reach in metres, times in 1/100 s.
struct Rifle { int weapon, shots, gap; float reach, spread, risk; };
inline const Rifle* rifle(int weapon) {
    static constexpr Rifle all[] = {
        {62, 3, 11, 500, .5f, .010f}, {66, 3, 11, 500, .5f, .010f},   // M16, AK-74
        {63, 6, 9, 800, .35f, .020f}, {67, 6, 9, 800, .35f, .020f}};  // SAW, PKM
    for (const auto& r : all) if (r.weapon == weapon) return &r;
    return nullptr;
}
// Chance that one burst hits him.
inline float risk(const Rifle& r, float dist, float speed) {
    return r.risk * std::clamp(200 / std::max(dist, 1.f), .25f, 2.5f) / (1 + .15f * std::min(speed, 15.f));
}
// Splinters. Chance that a round which bursts this far away hits him. shell: heavy artillery.
inline float splinters(bool shell, float dist) {
    const float close = std::max(0.f, 1 - dist / (shell ? 75 : 25));
    return (shell ? .35f : .12f) * close * close;
}
inline float alarming(bool shell) { return shell ? 150.f : 60.f; } // metres. Left to himself he takes cover from those
constexpr float lidStops = .25f;  // the share of the splinters that still reaches him under a lid held low
constexpr uint32_t stowed = 1500; // his thermal viewer stays inside so long after a shell close by
constexpr uint32_t quiet = 3000; // so long after the last fire at him he comes up again just to look around
enum class Hatch { Auto, Up, Down };

struct V { float x = 0, y = 0, z = 0; };
// Where to point so that a round meets the target. The round keeps the tank's own speed.
inline V lead(V to, V target, V own, float speed) {
    V aim = to;
    for (int i = 0; i < 2; ++i) {
        const float t = std::sqrt(aim.x * aim.x + aim.y * aim.y + aim.z * aim.z) / speed;
        aim = {to.x + (target.x - own.x) * t, to.y, to.z + (target.z - own.z) * t};
    }
    return aim;
}
constexpr double turn = 4294967296.0 / 6.283185307179586; // game angle units per radian
inline uint32_t yaw(V d) { return uint32_t(int64_t(std::llround(std::atan2(-d.x, -d.z) * turn))); }
inline uint32_t pitch(V d) { return uint32_t(int64_t(std::llround(std::atan2(d.y, std::hypot(d.x, d.z)) * turn))); }

// The power control handle: it brings the turret to where the commander looks. One step of dt ticks in game angle
// units: 40 degrees a second, a third of a second to get there, and a soft stop.
constexpr float traverse = 40;
inline int32_t slew(int32_t left, float spool, uint32_t dt) {
    const double most = traverse * .01 * turn * .017453292519943295 * std::clamp(spool, 0.f, 1.f);
    const double step = std::clamp(double(left) * .06, -most, most) * dt;
    return int32_t(std::abs(step) > std::abs(double(left)) ? left : step);
}
// Off the line of sight, in degrees. The gunner takes the enemy nearest to it.
inline float offLine(V look, V to) {
    const float a = std::sqrt(look.x * look.x + look.y * look.y + look.z * look.z), b = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
    if (a <= 0 || b <= 0) return 180;
    return std::acos(std::clamp((look.x * to.x + look.y * to.y + look.z * to.z) / (a * b), -1.f, 1.f)) * 57.29578f;
}
constexpr bool commanding(int view) { return view == 6 || view == 7; } // the hatch, and the binoculars used from it

void install();
void frame();
void reset();
// A commander to draw: another player's, or the player's own seen from outside.
struct Body { uint32_t id; float rise, aim, look; };
const std::vector<Body>& bodies();
// How far the cupola is turned from the turret, in game angle units. False: leave it as the model has it.
bool ring(uint32_t id, int32_t& turned);
bool exposed();                          // the commander of the player's tank is out of his hatch
tc_spotter::Watch watch();               // how he keeps watch
void testWound(); // range tests: the commander is hit now
void nextHatch();                        // the J key: automatic, up, down. The player's own head when he is the commander
// Where the roof gun's rounds leave, from the middle of the tank, in game units. The stock game had them start on the
// centre line 1.83 m up and 4.6 m ahead, so in the hatch view they came from below and to the left of the gun.
constexpr float barrel = 2, belowEye = .17f;
constexpr double scatter = .15;          // degrees, most rounds in the inner half: about 1.5 m at 1000 m
bool steers();                           // the turret handle is within his reach: the hatch, the binoculars and the vision blocks
void raise(bool up);                     // the wheel: takes up the binoculars or puts them down
void muzzle(uint32_t shooter, uint32_t& yaw, uint32_t& pitch, uint32_t& x, uint32_t& y, uint32_t& z);
bool inCommand();                        // the player is out of the hatch himself
void handle(bool held);                  // the turret handle, for as long as the button is down
void hit(uint32_t shooter, bool killed);
void burst(int weapon, float x, float y, float z); // a round came down there, in metres
int range(uint32_t shooter, int stock); // the sight setting for the round being fired
} // namespace m1::tc_gun
