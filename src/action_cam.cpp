#include "action_cam.h"
#include "bunker.h"
#include "common.h"
#include "damage_model.h"
#include "forest_cover.h"
#include "impacts.h"
#include "overlay_ui.h"
#include "patch.h"
#include "proving_grounds.h"
#include "world_dynamic.h"
#include <cstdio>
#include <unordered_map>

namespace m1::action_cam {
namespace {
constexpr uint32_t setCamera = 0x43F6F0, cameraCall = 0x4378EF; // the call in the external view
constexpr uint32_t setView = 0x437F30;
// Orbit of the stock external view, put back when the camera goes off.
constexpr uint32_t kFreeRoam = 0x4C9538, kOrbitYaw = 0x493598, kOrbitPitch = 0x49359C, kEyeX = 0x520E1C, kEyeY = 0x520F04, kEyeZ = 0x520ECC;
constexpr int external = 8;
constexpr float eyeAbove = 1.6f; // the middle of a tank

struct Shot {
    Angle angle = Angle::Front;
    float side = 1, lift = 0;
    Vec at, dir{0, 0, 1};     // the subject where it was last seen, and the direction the shot was set up with
    uint32_t other = 0, lost = 0, blocked = 0, cutAt = 0, cutTo = 0;
    float pull = 0;           // a missile that landed: the camera falls back from the blast
    Pose pose;
} view;
Director director;
std::vector<Cue> cues;
std::unordered_map<uint32_t, uint32_t> fired; // last main gun round of each tank
std::unordered_map<uint32_t, bool> living;
std::vector<uint32_t> missiles;
bool active = false, hooked = false;
int cameFrom = 0;
int32_t orbit[3]{}, mouse[2]{};
Vec escapeRun;
uint32_t last = 0, drawn = 0, scanAt = 0, blastSeen = 0, captionAt = 0;
unsigned cuts = 0;
char text[96]{};

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t find(uint32_t id) {
    const auto p = id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
    return valid(p) && mem<uint32_t>(p) == id ? p : 0;
}
uint32_t data(uint32_t p) { const auto td = p ? mem<uint32_t>(p + 0x288) : 0; return valid(td) ? td : 0; }
int type(uint32_t p) { return mem<int>(p + 0x38); }
bool unit(uint32_t p) { const int t = type(p); return (t == 1 || t == 9 || t == 13 || t == 14) && data(p); }
bool flies(uint32_t p) { return p && (type(p) == 9 || type(p) == 14); }
bool alive(uint32_t p) { const auto td = data(p); return td && mem<uint8_t>(td + 0x30); }
uint32_t side(uint32_t p) { const auto td = data(p); return td ? mem<uint32_t>(td + 0x30) & 0xc000 : 0; }
Vec place(uint32_t p) { return {mem<int>(p + 0x40) / 256.f, mem<int>(p + 0x44) / 256.f, mem<int>(p + 0x48) / 256.f}; }
Vec middle(uint32_t p) { auto v = place(p); if (type(p) == 1 || type(p) == 13) v.y += eyeAbove; return v; }
Vec heading(uint32_t p) { const double a = mem<int>(p + 0x4c) / turnUnits; return {float(-std::sin(a)), 0, float(-std::cos(a))}; }
Vec speed(uint32_t p) { return {mem<int>(p + 0x58) / 256.f, 0, mem<int>(p + 0x60) / 256.f}; }
uint32_t clock() { return mem<uint32_t>(addr::g_GameTicks); }
uint32_t player() { return find(mem<uint32_t>(addr::g_PlayerVehicleId)); }
template <class F> void objects(F visit) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) if (const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i); valid(p)) visit(p);
}
// In a battle the camera shows no enemy that the map would not show. On the range and for a player
// who has lost his tank there is nothing left to give away.
bool known(uint32_t p) {
    if (!p) return false;
    const auto me = player();
    if (range::active() || !alive(me) || side(p) == side(me)) return true;
    const int now = int(clock());
    return now > 2000 && mem<int>(p + 0x148) > now - 2000;
}
float away(Vec at) { const auto me = player(); return me ? length(at - place(me)) : 0; }
bool ours(uint32_t p) {
    const auto me = player();
    return p && me && (p == me || (side(p) == side(me) && type(p) == 1 && length(place(p) - place(me)) < 300));
}
void cue(Kind kind, uint32_t p, uint32_t other, Vec at) {
    if (p && !known(p)) return;
    if (cues.size() >= 64) cues.erase(cues.begin());
    cues.push_back({kind, p ? mem<uint32_t>(p) : 0, other ? mem<uint32_t>(other) : 0, at, clock(), away(at), ours(p) || ours(other)});
    if (kind == Kind::Move && p && side(p) != side(player())) cues.back().dist += 3000; // our side first
}
const char* name(uint32_t p, char (&out)[40], bool first) {
    std::snprintf(out, sizeof out, "Unit");
    if (!p) return out;
    if (const auto* fort = bunker::sites.empty() ? nullptr : bunker::find(mem<uint32_t>(p))) {
        std::snprintf(out, sizeof out, "%s bunker", fort->reinforced ? "AT" : "MG");
        return out;
    }
    const int u = mem<int>(p + 0x74);
    if (type(p) == 13) std::snprintf(out, sizeof out, first ? "Infantry" : "infantry");
    else if (p == player()) std::snprintf(out, sizeof out, first ? "Your tank" : "your tank");
    else if (u >= 0 && u < 94)
        if (const auto s = mem<uint32_t>(0x479A08u + unsigned(u) * 128 + 120); s >= 0x400000 && s < 0x600000)
            std::snprintf(out, sizeof out, "%.38s", reinterpret_cast<const char*>(uintptr_t(s)));
    return out;
}
void describe(const Cue& c, uint32_t p, uint32_t other) {
    char a[40], b[40];
    name(p, a, true);
    if (other) name(other, b, false);
    const int dist = p && other ? int(length(place(p) - place(other)) / 10 + .5f) * 10 : 0;
    switch (c.kind) {
    case Kind::Escape:   std::snprintf(text, sizeof text, p == player() ? "Your crew bails out" : "%s: crew bailing out", a); break;
    case Kind::Kill:     std::snprintf(text, sizeof text, "%s destroyed", a); break;
    case Kind::Missile:  std::snprintf(text, sizeof text, other ? "Missile from %s" : "Missile", b); break;
    case Kind::Incoming: std::snprintf(text, sizeof text, "%s under fire", a); break;
    case Kind::Hit:      std::snprintf(text, sizeof text, "%s hit", a); break;
    case Kind::Blast:    std::snprintf(text, sizeof text, "Shells landing"); break;
    case Kind::Nest:     std::snprintf(text, sizeof text, "%s firing", a); break;
    case Kind::Aim: case Kind::Strike:
        if (other) { std::snprintf(text, sizeof text, "%s engaging %s, %d m", a, b, dist); break; }
        [[fallthrough]];
    default: std::snprintf(text, sizeof text, "%s", a);
    }
    captionAt = clock();
}

