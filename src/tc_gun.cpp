#include "tc_gun.h"
#include "bailout.h"
#include "bunker.h"
#include "combat_ai.h"
#include "common.h"
#include "coop_field.h"
#include "crew.h"
#include "fieldworks.h"
#include "gunnery.h"
#include "forest_cover.h"
#include "impacts.h"
#include "diagnostics.h"
#include "overlay_ui.h"
#include "patch.h"
#include "proving_grounds.h"
#include "radio_chatter.h"
#include "spatial_audio.h"
#include "vehicle_damage.h"
#include <random>
#include <unordered_map>
#include <vector>

namespace m1::tc_gun {
namespace {
constexpr uint32_t burstRequest = 0x416780; // three rounds, as the trigger in the hatch view does
constexpr int kYaw = 0x128, kPitch = 0x12c, kRounds = 0x130, kBurst = 0x134, kNext = 0x138;
constexpr double degree = turn * .017453292519943295;
constexpr int kTurretYaw = 0x78, kTurretPitch = 0x7c, kTarget = 0x88; // of the tank
void setView(int view) { reinterpret_cast<void(__cdecl*)(int)>(0x437F30)(view); }
struct Handle { bool held = false, on = false, watch = false; uint32_t yaw = 0; int32_t pitch = 0; float spool = 0; } grip;

struct Gun {
    uint32_t tank = 0, target = 0, last = 0, seenAt = 0, readyAt = 0, scanAt = 0, jitterAt = 0;
    bool visible = false;
    int bursts = 0, dist = 0, fired = 0, hits = 0, kills = 0, engaged = 0;
    double yaw = 0, pitch = 0;  // error of the present burst, game angle units
} gun;

Hatch hatch = Hatch::Auto;
bool out = false;                    // his head is above the hatch
uint32_t outAt = 0, duckFrom = 0, duckUntil = 0, usedAt = 0;
uint32_t threatAt = 0, rifleAt = 0, shellAt = 0; // the last fire at him, of that small arms, and the last shell close by. 0 for none
bool shelter = false;                // under shellfire: the lid low over his head
int bursts = 0, ducks = 0, shells = 0;
// What the crew says about the hatch. It waits for a gap in the radio traffic and is dropped if it comes too late.
struct Call { const char* clip = nullptr; uint32_t until = 0; bool answer = false; } call; // answer: to the J key, always given
bool toldDown = false;               // he said that he is ducking, so he also says when he is back
uint32_t toldAt = 0;
constexpr const char* popping = "V4022", * buttoning = "V4021", * choosing = "my_call.wav", * down = "tc_hit.wav", * incoming = "incoming.wav";
void say(const char* clip, uint32_t now, bool answer = false) { call = {clip, now + (answer ? 150 : 300), answer}; }
void speak(uint32_t now) {
    if (!call.clip) return;
    const bool late = int32_t(call.until - now) < 0;
    if (late && !call.answer) { call = {}; return; }
    if (!late && (SpeechCrewTalking(30) || (!call.answer && SpatialAudioVoiceTicksLeft() > 0))) return;
    LogPrintf("[TC GUN] t=%u Says %s\n", now, call.clip);
    SpatialAudioPlayVoiceFile(call.clip);
    call = {};
}
std::vector<Body> shown;
std::unordered_map<uint32_t, int32_t> rings; // see ring(). The gun swings with the turret unless he turns it
bool outside(int view) { return view == 8; }
// Climbing out or getting down takes most of a second. The bodies follow what the owner of each tank says.
void follow(uint32_t id, float up, bool aims, uint32_t now, uint32_t dt) {
    auto b = std::find_if(shown.begin(), shown.end(), [&](const Body& s) { return s.id == id; });
    if (b == shown.end()) {
        if (up <= 0) return;
        b = shown.insert(b, Body{id, 0, 0, 0});
    }
    auto ease = [&](float& v, float to, float step) { v += std::clamp(to - v, -step * dt, step * dt); };
    ease(b->rise, up, up > b->rise ? .014f : .025f); // he gets down faster
    ease(b->aim, aims ? 1.f : 0.f, .03f);
    // With nothing to shoot at he looks around, holding each direction for a while.
    const float t = float((now + id * 997) % 100000) / 260, hold = std::floor(t);
    auto way = [&](float k) { return .75f * std::sin(k * 2.4f + float(id % 7)); };
    const float turn = std::clamp((t - hold) * 4, 0.f, 1.f);
    ease(b->look, aims ? 0.f : way(hold) + (way(hold + 1) - way(hold)) * turn * turn * (3 - 2 * turn), .05f);
}
struct Shooter { uint32_t id, next, shotAt; int left; const Rifle* rifle; };
std::vector<Shooter> shooters;
struct Hunter { uint32_t id, next, shotAt; int left, weapon; V at; bool sees; };
std::vector<Hunter> hunters; // those who fire at the men at a broken track

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
uint32_t data(uint32_t p) { const auto td = mem<uint32_t>(p + 0x288); return valid(td) ? td : 0; }
uint32_t find(uint32_t id) {
    const auto p = id ? reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(id) : 0;
    return valid(p) && mem<uint32_t>(p) == id ? p : 0;
}
bool alive(uint32_t p) { const auto td = data(p); return td && mem<uint8_t>(td + 0x30); }
uint32_t side(uint32_t p) { return mem<uint32_t>(data(p) + 0x30) & 0xc000; }
V gap(uint32_t from, uint32_t to) {
    auto d = [&](int o) { return float(mem<int>(to + o) - mem<int>(from + o)) / 256; };
    return {d(0x40), d(0x44), d(0x48)};
}
float length(V v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
template <class F> void objects(F visit) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(p)) continue;
        const int type = mem<int>(p + 0x38);
        if ((type == 1 || type == 9 || type == 13 || type == 14) && alive(p)) visit(p, type);
    }
}
bool sight(uint32_t me, uint32_t p) {
    return CoverHasLineOfSight(reinterpret_cast<const uint8_t*>(me), reinterpret_cast<const uint8_t*>(p),
                               int(mem<uint32_t>(p)), mem<int>(p + 0x38));
}
// One of ours stands close to the line of fire.
bool friendInWay(uint32_t me, V aim) {
    const float end = length(aim);
    const V dir{aim.x / end, aim.y / end, aim.z / end};
    bool blocked = false;
    objects([&](uint32_t p, int type) {
        if (blocked || p == me || side(p) != side(me)) return;
        const V d = gap(me, p);
        const float along = d.x * dir.x + d.y * dir.y + d.z * dir.z;
        if (along < 0 || along > end + 30) return;
        const V off{d.x - dir.x * along, d.y - dir.y * along, d.z - dir.z * along};
        blocked = length(off) < (type == 13 ? 6 : 5) + along * .006f;
    });
    return blocked;
}
// Firing would give away a tank that is still hidden under its net.
bool hidden(uint32_t me, uint32_t now) {
    const fieldworks::Vec at{mem<int>(me + 0x40) / 256.f, 0, mem<int>(me + 0x48) / 256.f};
    for (const auto& p : fieldworks::active) if (p.under(at) && int32_t(p.revealed - now) <= 0) return true;
    return false;
}
void pick(uint32_t me, uint32_t now, float seeing) {
    struct Option { uint32_t p; float score; } best[4]{};
    int n = 0;
    objects([&](uint32_t p, int type) {
        if (side(p) == side(me)) return;
        const float dist = length(gap(me, p));
        if (dist < 15 || dist > (type == 13 ? seeing * footReach / reach : seeing)) return;
        const auto id = mem<uint32_t>(p);
        float score = want(mem<int>(p + 0x74), type, dist, mem<uint32_t>(p + 0x88) == mem<uint32_t>(me), id == gun.target);
        if (score <= 0) return;
        if (const auto* fort = bunker::sites.empty() ? nullptr : bunker::find(id)) {
            if (fort->destroyed() || fort->suppressed(now)) return;
            score *= 2; // he can only keep their heads down
        }
        int at = n < 4 ? n++ : 3;
        if (at == 3 && best[3].p && best[3].score <= score) return;
        for (; at > 0 && best[at - 1].score > score; --at) best[at] = best[at - 1];
        best[at] = {p, score};
    });
    for (int i = 0; i < n; ++i) {
        if (!sight(me, best[i].p)) continue;
        const auto id = mem<uint32_t>(best[i].p);
        if (id != gun.target) {
            const auto* crew = crew::skills(mem<uint32_t>(me));
            gun.target = id;
            gun.readyAt = now + 40 + (crew ? crew->reaction() : 200) / 2;
            gun.bursts = 0;
            ++gun.engaged;
            LogPrintf("[TC GUN] Engaging %s %08X at %.0f m\n", mem<int>(best[i].p + 0x38) == 13 ? "infantry" :
                      tc_spotter::classLabel(tc_spotter::classifyUnit(mem<int>(best[i].p + 0x74), mem<int>(best[i].p + 0x38))),
                      id, length(gap(me, best[i].p)));
        }
        gun.visible = true;
        gun.seenAt = now;
        return;
    }
    gun.visible = false;
    if (now - gun.seenAt > 300) gun.target = 0;
}
uint32_t random() { static uint32_t s = std::random_device{}() | 1; s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }
double spread() { return (int(random() % 2001) + int(random() % 2001) - 2000) / 2000.; } // -1..1, most near 0

