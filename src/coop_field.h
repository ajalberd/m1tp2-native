#pragma once
// The battlefield of a co-op battle. Every PC builds the same ground from the same map files.
// The host owns everything placed for the operation: dug-in positions, bunkers and numbered
// objectives. It sends them whole after each change. A wingman reports its own hits on a bunker.
// The PC that owns a vehicle decides its damage and tells the others about fires and wear.
#include "bunker.h"
#include "campaign_director.h"
#include "crew.h"
#include "dynamic_campaign.h"
#include "fieldworks.h"
#include "objectives.h"
#include "proving_grounds.h"
#include "resupply.h"
#include "vehicle_damage.h"
#include <cmath>
#include <functional>
#include <cstdint>
#include <cstring>

namespace m1::coop {
enum class Note : uint32_t { Field = 1, Hit = 2, Shot = 3, Flash = 4, Damage = 5, Platoon = 6, Crew = 7, Ready = 8,
                              Burst = 9, Call = 10, Guns = 11, Supply = 12, SupplyCall = 13, Over = 14, Word = 15,
                              Order = 16, Targets = 17, War = 18, RangeLine = 19, Range = 20, HeavyGun = 21, Hatch = 22, Near = 23 };
// Ready: a wingman's battle has started and wants everything in it, without waiting for the next full update.

struct Field {
    static constexpr uint32_t maxWorks = 64, maxBunkers = 32;
    struct Work { uint32_t kind; float x, z, dx, dz, length; };
    struct Fort {
        uint32_t id;
        float x, y, z, fx, fz;
        uint32_t reinforced, friendly, breaches, hitAt, stunned, firingAt; // hitAt: ticks ago on the wire
    };
    struct Goal { uint32_t kind; int32_t type, gx, gz; uint32_t plain, done; char name[40]; };

    Note note = Note::Field;
    uint32_t ground = 0; // checksum of the relief, forests and roads
    uint32_t works = 0, bunkers = 0, goals = 0, banked = 0;
    uint32_t hold = 0, garrison = 0, hit = 0; // see objectives::Progress, and 2 is a hold against a full attack
    Work work[maxWorks]{};
    Fort fort[maxBunkers]{};
    Goal goal[objectives::maxGoals]{};