float ground(Vec at) { return reinterpret_cast<int(__cdecl*)(int, int)>(0x43F080)(int(at.x * 256), int(at.z * 256)) / 256.f; }
Vec beside(Vec at, Vec dir, float seconds) { // with the men who run
    at = at + dir * along(seconds);
    at.y = ground(at) + eyeAbove;
    return at;
}
float canopy(Vec at) { return reinterpret_cast<int(__cdecl*)(int, int)>(0x43F300)(int(at.x * 256), int(at.z * 256)) / 256.f; }
// The game lifts its camera to 2 m above the ground.
void settle(Pose& pose) { pose.eye.y = std::max(pose.eye.y, ground(pose.eye) + 2.1f); }
bool clear(const Pose& pose, Vec subject, uint32_t p) {
    if (canopy(pose.eye) > .5f) return false; // among trees the game would put it on top of them
    return CoverSeesPoint({pose.eye.x, pose.eye.y, pose.eye.z}, {subject.x, subject.y, subject.z}, p);
}

bool poles(const Pose& pose, Vec at) { return WorldPoleInPicture({pose.eye.x, pose.eye.y, pose.eye.z}, {at.x, at.y, at.z}); }

bool begin(const Cue& c) {
    const uint32_t now = clock(), p = find(c.who), other = find(c.other);
    if (c.who && !p) return false;
    Shot next;
    next.other = c.other;
    next.at = p ? (c.kind == Kind::Missile ? place(p) : middle(p)) : c.at + Vec{0, eyeAbove, 0};
    const Vec front = p ? heading(p) : level(next.at - (player() ? place(player()) : Vec{}), {0, 0, 1});
    next.dir = c.kind == Kind::Missile || c.kind == Kind::Move || !other ? front : level(place(other) - next.at, front);
    if (c.kind == Kind::Escape) next.dir = level(escapeRun, front);
    const bool air = flies(p);
    // A fast aircraft is framed along its flight, whatever it shoots at.
    if (air && length(speed(p)) > 15) next.dir = level(speed(p), front);
    const Vec last = c.kind == Kind::Escape ? beside(next.at, next.dir, 10) : next.at;
    const auto tries = angles(c.kind, air, cuts);
    for (const float lift : {0.f, 5.f, 12.f}) for (const auto a : tries) for (const float s : {1.f, -1.f}) {
        const float hand = cuts & 1 ? -s : s;
        auto start = action_cam::frame(a, hand, next.at, next.dir, 0, lift), end = action_cam::frame(a, hand, last, next.dir, .8f, lift);
        settle(start); settle(end);
        if (c.kind != Kind::Missile && (!clear(start, next.at, p) || !clear(end, last, p))) continue;
        if (lift < 12 && c.kind != Kind::Missile && (poles(start, next.at) || poles(end, last))) continue;
        next.angle = a; next.side = hand; next.lift = lift; next.pose = start;
        view = next;
        director.show(c, now);
        describe(c, p, other);
        ++cuts;
        LogPrintf("[ACTION] %u: %s, kind %d angle %d lift %.0f, %.0f m from the player\n", now, text, int(c.kind), int(a), lift, c.dist);
        return true;
    }
    return false;
}