// The commander's eyes, from the middle of the tank in game units, as the hatch view places its camera (0x436C20).
void eye(uint32_t p, int32_t (&at)[3]) {
    const auto turnBy = reinterpret_cast<void(__cdecl*)(int32_t*, uint32_t)>(0x458DCB);
    const uint32_t ring = 0x47CB8C + 160 * mem<uint32_t>(p + 0x74);
    int32_t base[] = {mem<int32_t>(ring), mem<int32_t>(ring + 4), mem<int32_t>(ring + 8)}, seat[] = {0xCC, 0x1B0, 0x18};
    turnBy(base, p + 0xB4);
    turnBy(seat, p + 0xC6);
    turnBy(seat, p + 0xB4);
    for (int i = 0; i < 3; ++i) at[i] = base[i] + seat[i];
}
bool abrams(uint32_t p) { return mem<int>(p + 0x38) == 1 && mem<int>(p + 0x74) == 0; }

bool working(uint32_t me, uint32_t td) {
    return td && mem<int>(me + 0x38) == 1 && alive(me) && mem<int>(td + crew::seat(crew::Commander)) != -1;
}
const Rifle* armed(uint32_t p) {
    const auto td = data(p);
    const Rifle* best = nullptr;
    for (int i = 0; i < 6; ++i) {
        const int weapon = mem<int>(td + 0x34 + 4 * i);
        if (weapon == -1) break;
        const auto* r = mem<int>(td + 0x4c + 4 * i) > 0 ? rifle(weapon) : nullptr;
        if (r && (!best || r->reach > best->reach)) best = r;
    }
    return best;
}
void spend(uint32_t p, const Rifle& r) {
    const auto td = data(p);
    for (int i = 0; i < 6; ++i) if (mem<int>(td + 0x34 + 4 * i) == r.weapon) { --mem<int>(td + 0x4c + 4 * i); return; }
}
void wound(uint32_t me, uint32_t now, const char* by, float dist) {
    mem<int>(data(me) + crew::seat(crew::Commander)) = -1;
    mem<int>(me + 0x14c) = 0; // the other PCs hear of it now
    out = shelter = false;
    LogPrintf("[TC GUN] t=%u The commander was hit by %s at %.0f m\n", now, by, dist);
    char text[80];
    const bool player = commanding(mem<int>(addr::g_CurrentView));
    std::snprintf(text, sizeof text, player ? "You were hit by %s. You carry on from the gunner's seat." : "Your commander was hit by %s.", by);
    if (player) setView(3);
    OverlayShowToast(text, 6000);
    // The hit that takes him also sets the crew talking, for longer than other lines wait. This one is always said.
    if (g_cfg.commanderVoice) call = {down, now + 600, true};
}
// Left to himself he gets inside when somebody shoots at him or shells come down.
void duck(uint32_t now, bool shells = false) {
    threatAt = now;
    if (hatch != Hatch::Auto || commanding(mem<int>(addr::g_CurrentView))) return;
    const bool inside = int32_t(duckUntil - now) > 0, wasOut = out;
    duckUntil = std::max(inside ? duckUntil : 0, now + 800 + random() % 700);
    if (inside || !wasOut) return;
    ++ducks;
    duckFrom = now + 50; // he needs a moment to get down
    // Under steady fire he ducks again and again. Once in a while is enough.
    if (g_cfg.commanderVoice && (!toldAt || now - toldAt > 3000)) {
        say(shells ? incoming : buttoning, now); // under shells he only lowers the lid
        toldAt = now;
        toldDown = true;
    }
}
void underFire(uint32_t me, uint32_t now, const Rifle& r, float dist, float speed) {
    ++bursts;
    if (random() % 100000 < unsigned(100000 * risk(r, dist, speed)) && !range::protectedVehicle(mem<uint32_t>(me)))
        wound(me, now, "small arms fire", dist);
    else duck(now);
    rifleAt = now;
}
bool hunting(uint32_t id) {
    for (const auto& h : hunters) if (h.id == id) return h.sees;
    return false;
}
// The men who fix the track are out in the open. Infantry, the machine guns of vehicles that have their turret this
// way and bunkers fire at them. The hull hides them from the other side.
void menUnderFire(uint32_t me, uint32_t now, float lowVis) {
    static uint32_t told = 0, tank = 0, bunkers = 0;
    const auto id = mem<uint32_t>(me);
    const auto men = bailout::targets(id);
    if (men.empty()) { hunters.clear(); told = 0; return; }
    if (tank != id) { tank = id; told = 0; hunters.clear(); }
    auto from = [&](V to) { // to: from the tank to the shooter
        const float len = std::max(.01f, std::hypot(to.x, to.z));
        return (to.x * men[0].side.x + to.z * men[0].side.z) / len;
    };
    auto burst = [&](int weapon, float dist, float open, uint32_t by) {
        if (!told) {
            told = 1;
            OverlayShowToast("Your men at the track are under fire! Ctrl+R calls them in", 5000);
        }
        const auto alive = bailout::targets(id);
        if (alive.empty()) return;
        const auto& man = alive[random() % alive.size()];
        const float risk = bailout::burstRisk(weapon, dist, open);
        const bool dead = random() % 100000 < unsigned(100000 * risk) && !range::protectedVehicle(id);
        LogPrintf("[REPAIR] tick=%u %08X fires weapon %d at the men, %.0f m, from %.2f, %.0f%%%s\n", now, by, weapon, dist, open, risk * 100,
                  dead ? ": one is dead" : "");
        if (dead) damage::repairCrewKilled(bailout::shoot(id, man.man));
    };
    const float dim = 1 - .4f * lowVis;
    objects([&](uint32_t p, int type) {
        if ((type != 13 && type != 1) || side(p) == side(me) || hunters.size() >= 24) return;
        const auto who = mem<uint32_t>(p);
        for (const auto& h : hunters) if (h.id == who) return;
        if (length(gap(me, p)) > 1000 || (!bunker::sites.empty() && bunker::find(who))) return;
        hunters.push_back({who, now + 150 + random() % 300, 0, 0, 0, {}, false}); // he has to notice them
    });
    for (auto& h : hunters) {
        const auto p = find(h.id);
        if (!p || !alive(p)) { h.id = 0; continue; }
        const bool foot = mem<int>(p + 0x38) == 13;
        const V to = gap(p, me);
        const float dist = length(to), open = from({-to.x, -to.y, -to.z});
        if (!h.left) {
            if (int32_t(now - h.next) < 0) continue;
            h.next = now + 250 + random() % 300;
            h.sees = false;
            float reach = 0;
            if (foot) {
                if (const auto* r = armed(p)) h.weapon = r->weapon, reach = r->reach;
            } else for (int i = 0; i < 6; ++i) { // a coax or a machine gun on the roof
                const int w = mem<int>(data(p) + 0x34 + 4 * i);
                if (w == -1) break;
                if ((w == 48 || w == 65 || w == 67) && mem<int>(data(p) + 0x4c + 4 * i) > 0) { h.weapon = 65; reach = 1000; break; }
            }
            if (!reach || dist > reach * dim || open < bailout::covered || range::holdFire(reinterpret_cast<const void*>(p), false)) continue;
            if (!foot && std::abs(int32_t(yaw(to) - mem<uint32_t>(p + kTurretYaw))) > int32_t(10 * degree)) continue;
            if (!sight(me, p)) continue;
            const auto& man = men[random() % men.size()];
            h.at = {man.at.x, man.at.y + .7f, man.at.z};
            h.sees = true;
            h.left = h.weapon == 62 || h.weapon == 66 ? 3 : 6;
            h.shotAt = now;
            const int sound = mem<int>(0x46ae38 + h.weapon * 0x70 + 26 * 4);
            const int at[] = {mem<int>(p + 0x40), mem<int>(p + 0x44) + 256, mem<int>(p + 0x48)};
            SpatialAudioPlayOneShot(sound, at[0], at[1], at[2]);
            reinterpret_cast<void(__cdecl*)(int, int, int, int)>(0x458900)(sound, at[0], at[1], at[2]);
            burst(h.weapon, dist, open, h.id);
        }
        if (int32_t(now - h.shotAt) < 0) continue;
        h.shotAt = now + (h.left > 3 ? 9 : 11);
        --h.left;
        const float up = foot ? 1.f : 2.f;
        const V aim{h.at.x - mem<int>(p + 0x40) / 256.f, h.at.y - mem<int>(p + 0x44) / 256.f - up, h.at.z - mem<int>(p + 0x48) / 256.f};
        const double wide = .3 * degree;
        RadioSpawnShell(yaw(aim) + uint32_t(int(spread() * wide)), pitch(aim) + uint32_t(int(spread() * wide)),
                        mem<uint32_t>(p + 0x40), mem<uint32_t>(p + 0x44) + uint32_t(up * 256), mem<uint32_t>(p + 0x48),
                        uint32_t(int(dist * 256)), p, uint32_t(h.weapon), 0);
    }
    std::erase_if(hunters, [](const Hunter& h) { return !h.id; });
    if (int32_t(now - bunkers) >= 100 || now < bunkers) { // each second of a belt is one burst
        bunkers = now;
        for (const auto& s : bunker::sites) {
            if (s.firingAt != id || s.destroyed() || s.suppressed(now)) continue;
            const auto p = find(s.id);
            if (!p || !alive(p)) continue;
            const V to = gap(me, p);
            if (from(to) >= bailout::covered) burst(67, length(to), from(to), s.id);
        }
    }
}
// Infantry has no use for rifles against a tank, but a man in the hatch is worth shooting at. The tank's own PC
// fires these rounds, and the game sends them to the others.
void smallArms(uint32_t me, uint32_t now, float lowVis) {
    const float own = std::hypot(mem<int>(me + 0x58) / 256.f, mem<int>(me + 0x60) / 256.f);
    if (out) objects([&](uint32_t p, int type) {
        if (type != 13 || side(p) == side(me) || shooters.size() >= 32) return;
        const auto id = mem<uint32_t>(p);
        for (const auto& s : shooters) if (s.id == id) return;
        if (length(gap(me, p)) > rifle(67)->reach || (!bunker::sites.empty() && bunker::find(id))) return;
        shooters.push_back({id, now + 150 + random() % 250, 0, 0, nullptr}); // they have to notice him
    });
    // A bunker's rounds are the game's own and go for the tank. Each second of them is one burst past his head.
    for (auto& s : bunker::sites) {
        if (!out || s.firingAt != mem<uint32_t>(me) || s.destroyed() || s.suppressed(now)) { s.threatAt = 0; continue; }
        if (!s.threatAt) s.threatAt = now + 50 + random() % 100;
        if (int32_t(now - s.threatAt) < 0) continue;
        s.threatAt = now + 100;
        const auto p = find(s.id);
        if (p && alive(p)) underFire(me, now, *rifle(67), length(gap(p, me)), own);
    }
    for (auto& s : shooters) {
        const auto p = find(s.id);
        if (!p || !alive(p)) { s.id = 0; continue; }
        if (!s.left && hunting(s.id)) continue; // he has easier targets
        const V to = gap(p, me);
        const float dist = length(to);
        if (!s.left) {
            if (int32_t(now - s.next) < 0) continue;
            s.next = now + 250 + random() % 300;
            if (!out) { s.id = 0; continue; }
            s.rifle = armed(p);
            if (!s.rifle || dist > s.rifle->reach * (1 - .4f * lowVis) || range::holdFire(reinterpret_cast<const void*>(p), false) ||
                !sight(me, p)) continue;
            s.left = s.rifle->shots;
            s.shotAt = now;
            // One recording is a whole burst.
            const int sound = mem<int>(0x46ae38 + s.rifle->weapon * 0x70 + 26 * 4);
            const int at[] = {mem<int>(p + 0x40), mem<int>(p + 0x44) + 256, mem<int>(p + 0x48)};
            SpatialAudioPlayOneShot(sound, at[0], at[1], at[2]);
            reinterpret_cast<void(__cdecl*)(int, int, int, int)>(0x458900)(sound, at[0], at[1], at[2]);
            underFire(me, now, *s.rifle, dist, own);
        }
        if (int32_t(now - s.shotAt) < 0) continue;
        s.shotAt = now + s.rifle->gap;
        --s.left;
        spend(p, *s.rifle);
        const V aim{to.x, to.y + 1.6f, to.z}; // from 1 m up to a head 2.6 m up
        const double wide = s.rifle->spread * degree;
        RadioSpawnShell(yaw(aim) + uint32_t(int(spread() * wide)), pitch(aim) + uint32_t(int(spread() * wide)),
                        mem<uint32_t>(p + 0x40), mem<uint32_t>(p + 0x44) + 256, mem<uint32_t>(p + 0x48),
                        uint32_t(int(dist * 256)), p, uint32_t(s.rifle->weapon), 0);
    }
    std::erase_if(shooters, [](const Shooter& s) { return !s.id; });
}
// The enemy nearest to where the commander looks.
uint32_t lookedAt(uint32_t me, V look, float within) {
    struct Option { uint32_t p = 0; float off = 0; } best[3];
    objects([&](uint32_t p, int type) {
        if (side(p) == side(me)) return;
        V to = gap(me, p);
        to.y -= type == 9 ? 2.f : 1.2f; // from his eyes to the middle of it
        Option o{p, offLine(look, to)};
        if (o.off > within || length(to) > 4000) return;
        for (auto& b : best) if (!b.p || o.off < b.off) std::swap(b, o);
    });
    for (const auto& b : best) if (b.p && sight(me, b.p)) return b.p;
    return 0;
}
// The commander's handle overrides the gunner. When he lets go, the gunner gets the target, just as when it is
// designated with the thermal viewer (0x435135), or else watches that direction.
void traverseTurret(uint32_t me, uint32_t td, uint32_t now, uint32_t dt, int view, bool held) {
    if (!held && !grip.on && !grip.watch) return;
    const auto* c = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
    const V look{float(c[2]), float(c[5]), float(c[8])};
    auto& layYaw = mem<uint32_t>(me + kTurretYaw);
    auto& layPitch = mem<int32_t>(me + kTurretPitch);
    if (held) {
        if (!grip.on) {
            grip = {true, true, false, layYaw, layPitch, 0};
            LogPrintf("[TC GUN] Takes the turret\n");
        }
        grip.spool = std::min(1.f, grip.spool + dt / 33.f);
        const uint32_t looks = mem<uint32_t>(td + kYaw);
        const int32_t up = std::clamp(int32_t(pitch(look)), int32_t(-10 * degree), int32_t(20 * degree));
        grip.yaw += uint32_t(slew(int32_t(looks - grip.yaw), grip.spool, dt));
        grip.pitch += slew(up - grip.pitch, grip.spool, dt);
        layYaw = grip.yaw;
        layPitch = grip.pitch;
        // The loose cupola rides on the turret. Keep his eyes where they are while it turns under him.
        if (view == 6 && !mem<int>(0x493590)) mem<uint32_t>(me + 0x7d4) = looks - grip.yaw;
        mem<uint32_t>(me + kTarget) = mem<uint32_t>(td + 0xd0) = 0;
        mem<uint32_t>(td + 8) = now + 30; // the gunner does not look for one of his own meanwhile
        mem<uint32_t>(td + 4) = grip.yaw - mem<uint32_t>(me + 0x4c); // or he pulls it back to his own sector
        return;
    }
    if (grip.watch) {
        // He keeps the gun on that direction until he finds a target or the player takes the sight. Then it is his again.
        if (mem<uint32_t>(me + kTarget) || mem<int>(td + 0xf0) || view <= 4) { grip.watch = false; return; }
        if (view == 6 && !mem<int>(0x493590)) mem<uint32_t>(me + 0x7d4) += layYaw - grip.yaw;
        layYaw = grip.yaw;
        layPitch = grip.pitch;
        mem<uint32_t>(td + 4) = grip.yaw - mem<uint32_t>(me + 0x4c);
        return;
    }
    grip.on = false;
    if (!commanding(view) && view != 5) return;
    const auto target = lookedAt(me, look, view == 7 ? 1.2f : 2.5f);
    mem<uint32_t>(td + 8) = now;
    if (target) {
        const auto id = mem<uint32_t>(target);
        mem<uint32_t>(me + kTarget) = mem<uint32_t>(td + 0xd0) = id;
        const int kind = reinterpret_cast<int(__cdecl*)(uint32_t)>(0x416A60)(id);
        reinterpret_cast<void(__cdecl*)(uint32_t, int, int)>(0x456D30)(mem<uint32_t>(me), 0x15, kind);
        LogPrintf("[TC GUN] Hands target %u to the gunner, %.0f m\n", id, length(gap(me, target)));
    } else {
        grip.watch = true;
        LogPrintf("[TC GUN] Lets go of the turret, no target there\n");
    }
}
} // namespace