    bool valid() const {
        if (note != Note::Field || works > maxWorks || bunkers > maxBunkers || goals > uint32_t(objectives::maxGoals) || banked > 1 ||
            hold > 2 || garrison > 64 || hit > garrison)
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
static_assert(sizeof(Field) == 36 + 64 * 24 + 32 * 48 + 3 * 64);
struct Hit { Note note = Note::Hit; uint32_t shelter = 0; int32_t weapon = 0; };
struct Shot { Note note = Note::Shot; float x = 0, z = 0; };
struct Flash { Note note = Note::Flash; uint32_t id = 0; }; // a wingman's main gun fired
// A round that comes close to a vehicle another PC runs. Its crew reacts there. delay: ticks until it arrives.
struct Near {
    Note note = Note::Near;
    uint32_t victim = 0, shooter = 0;
    int32_t delay = 0;
    float x = 0, z = 0;
    uint32_t hit = 0;
    bool valid() const { return victim && shooter && victim != shooter && delay >= 0 && delay <= 3000 && x >= 0 && x <= 192000 && z >= 0 && z <= 192000 && hit <= 1; }
};
struct Hatch { Note note = Note::Hatch; uint32_t id = 0, up = 0, aims = 0; int32_t turned = 0; }; // a player's commander, on change and every few seconds
struct HeavyGun { Note note = Note::HeavyGun; uint32_t id = 0; }; // a round from a commander's .50 cal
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
// Where a heavy round or an artillery shell came down. Only the PC that flies the round works that out.
struct Burst {
    Note note = Note::Burst;
    int32_t weapon = 0;
    uint32_t shooter = 0, struck = 0; // vehicle ids, 0 for none
    int32_t x = 0, y = 0, z = 0;      // game units
    uint32_t artillery = 0;
    bool valid() const {
        auto coord = [](int32_t v) { return v >= 0 && v < 192000 * 256; };
        return note == Note::Burst && weapon >= 0 && weapon < 69 && coord(x) && coord(z) &&
               y > -10000 * 256 && y < 10000 * 256 && artillery <= 1;
    }
};
// A battery or an air controller on the radio. The game only plays it on the host.
struct Call {
    Note note = Note::Call;
    uint32_t side = 0, phrase = 0;
    int32_t args[8]{};
    bool valid() const {
        if (note != Note::Call || (side != 0x8000 && side != 0x4000) || !phrase || phrase >= 128) return false;
        for (auto a : args) if (a < 0 || a > 511) return false; // each picks a clip
        return true;
    }
};
struct Supply { Note note = Note::Supply; resupply::Status truck; }; // the ammunition truck, from the host
// What the host's screen says about the battle. A wingman has no campaign to read it from.
struct Word { Note note = Note::Word; uint32_t time = 0; char text[160]{}; };
struct Order { Note note = Note::Order; DirectorOpInfo op; };
struct Targets { Note note = Note::Targets; DirectorHvtStatus hvt; };
// The campaign after the battle, for the same report the host reads. Goes to everyone in the session.
struct War {
    Note note = Note::War;
    char world[16]{};
    dynamic::DynamicCampaignSlot slot;
    dynamic::LastBattleReport report;
    bool valid() const {
        auto ends = [](auto& s) { return std::memchr(s, 0, sizeof s) != nullptr; };
        bool ok = note == Note::War && ends(world) && slot.validSlot() && slot.worldInitialized && report.goalCount <= 3 && report.front < 4 &&
                  (report.sectorIdx < dynamic::kMaxSectors || report.sectorIdx == dynamic::kNoSector) && ends(report.title) &&
                  ends(report.sectorName) && ends(report.blueName) && ends(report.redName) && ends(report.eventText);
        for (auto s : report.prevSector) ok = ok && (s < dynamic::kMaxSectors || s == dynamic::kNoSector);
        for (auto& name : report.goalName) ok = ok && ends(name);
        return ok;
    }
};
// The practice range: a line of the shared hit feed, and the settings the host can change during the exercise.
struct RangeLine { Note note = Note::RangeLine; range::Line line; };
struct Range { Note note = Note::Range; char setup[256]{}; };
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
                                   uint32_t(s.breaches), s.lastHit, s.stunned, s.firingAt};
    }
    const auto& plan = objectives::planned;
    out.goals = uint32_t(plan.count);
    out.banked = objectives::now.banked;
    out.hold = plan.push ? 2 : plan.hold;
    out.garrison = uint32_t(std::clamp(objectives::now.garrison, 0, 64));
    out.hit = uint32_t(std::clamp(objectives::now.hit, 0, int(out.garrison)));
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
        s.stunned = f.stunned; s.lastHit = now - f.hitAt; s.firingAt = f.firingAt;
        if (s.breaches > breaches) news.emplace_back(f.id, false);
        else if (was && !stunned && !s.destroyed() && s.suppressed(now)) news.emplace_back(f.id, true);
        bunker::sites.push_back(s);
    }
    for (const auto& n : news) struck(n.first, n.second);
}

bool installSupport(); // once, before a battle
void fieldTick();     // main thread, every pump
void fieldReset();    // before a battle on every PC, and when the session ends
void fieldNote(uint32_t from, const void* data, uint32_t len);
// A wingman's round struck a shelter. True when the host will decide what it did.
bool reportHit(uint32_t shelter, int weapon);
// Something fired from under a net and gave the place away.
void shareShot(float x, float z);
// A main gun flash. Enemy crews see the shooter for a while at night.
void shareFlash(uint32_t shooter);
bool shareNear(uint32_t victim, uint32_t shooter, int delay, float x, float z, bool hit); // false when this PC runs the victim
void shareHeavyGun(uint32_t shooter);
void shareHatch(uint32_t id, bool up, bool aims, int32_t turned); // turned: the cupola from the turret
bool hatchUp(uint32_t id);                                                    // on another PC
void hatches(const std::function<void(uint32_t id, bool up, bool aims, int32_t turned)>& see); // of the other players' tanks
void shareDamage(const damage::Report& r);
void shareBurst(const Burst& b);
void shareCall(const Call& c); // host
void shareGuns();              // host: our barrage has begun
void shareWord(const char* text, uint32_t time = 2200); // host: a line that everyone should see
void shareOver();                                       // host: is leaving the battle
void shareWar();                                        // host: after the campaign has taken the result
const War* war();                                       // the last battle's report, nullptr when there is none
bool takeWarNews();                                     // true once for each report from the host
const DirectorOpInfo* order();                          // wingman: nullptr until the host has sent it
const DirectorHvtStatus* targets(bool take);
void shareLine(const range::Line& line);
void shareRange(); // host
void shareSupplyCall();        // wingman: wants the ammunition truck
void shareCrew(uint32_t slot, const crew::Performance& done);
const Platoon* platoon(); // wingman: nullptr until the host has sent it
} // namespace m1::coop