// Things that announce themselves come through shot() and hit(). The rest is found by looking.
void watch(uint32_t now) {
    std::vector<uint32_t> flying;
    objects([&](uint32_t p) {
        const auto id = mem<uint32_t>(p);
        if (type(p) == 6) {
            flying.push_back(id);
            if (std::find(missiles.begin(), missiles.end(), id) != missiles.end()) return;
            const auto from = find(mem<uint32_t>(p + 0x158));
            // The launch is seen from outside. The camera gets on once the missile is clear of its launcher.
            if (from && length(place(p) - place(from)) < 35) { flying.pop_back(); return; }
            // One from an unseen launcher would give it away.
            if (from && unit(from) && known(from)) {
                const Vec at = place(p);
                cues.push_back({Kind::Missile, id, mem<uint32_t>(from), at, now, away(at), ours(from)});
            }
            return;
        }
        if (!unit(p)) return;
        const bool lives = alive(p);
        const auto was = living.find(id);
        if (was != living.end() && was->second && !lives && type(p) != 13) {
            cue(Kind::Kill, p, 0, place(p));
            if (director.who == id && !director.over(now)) director.extend(now, 420);
        }
        living[id] = lives;
    });
    missiles = std::move(flying);
    // Artillery and bombs. Only where a unit that may be seen is near.
    auto& pool = impacts::pool;
    int shells = 0;
    Vec at;
    for (unsigned i = 0; i < pool.count; ++i) {
        const auto& h = pool.recent(i);
        if (int32_t(h.tick - blastSeen) <= 0) break;
        if (!h.vehicle && h.kind == impacts::Size::Shell) { ++shells; at = {h.at.x, h.at.y, h.at.z}; }
    }
    if (shells) {
        uint32_t close = 0;
        float best = 150;
        objects([&](uint32_t p) {
            if (!unit(p) || !alive(p) || !known(p)) return;
            if (const float d = length(place(p) - at); d < best) { best = d; close = p; }
        });
        if (close) cue(Kind::Blast, 0, 0, at);
    }
    if (pool.count) blastSeen = pool.recent(0).tick;
    if (int32_t(now - scanAt) < 0) return;
    scanAt = now + 20;
    objects([&](uint32_t p) {
        if (!unit(p) || !alive(p) || !known(p)) return;
        const int t = type(p);
        const auto target = find(mem<uint32_t>(p + 0x88));
        const bool engaged = target && unit(target) && alive(target) && side(target) != side(p) && known(target);
        const float gap = engaged ? length(place(target) - place(p)) : 0;
        if (t == 1 && engaged && gap < 3500 && (!fired.count(mem<uint32_t>(p)) || now - fired[mem<uint32_t>(p)] > 250)) {
            // Loaded and laid on something it can see.
            if (std::abs(int32_t(yaw(place(target) - place(p)) - mem<uint32_t>(p + 0x78))) < 6 * 11930465 &&
                CoverHasLineOfSight(reinterpret_cast<const uint8_t*>(p), reinterpret_cast<const uint8_t*>(target), int(mem<uint32_t>(target)), type(target)))
                cue(Kind::Aim, p, target, place(p));
        }
        if ((t == 9 || t == 14) && engaged && gap < 5000) cue(Kind::Strike, p, target, place(p));
        if ((t == 1 || t == 9) && length(speed(p)) > 2) cue(Kind::Move, p, 0, place(p));
    });
    if (cues.empty()) if (const auto me = player()) cue(Kind::Move, me, 0, place(me));
}