// The stock gun fires 3 rounds 0.16 s apart and plays one recording of all three. Here every round has its own
// sound, so what is heard matches what is fired. The other PCs play theirs when they hear of the round.
void __cdecl roundSound(int, int x, int y, int z) { SpatialAudioPlayOneShot(kSoundHeavyRound, x, y, z); }
void __cdecl noBroadcast(int, int, int, int) {}
// The player's own trigger in the hatch (its only caller). With the mouse he fires for as long as he holds it, one
// round at a time. Enter gives three rounds, as before, and so does the commander when he works the gun himself.
void __cdecl playerTrigger(uint32_t me) {
    const auto request = reinterpret_cast<void(__cdecl*)(uint32_t)>(burstRequest);
    const auto td = data(me);
    if (!td || !(mem<uint32_t>(0x87a3b8) & 1)) return request(me);
    static FullAuto trigger;
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    if (!trigger.fires(now, kRoofRate)) return;
    mem<uint32_t>(td + kNext) = now;
    request(me);
    if (mem<int>(td + kBurst) > 0) mem<int>(td + kBurst) = 1;
}
void install() {
    constexpr uint8_t gap[] = {0x83, 0xc0, 0x10}, later[] = {0x8b, 0x1d, 0x64, 0xbe, 0x46, 0x00};
    if (std::memcmp(reinterpret_cast<void*>(0x41691e), gap, sizeof gap) || std::memcmp(reinterpret_cast<void*>(0x4168b4), later, sizeof later) ||
        mem<uint8_t>(0x4168dd) != 0xe8 || !InstallCallVerified(0x416905, 0x458900, reinterpret_cast<void*>(&noBroadcast))) {
        LogPrintf("[TC GUN] Unknown gun code, rate of fire left alone\n");
        return;
    }
    InstallCall(0x4168dd, reinterpret_cast<void*>(&roundSound)); // the 3D sound engine has already taken this call
    const uint8_t faster = cycle, first = 0x60; // later rounds use the sound slot of the first one
    WriteBytes(0x416920, &faster, 1);
    WriteBytes(0x4168b6, &first, 1);
    if (!InstallCallVerified(0x436ef2, burstRequest, reinterpret_cast<void*>(&playerTrigger)))
        LogPrintf("[TC GUN] Unknown trigger code, the player fires bursts\n");
}
void nextHatch() {
    const auto me = find(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (!me) return;
    if (!working(me, data(me))) { OverlayShowToast("Your commander is out of action.", 2500); return; }
    // The player is the commander: the key moves his own head and leaves the setting for the gunner's sight alone.
    if (const int view = mem<int>(addr::g_CurrentView); commanding(view) || view == 5) {
        setView(view == 5 ? 6 : 5);
        LogPrintf("[TC GUN] The player %s\n", view == 5 ? "comes up" : "gets down");
        return;
    }
    hatch = hatch == Hatch::Auto ? Hatch::Up : hatch == Hatch::Up ? Hatch::Down : Hatch::Auto;
    LogPrintf("[TC GUN] Hatch setting %d\n", int(hatch));
    toldDown = false;
    if (g_cfg.commanderVoice && !g_cfg.audioMute) {
        say(hatch == Hatch::Auto ? choosing : hatch == Hatch::Up ? popping : buttoning, mem<uint32_t>(addr::g_GameTicks), true);
        return;
    }
    OverlayShowToast(hatch == Hatch::Auto ? "Commander: automatic. Keeps watch from the hatch, takes cover under fire." :
                     hatch == Hatch::Up ? "Commander: up. He sees all around, warns you of new threats and may be hit." :
                     "Commander: down. Safe and stays with your target. No .50 cal.", 3500);
}
bool exposed() { return out; }
bool inCommand() { return commanding(mem<int>(addr::g_CurrentView)) && g_stats.inGlide3D; }
bool steers() { return (inCommand() || mem<int>(addr::g_CurrentView) == 5) && g_stats.inGlide3D; }
void raise(bool up) {
    if (inCommand() && mem<int>(addr::g_CurrentView) == (up ? 6 : 7)) setView(up ? 7 : 6);
}
void muzzle(uint32_t shooter, uint32_t& yaw, uint32_t& pitch, uint32_t& x, uint32_t& y, uint32_t& z) {
    if (!abrams(shooter)) return;
    const double a = int32_t(yaw) / turn, b = int32_t(pitch) / turn;
    const double ahead[] = {-std::sin(a) * std::cos(b), std::sin(b), -std::cos(a) * std::cos(b)};
    int32_t at[3];
    eye(shooter, at);
    uint32_t* out[] = {&x, &y, &z};
    for (int i = 0; i < 3; ++i) *out[i] = mem<uint32_t>(shooter + 0x40 + 4 * i) + uint32_t(at[i] + int32_t((ahead[i] * barrel - (i == 1 ? belowEye : 0)) * 256));
    // The commander's own error already spreads his bursts. With this on top he hit a quarter less often.
    if (!inCommand() || mem<uint32_t>(shooter) != mem<uint32_t>(addr::g_PlayerVehicleId)) return;
    yaw += uint32_t(int32_t(spread() * scatter * degree));
    pitch += uint32_t(int32_t(spread() * scatter * degree));
}
void handle(bool held) { grip.held = held; }
tc_spotter::Watch watch() {
    using tc_spotter::Watch;
    return out ? Watch::Up : shelter ? Watch::Shelter :
           shellAt && mem<uint32_t>(addr::g_GameTicks) - shellAt < stowed ? Watch::Blind : Watch::Down;
}
const std::vector<Body>& bodies() { return shown; }
bool ring(uint32_t id, int32_t& turned) {
    const auto r = rings.find(id);
    if (r == rings.end()) return false;
    turned = r->second;
    return true;
}
void reset() {
    if (bursts || shells) LogPrintf("[TC GUN] %d burst(s) of small arms at the commander and %d round(s) near him, he ducked %d time(s)\n", bursts, shells, ducks);
    shooters.clear();
    shown.clear();
    rings.clear();
    hatch = Hatch::Auto;
    out = toldDown = false;
    call = {};
    toldAt = 0;
    outAt = duckFrom = duckUntil = usedAt = threatAt = rifleAt = shellAt = 0;
    shelter = false;
    bursts = ducks = shells = 0;
    if (gun.engaged) LogPrintf("[TC GUN] The commander took on %d target(s) and fired %d round(s), %d hit(s), %d kill(s)\n", gun.engaged, gun.fired, gun.hits, gun.kills);
    gun = {};
    grip = {};
}
void testWound() {
    const auto me = find(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (me && working(me, data(me))) wound(me, mem<uint32_t>(addr::g_GameTicks), "a test", 0);
}
void hit(uint32_t shooter, bool killed) {
    if (!shooter || shooter != gun.tank) return;
    ++gun.hits;
    gun.kills += killed;
}
void burst(int weapon, float x, float y, float z) {
    const auto size = impacts::size(weapon);
    if (size != impacts::Size::Shell && size != impacts::Size::Burst) return;
    const auto me = find(mem<uint32_t>(addr::g_PlayerVehicleId));
    if (!me || !working(me, data(me))) return;
    const bool shell = size == impacts::Size::Shell;
    const float dist = length({x - mem<int>(me + 0x40) / 256.f, y - mem<int>(me + 0x44) / 256.f, z - mem<int>(me + 0x48) / 256.f});
    if (dist > alarming(shell)) return;
    const auto now = mem<uint32_t>(addr::g_GameTicks);
    if (shell) shellAt = now;
    shells += out || shelter;
    if ((out || shelter) && shell) LogPrintf("[TC GUN] Shell %.0f m from the commander\n", dist);
    if ((out || shelter) && random() % 100000 < unsigned(100000 * splinters(shell, dist) * (out ? 1.f : lidStops)) && !range::protectedVehicle(mem<uint32_t>(me)))
        wound(me, now, "shell splinters", dist);
    else duck(now, true);
}
int range(uint32_t shooter, int stock) {
    const int view = mem<int>(addr::g_CurrentView);
    if (!gun.dist || (view != 3 && view != 4 && !outside(view)) || mem<uint32_t>(shooter) != gun.tank) return stock;
    ++gun.fired;
    return gun.dist;
}
void frame() {
    const int view = mem<int>(addr::g_CurrentView);
    const uint32_t now = mem<uint32_t>(addr::g_GameTicks), id = mem<uint32_t>(addr::g_PlayerVehicleId);
    if (now < gun.last) reset();
    const uint32_t dt = std::min(now - gun.last, 20u);
    gun.last = now;
    if (!dt || mem<int>(addr::g_GamePaused)) return;
    const auto me = find(id);
    const auto td = me ? data(me) : 0;
    if (gun.tank != id) { gun.tank = id; gun.target = 0; grip = {}; shooters.clear(); out = shelter = false; duckUntil = threatAt = rifleAt = shellAt = 0; }
    const float lowVis = combat_ai::OpforLowVisFactor(mem<int>(addr::g_SkyPreset), mem<int>(addr::g_WorldNight) != 0,
                                                     mem<float>(addr::g_SkyFogStart));
    // In the hatch view and at the binoculars the player is the man in the hatch.
    // Seen from outside he goes on as if the player were in the sight.
    const bool inSight = view == 3 || view == 4 || outside(view), able = td && working(me, td);
    const bool wasOut = out;
    // Left to himself he keeps watch while it is quiet. After fire at him he comes up early only to shoot.
    const bool leaving = out && int32_t(duckFrom - now) > 0, cover = int32_t(duckUntil - now) > 0;
    const bool useful = !threatAt || now - threatAt > quiet || (gun.target && now - usedAt < 500);
    out = able && (commanding(view) || (inSight && (hatch == Hatch::Up || (hatch == Hatch::Auto && (leaving || (!cover && useful))))));
    // From shells he shelters under the lid, where he can still look around. Rifles send him all the way down.
    const bool low = able && !out && inSight && hatch == Hatch::Auto && threatAt && now - threatAt <= quiet &&
                     (!rifleAt || now - rifleAt > quiet);
    if (low != shelter) LogPrintf("[TC GUN] %s\n", low ? "Shelters under the lid" : out ? "Out of the hatch again" : "Closes the hatch");
    shelter = low;
    if (out && !wasOut) {
        outAt = now;
        if (toldDown && g_cfg.commanderVoice) say(popping, now);
        toldDown = false;
    }
    speak(now);
    if (td) traverseTurret(me, td, now, dt, view, able && grip.held && steers());
    const bool aims = out && (view == 6 || gun.target);
    const int32_t slow = int32_t(.3 * degree * dt), fast = int32_t(.8 * degree * dt);
    if (td) {
        auto& turned = rings[id];
        if (commanding(view) || view == 5 || gun.target) turned = int32_t(mem<uint32_t>(td + kYaw) - mem<uint32_t>(me + 0x78));
        else {
            if (out) turned -= std::clamp(turned, -slow, slow); // back to the front when there is nothing left to shoot at
            mem<uint32_t>(td + kYaw) = mem<uint32_t>(me + 0x78) + uint32_t(turned);
        }
        coop::shareHatch(id, out, aims, turned);
        follow(id, out ? 1.f : shelter ? .14f : 0.f, aims, now, dt);
    }
    coop::hatches([&](uint32_t other, bool up, bool aiming, int32_t turned) {
        if (other == id) return;
        follow(other, up ? 1.f : 0.f, aiming, now, dt);
        auto& r = rings[other];
        r += std::clamp(int32_t(uint32_t(turned) - uint32_t(r)), -fast, fast);
        if (const auto p = find(other)) if (const auto d = data(p)) mem<uint32_t>(d + kYaw) = mem<uint32_t>(p + 0x78) + uint32_t(r);
    });
    std::erase_if(shown, [](const Body& b) { return b.rise <= 0; });
    if (td && alive(me)) menUnderFire(me, now, lowVis);
    if (able) smallArms(me, now, lowVis);
    // A tank without a commander has nobody to fire the gun.
    if (!able || !inSight || hatch == Hatch::Down || !g_cfg.commanderGun || mem<int>(td + kRounds) <= keep) {
        gun.target = 0;
        gun.dist = 0;
        return;
    }
    if (now >= gun.scanAt) {
        gun.scanAt = now + 25;
        pick(me, now, sees(lowVis, std::hypot(mem<int>(me + 0x58) / 256.f, mem<int>(me + 0x60) / 256.f)));
    }
    const auto target = find(gun.target);
    if (!target || !alive(target)) { gun.target = 0; return; }

    auto speed = [](uint32_t p) { return V{mem<int>(p + 0x58) / 256.f, 0, mem<int>(p + 0x60) / 256.f}; };
    V to = gap(me, target);
    to.y += (mem<int>(target + 0x38) == 9 ? 0.f : mem<int>(target + 0x38) == 13 ? .8f : 1.3f);
    int32_t from[3];
    eye(me, from);
    to = {to.x - from[0] / 256.f, to.y - from[1] / 256.f + belowEye, to.z - from[2] / 256.f}; // from the gun
    const V own = speed(me), aim = lead(to, speed(target), own, 1200);
    gun.dist = int(length(aim) * 256);
    if (now >= gun.jitterAt) {
        const auto* crew = crew::skills(id);
        const double wide = error(crew ? crew->aim() : .6f, length(own), length(speed(target))) * degree;
        gun.jitterAt = now + 16;
        gun.yaw = spread() * wide;
        gun.pitch = spread() * wide * .6;
    }
    // He swings the gun at 80 degrees a second.
    const int step = int(.8 * degree * dt);
    auto swing = [&](int field, uint32_t goal) {
        const int left = int(goal - mem<uint32_t>(td + field));
        mem<uint32_t>(td + field) += uint32_t(std::clamp(left, -step, step));
        return std::abs(double(left)) <= step;
    };
    const bool laidYaw = swing(kYaw, yaw(aim) + uint32_t(int(gun.yaw)));
    const bool laidPitch = swing(kPitch, uint32_t(std::clamp(int(pitch(aim)), int(-10 * degree), int(35 * degree))) + uint32_t(int(gun.pitch)));
    if (gun.visible) usedAt = now;
    if (!out || now - outAt < 80 || !laidYaw || !laidPitch || !gun.visible || now < gun.readyAt || mem<int>(td + kBurst) > 0) return;
    if (int32_t(mem<uint32_t>(td + kNext) - now) > 0) return; // the gun ignores the trigger until then
    if (friendInWay(me, aim) || hidden(me, now)) return;
    reinterpret_cast<void(__cdecl*)(uint32_t)>(burstRequest)(me);
    // Nine or twelve rounds, then he looks where they went.
    if (++gun.bursts >= 3 + int(random() % 2)) {
        gun.bursts = 0;
        gun.readyAt = now + 90 + random() % 110;
    }
}
} // namespace m1::tc_gun
