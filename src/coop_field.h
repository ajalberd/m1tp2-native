#pragma once
// The battlefield of a co-op battle. Every PC builds the same ground from the same map files.
// The host owns everything placed for the operation: dug-in positions, bunkers and numbered
// objectives. It sends them whole after each change. A wingman reports its own hits on a bunker.
// The PC that owns a vehicle decides its damage and tells the others about fires and wear.
#include "bunker.h"
#include "crew.h"
#include "fieldworks.h"
#include "objectives.h"
#include "vehicle_damage.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace m1::coop {
enum class Note : uint32_t { Field = 1, Hit = 2, Shot = 3, Flash = 4, Damage = 5, Platoon = 6, Crew = 7, Ready = 8 };
// Ready: a wingman's battle has started and wants everything in it, without waiting for the next full update.

struct Field {
    static constexpr uint32_t maxWorks = 64, maxBunkers = 8;
    struct Work { uint32_t kind; float x, z, dx, dz, length; };
    struct Fort {
        uint32_t id;
        float x, y, z, fx, fz;
        uint32_t reinforced, friendly, breaches, hitAt, stunned; // hitAt: ticks ago on the wire
    };
    struct Goal { uint32_t kind; int32_t type, gx, gz; uint32_t plain, done; char name[40]; };

    Note note = Note::Field;
    uint32_t ground = 0; // checksum of the relief, forests and roads
    uint32_t works = 0, bunkers = 0, goals = 0, banked = 0;
    Work work[maxWorks]{};
    Fort fort[maxBunkers]{};
    Goal goal[objectives::maxGoals]{};

    bool valid() const {
        if (note != Note::Field || works > maxWorks || bunkers > maxBunkers || goals > uint32_t(objectives::maxGoals) || banked > 1)
            return false;
        auto coord = [](float v) { return v >= 0 && v <= 192000; };
        auto unit = [](float x, float z) { return std::abs(x * x + z * z - 1) < .02f; };
        for (uint32_t i = 0; i < works; ++i) {
            const auto& w = work[i];
            if (w.kind > 2 || !coord(w.x) || !coord(w.z) || !unit(w.dx, w.dz) || !(w.length >= 4 && w.length <= 500)) return false;
        }
        for (uint32_t i = 0; i < bunkers; ++i) {
            const auto& f = fort[i];
            if (!f.id || !coord(f.x) || !coord(f.z) || !(std::abs(f.y) < 10000) || !unit(f.fx, f.fz) ||
                f.reinforced > 1 || f.friendly > 1 || f.stunned > 1 || f.breaches > 2) return false;
        }
        for (uint32_t i = 0; i < goals; ++i) {
            const auto& g = goal[i];
            if (g.kind > 2 || g.type < 0 || g.type > 10 || g.gx < 0 || g.gx > 1920 || g.gz < 0 || g.gz > 1920 ||
                g.plain > 1 || g.done > 1 || !g.name[0] || g.name[sizeof g.name - 1]) return false;
            for (const char* p = g.name; *p; ++p) if (*p < ' ' || *p > '~') return false;
        }
        return true;
    }
};
static_assert(sizeof(Field) == 24 + 64 * 24 + 8 * 44 + 3 * 64);
struct Hit { Note note = Note::Hit; uint32_t shelter = 0; int32_t weapon = 0; };
struct Shot { Note note = Note::Shot; float x = 0, z = 0; };
struct Flash { Note note = Note::Flash; uint32_t id = 0; }; // a wingman's main gun fired
struct Damage { Note note = Note::Damage; damage::Report report; };
// The crews and the wear their tanks bring to this battle, from the host's campaign.
struct Platoon {
    Note note = Note::Platoon;
    uint32_t crews = 0;
    crew::Member roster[4][4]{};
    damage::Wear wear[4]{};
    bool valid() const {
        if (note != Note::Platoon || crews > 1) return false;
        for (int t = 0; t < 4; ++t) {
            if (!wear[t].valid()) return false;
            for (int r = 0; r < 4; ++r) if (crews && !roster[t][r].valid(t, r)) return false;
        }
        return true;
    }
};
struct Crew { Note note = Note::Crew; uint32_t slot = 0; crew::Performance done; };