void follow(uint32_t now, float seconds) {
    const auto p = find(director.who);
    const bool ride = director.kind == Kind::Missile;
    if (p) {
        const Vec to = ride ? place(p) : middle(p);
        // Bumps in the ground move the tank, not the camera.
        const float ease = ride || flies(p) ? 1 : 1 - std::exp(-seconds * 5);
        view.at = {to.x, view.at.y + (to.y - view.at.y) * ease, to.z};
        if (ride) {
            const Vec way = level(heading(p), view.dir);
            const float k = 1 - std::exp(-seconds * 4);
            view.dir = level(view.dir + (way - view.dir) * k, view.dir);
        }
    } else if (director.who && !view.lost) {
        view.lost = now;
        director.end(now); // on to what it hit. The camera stays here only if there is nothing else
        if (!ride) director.extend(now, 120);
    }
    if (view.lost && ride) view.pull += (26 - view.pull) * (1 - std::exp(-seconds * 3));
    const float t = float(now - director.start) / std::max(1, ride ? 600 : rule(director.kind).hold);
    const Vec at = director.kind == Kind::Escape ? beside(view.at, view.dir, (now - director.start) / 100.f) : view.at;
    view.pose = action_cam::frame(view.angle, view.side, at, view.dir, t, view.lift + view.pull * .2f);
    if (ride) view.pose.eye = view.pose.eye - view.dir * view.pull;
    settle(view.pose);
    // Smoke also counts as an obstacle. A crew that runs through it is worth seeing.
    if (ride || director.kind == Kind::Escape || clear(view.pose, at, p)) view.blocked = 0;
    else if (!view.blocked) view.blocked = now;
    else if (now - view.blocked > 40) director.end(now); // something came between
}

void direct(uint32_t now) {
    // The round is on its way: cut to where it lands.
    if (view.cutAt && int32_t(now - view.cutAt) >= 0) {
        const auto target = find(view.cutTo), from = find(director.who);
        view.cutAt = 0;
        if (target && from && known(target)) {
            Cue c{Kind::Incoming, view.cutTo, director.who, place(target), now, away(place(target)), true};
            if (begin(c)) return;
        }
    }
    std::erase_if(cues, [&](const Cue& c) { return int32_t(now - c.tick) > rule(c.kind).fresh; });
    if (view.cutAt) return;
    for (int i = 0; i < 4 && !cues.empty(); ++i) { // each try costs a few line tests
        const auto best = std::max_element(cues.begin(), cues.end(), [&](const Cue& a, const Cue& b) { return director.score(a, now) < director.score(b, now); });
        if (!director.cuts(*best, now)) return;
        const Cue c = *best;
        cues.erase(best);
        if (begin(c)) return;
    }
}

void __cdecl camera(int x, int y, int z, int yawTo, int pitchTo, int roll, int zoom) {
    if (active && director.running) {
        // At the moment of drawing, or a missile would run away from the camera.
        if (const uint32_t now = clock(); now != drawn) {
            follow(now, std::min(now - drawn, 20u) / 100.f);
            drawn = now;
        }
        const auto& p = view.pose;
        const Vec d = p.look - p.eye;
        x = int(p.eye.x * 256); y = int(p.eye.y * 256); z = int(p.eye.z * 256);
        yawTo = yaw(d); pitchTo = pitch(d); roll = 0;
        zoom = int(p.zoom * 512);
        // The rest of the view reads these: sky, sorting, distance of the ground detail.
        mem<int>(kEyeX) = x; mem<int>(kEyeY) = y; mem<int>(kEyeZ) = z;
        mem<int>(kOrbitYaw) = yawTo; mem<int>(kOrbitPitch) = pitchTo;
        const float high = p.eye.y - ground(p.eye);
        mem<int>(0x4AFF28) = high > 60.9f ? 8 : high > 24.3f ? 10 : 15;
    }
    reinterpret_cast<decltype(&camera)>(setCamera)(x, y, z, yawTo, pitchTo, roll, zoom);
}
void go(int to) { reinterpret_cast<void(__cdecl*)(int)>(setView)(to); }
void stop(bool back) {
    if (!active) return;
    active = false;
    mem<int32_t>(kFreeRoam) = orbit[0]; mem<int32_t>(kOrbitYaw) = orbit[1]; mem<int32_t>(kOrbitPitch) = orbit[2];
    mem<int32_t>(addr::g_MouseX) = mouse[0]; mem<int32_t>(addr::g_MouseY) = mouse[1];
    if (back) go(cameFrom);
    director.reset();
    view = {};
    cues.clear();
}
} // namespace

void install() {
    hooked = InstallCallVerified(cameraCall, setCamera, reinterpret_cast<void*>(&camera));
    if (!hooked) LogPrintf("[ACTION] Unknown camera code, action camera off\n");
}
void reset() {
    if (cuts) LogPrintf("[ACTION] %u shot(s) shown\n", cuts);
    stop(false);
    fired.clear(); living.clear(); missiles.clear();
    last = scanAt = blastSeen = captionAt = 0;
    cuts = 0;
}
bool on() { return active; }
void toggle() {
    if (active) { stop(true); return; }
    if (!hooked || !player() || mem<int>(addr::g_GamePaused) || mem<int>(0x4810F8)) return;
    cameFrom = mem<int>(addr::g_CurrentView);
    orbit[0] = mem<int32_t>(kFreeRoam); orbit[1] = mem<int32_t>(kOrbitYaw); orbit[2] = mem<int32_t>(kOrbitPitch);
    mouse[0] = mem<int32_t>(addr::g_MouseX); mouse[1] = mem<int32_t>(addr::g_MouseY);
    active = true;
    cues.clear(); living.clear(); missiles.clear();
    scanAt = 0;
    last = drawn = clock();
    blastSeen = last;
    go(external);
    OverlayShowToast("Action camera. U takes you back to your seat.", 3000);
}
void frame() {
    if (!active) return;
    const uint32_t now = clock();
    if (now < last) { reset(); return; }
    const int seen = mem<int>(addr::g_CurrentView), wanted = mem<int>(0x486154);
    if (wanted != external) { stop(false); return; } // the player chose another view
    if (seen != external) return;
    mem<int32_t>(kFreeRoam) = -1;
    mem<int32_t>(addr::g_MouseX) = 639; mem<int32_t>(addr::g_MouseY) = 479; // the pointer waits in the corner
    if (now == last || !player()) return;
    last = now;
    watch(now);
    direct(now);
}
void shot(uint32_t shooter, int weapon) {
    if (!active) return;
    const uint32_t now = clock();
    const auto p = find(shooter);
    if (!p || !unit(p)) return;
    if (!damage::tankRound(weapon)) {
        if (bunker::beltFed(weapon) && !bunker::sites.empty() && bunker::find(shooter)) cue(Kind::Nest, p, find(mem<uint32_t>(p + 0x88)), place(p));
        return;
    }
    fired[shooter] = now;
    const auto target = find(mem<uint32_t>(p + 0x88));
    const bool seen = target && unit(target) && known(target);
    const int flight = target ? int(length(place(target) - place(p)) / 1500 * 100) : 0;
    if (director.running && director.who == shooter && !director.over(now)) {
        director.extend(now, 200);
        // Time for the muzzle flash, then to the target before the round gets there.
        if (seen && flight > 75 && type(target) != 13) { view.cutAt = now + std::max(30, flight - 55); view.cutTo = mem<uint32_t>(target); }
        return;
    }
    if (seen && flight > 40 && alive(target)) cue(Kind::Incoming, target, p, place(target));
}
void spare(uint32_t vehicle) {
    if (!active) return;
    living[vehicle] = false;
    std::erase_if(cues, [&](const Cue& c) { return c.who == vehicle && c.kind == Kind::Kill; });
}
void escape(uint32_t vehicle, Vec run) {
    const auto p = active ? find(vehicle) : 0;
    if (!p) return;
    spare(vehicle);
    std::erase_if(cues, [&](const Cue& c) { return c.who == vehicle; });
    escapeRun = run;
    if (director.who == vehicle || director.kind != Kind::Escape) director.end(clock()); // the best thing there is to see
    cue(Kind::Escape, p, 0, place(p));
}
void hit(uint32_t target, uint32_t shooter, int weapon, bool killed) {
    if (!active) return;
    const uint32_t now = clock();
    const auto p = find(target);
    if (!p || !unit(p) || type(p) == 13 || (!killed && impacts::size(weapon) != impacts::Size::Shot && impacts::size(weapon) != impacts::Size::Burst)) return;
    if (director.who == target && !director.over(now)) { director.extend(now, killed ? 420 : 260); if (!killed) return; }
    cue(killed ? Kind::Kill : Kind::Hit, p, find(shooter), place(p));
    living[target] = !killed; // the same loss is not told twice
}
const char* caption(float& alpha) {
    if (!active || !director.running || !text[0]) return nullptr;
    const float t = (clock() - captionAt) / 100.f;
    alpha = std::min({1.f, t * 4, (3.4f - t) * 2});
    return alpha > .01f ? text : nullptr;
}
} // namespace m1::action_cam