// Host: the battle as it stands, with hitAt as the tick of the last hit.
inline Field describe(uint32_t ground) {
    Field out;
    out.ground = ground;
    for (size_t i = fieldworks::fromMap; i < fieldworks::active.size() && out.works < Field::maxWorks; ++i) {
        const auto& p = fieldworks::active[i];
        out.work[out.works++] = {uint32_t(p.kind), p.x, p.z, p.dx, p.dz, p.length};
    }
    for (const auto& s : bunker::sites) {
        if (out.bunkers >= Field::maxBunkers) break;
        out.fort[out.bunkers++] = {s.id, s.base.x, s.base.y, s.base.z, s.fx, s.fz, s.reinforced, s.friendly,
                                   uint32_t(s.breaches), s.lastHit, s.stunned};
    }
    const auto& plan = objectives::planned;
    out.goals = uint32_t(plan.count);
    out.banked = objectives::now.banked;
    for (int i = 0; i < plan.count; ++i) {
        const auto& g = plan.goals[i];
        auto& w = out.goal[i];
        w.kind = uint32_t(g.kind); w.type = g.type; w.gx = g.gx; w.gz = g.gz;
        w.plain = g.plain; w.done = objectives::now.done[i];
        std::memcpy(w.name, g.name, sizeof w.name);
        for (char& c : w.name) if (c && (c < ' ' || c > '~')) c = ' ';
    }
    return out;
}
// Wingman: replace the placed works and bunkers. struck(id, light) follows each new hit.
template <class Struck>
void apply(const Field& in, uint32_t now, Struck struck) {
    auto& works = fieldworks::active;
    const std::vector<fieldworks::Placement> old(works.begin() + std::min(fieldworks::fromMap, works.size()), works.end());
    works.resize(std::min(fieldworks::fromMap, works.size()));
    for (uint32_t i = 0; i < in.works; ++i) {
        const auto& w = in.work[i];
        fieldworks::Placement p{fieldworks::Kind(w.kind), w.x, w.z, w.dx, w.dz, w.length};
        for (const auto& o : old) if (o.kind == p.kind && o.x == p.x && o.z == p.z) { p.revealed = o.revealed; p.fired = o.fired; }
        works.push_back(p);
    }
    const auto before = std::exchange(bunker::sites, {});
    std::vector<std::pair<uint32_t, bool>> news;
    for (uint32_t i = 0; i < in.bunkers; ++i) {
        const auto& f = in.fort[i];
        bunker::Site s;
        const bunker::Site* was = nullptr;
        for (const auto& o : before) if (o.id == f.id) was = &o;
        if (was) s = *was; // the gun direction is tracked here
        const bool stunned = was && was->suppressed(now);
        const int breaches = was ? was->breaches : int(f.breaches);
        s.id = f.id; s.base = {f.x, f.y, f.z}; s.fx = f.fx; s.fz = f.fz;
        s.reinforced = f.reinforced; s.friendly = f.friendly; s.breaches = int(f.breaches);
        s.stunned = f.stunned; s.lastHit = now - f.hitAt;
        if (s.breaches > breaches) news.emplace_back(f.id, false);
        else if (was && !stunned && !s.destroyed() && s.suppressed(now)) news.emplace_back(f.id, true);
        bunker::sites.push_back(s);
    }
    for (const auto& n : news) struck(n.first, n.second);
}

void fieldTick();     // main thread, every pump
void fieldReset();    // before a battle on every PC, and when the session ends
void fieldNote(uint32_t from, const void* data, uint32_t len);
// A wingman's round struck a shelter. True when the host will decide what it did.
bool reportHit(uint32_t shelter, int weapon);
// Something fired from under a net and gave the place away.
void shareShot(float x, float z);
// A main gun flash. Enemy crews see the shooter for a while at night.
void shareFlash(uint32_t shooter);
void shareDamage(const damage::Report& r);
void shareCrew(uint32_t slot, const crew::Performance& done);
const Platoon* platoon(); // wingman: nullptr until the host has sent it
} // namespace m1::coop
