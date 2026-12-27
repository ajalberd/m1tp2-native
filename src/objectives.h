#pragma once
// Numbered objectives in a campaign battle. The main objective wins it, and the win is kept
// whatever happens afterwards. The others are extra targets in the same battle area. A hold has
// one at most: a place ahead of the line with an enemy platoon dug in.
// The planner is shared by the briefing map and the battle file, so both always agree.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace m1::objectives {
enum class Kind : uint8_t { Main, Bunkers, Site };
// Site types match the TOWN types of a map file. Zero is unknown ground.
enum Site { Position = 0, City = 1, Airfield = 4, Village = 5, Sam = 6, Depot = 7, Fuel = 8, Checkpoint = 9, Berms = 10 };
inline constexpr int maxGoals = 3, radius = 10; // grid squares of 100 m
// Enemy platoons at extra sites use these callsigns, clear of every other platoon.
inline constexpr int callsign = 23, perSite = 3;
inline constexpr int rewardCp = 3, damageCp = 1;

struct Goal {
    Kind kind = Kind::Main;
    int gx = 0, gz = 0;
    int type = Position;
    bool plain = false; // held by armor and infantry only
    char name[40]{};
};
struct Plan {
    Goal goals[maxGoals]{};
    int count = 0; // zero when the battle has only its stock objective
    bool hold = false; // the main objective is NATO's own ground
    bool push = false; // a hold against a full attack: it takes more to win, and the line can break
    int main() const {
        for (int i = 0; i < count; ++i) if (goals[i].kind == Kind::Main) return i;
        return -1;
    }
    int sites() const {
        int n = 0;
        for (int i = 0; i < count; ++i) n += goals[i].kind == Kind::Site;
        return n;
    }
};
inline const char* siteName(int type) {
    switch (type) {
        case City: case 2: return "Town";
        case Airfield: return "Airfield";
        case Village: case 3: return "Village";
        case Sam: return "SAM site";
        case Depot: return "Supply depot";
        case Fuel: return "Fuel depot";
        case Checkpoint: return "Checkpoint";
        case Berms: return "Berm line";
        default: return "Enemy position";
    }
}
// What the player gains, for the briefing and for the message in battle.
inline const char* effect(int type) {
    switch (type) {
        case Airfield: return "airfield open to NATO for 2 battles";
        case Sam: return "SAMs down for 2 battles";
        case Depot: return "enemy artillery down for 2 battles";
        case Fuel: return "enemy short of fuel for 2 battles";
        default: return "";
    }
}
// The same in a word or two, for the order's list. Empty for a site that is only ground.
inline const char* gain(int type) {
    switch (type) {
        case Airfield: return "opens airfield";
        case Sam: return "SAMs down";
        case Depot: return "artillery down";
        case Fuel: return "cuts fuel";
        default: return "";
    }
}
// The last objective counts most. Taking the main one wins with this share of the ground the
// battle can gain, and the sites beyond it hold the rest.
inline constexpr int mainShare = 40;
inline constexpr int pool = 130; // clearing everything gains this much of a plain win
// Holding the line is a full win by itself, and the place ahead of it comes on top. A garrison
// that is only shot up still brings part of that, by the vehicles it lost.
inline constexpr int holdBonus = 30, holdDamage = 15;
inline int share(const Plan& p, int i) {
    const int n = p.sites();
    if (i < 0 || i >= p.count || p.goals[i].kind == Kind::Bunkers) return 0;
    if (p.hold) return p.goals[i].kind == Kind::Main ? 100 : holdBonus;
    if (p.goals[i].kind == Kind::Main) return n ? mainShare : 100;
    return (100 - mainShare) / n;
}
// Ground and effect together, for the orders.
inline std::string worth(const Plan& p, int i) {
    std::string text = std::to_string(share(p, i)) + (p.hold ? "% more ground" : "% of the ground");
    if (const char* more = effect(p.goals[i].type); p.goals[i].kind == Kind::Site && more[0]) text += std::string(", ") + more;
    return text;
}
struct Candidate {
    int type = Position, gx = 0, gz = 0;
    const char* name = "";
};
struct Request {
    int blueX = 0, blueZ = 0, objX = 0, objZ = 0, boxX = 0, boxZ = 0;
    int extras = 1;             // sites besides the main objective
    bool bunkers = false;       // clear the approach first
    int bunkerX = 0, bunkerZ = 0;
    int mainType = Position;    // what already stands on the main objective
    unsigned avoid = 0;         // site types whose own vehicles would mix with the main targets
    const char* mainName = "";
};

inline Plan plan(const Request& r, const std::vector<Candidate>& sites) {
    Plan out;
    auto add = [&](Kind kind, int gx, int gz, int type, const char* name) {
        auto& g = out.goals[out.count++];
        g.kind = kind; g.gx = gx; g.gz = gz; g.type = type;
        std::snprintf(g.name, sizeof g.name, "%s", name && name[0] ? name : siteName(type));
    };
    if (r.bunkers) add(Kind::Bunkers, r.bunkerX, r.bunkerZ, Position, "Bunkers");
    add(Kind::Main, r.objX, r.objZ, r.mainType, r.mainName);

    float ax = float(r.objX - r.blueX), az = float(r.objZ - r.blueZ);
    const float al = std::max(1.f, std::hypot(ax, az));
    ax /= al; az /= al;
    // Room for the garrison inside the 10 km battle area, off the main objective and off our start.
    auto fits = [&](int gx, int gz) {
        if (std::max(std::abs(gx - r.boxX), std::abs(gz - r.boxZ)) > 40) return false;
        const float d = std::hypot(float(gx - r.objX), float(gz - r.objZ));
        if (d < 19 || d > 45 || std::hypot(float(gx - r.blueX), float(gz - r.blueZ)) < 24) return false;
        for (int i = 0; i < out.count; ++i) if (out.goals[i].kind == Kind::Site &&
            std::hypot(float(gx - out.goals[i].gx), float(gz - out.goals[i].gz)) < 19) return false;
        return true;
    };
    // Prefer a short move that keeps going forward.
    auto score = [&](int gx, int gz) {
        const float dx = float(gx - r.objX), dz = float(gz - r.objZ), d = std::hypot(dx, dz);
        return (dx * ax + dz * az) / d * 14.f - std::abs(d - 25) * .8f;
    };
    while (out.count < maxGoals && out.sites() < r.extras) {
        const Candidate* best = nullptr;
        float top = -1e9f;
        for (const auto& c : sites) {
            if (!fits(c.gx, c.gz)) continue;
            bool repeat = (c.type && c.type == r.mainType) || (r.avoid >> c.type & 1);
            for (int i = 0; i < out.count; ++i)
                repeat |= out.goals[i].kind == Kind::Site && out.goals[i].type == c.type;
            const bool target = c.type == Sam || c.type == Depot || c.type == Fuel || c.type == Airfield;
            const float s = score(c.gx, c.gz) + (target ? 12.f : 0.f) + (c.name[0] ? 18.f : 0.f) - (repeat ? 14.f : 0.f);
            if (s > top) { top = s; best = &c; }
        }
        // Only real places on the map. With none in reach the battle has fewer objectives.
        if (!best || top <= -22) break;
        add(Kind::Site, best->gx, best->gz, best->type, best->name);
        out.goals[out.count - 1].plain = r.avoid >> best->type & 1;
    }
    // A lone main objective is the stock battle.
    if (out.count < 2) out.count = 0;
    return out;
}

// Compass direction for a message. North is -Z and east is +X.
inline const char* compass(float dx, float dz) {
    static const char* const points[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return points[(int(std::lround(std::atan2(dx, -dz) / .78539816f)) + 8) & 7];
}

// The battle in progress. Goals can be completed in any order.
struct Progress {
    bool done[maxGoals]{};
    bool banked = false; // the main objective was won, so the battle counts as a win
    bool platoonLost = false; // the player's whole platoon died after that
    int garrison = 0, hit = 0; // on a hold: vehicles at the optional site, and how many are destroyed
    bool halved() const { return garrison && hit * 2 >= garrison; }
    int completed() const { return done[0] + done[1] + done[2]; }
    bool all(const Plan& p) const { return p.count && completed() >= p.count; }
    int next(const Plan& p) const {
        for (int i = 0; i < p.count; ++i) if (!done[i]) return i;
        return -1;
    }
};
// Part of a reward, by the share of the garrison that was destroyed.
inline int damaged(const Progress& p, int full) {
    return p.garrison > 0 ? (full * std::clamp(p.hit, 0, p.garrison) + p.garrison / 2) / p.garrison : 0;
}
// Ground a won battle brings home, as a percentage of a plain win.
inline int gained(const Plan& p, const Progress& done) {
    if (!p.sites()) return 100;
    if (p.hold) {
        for (int i = 0; i < p.count; ++i) if (p.goals[i].kind == Kind::Site && done.done[i]) return 100 + holdBonus;
        return 100 + damaged(done, holdDamage);
    }
    int sum = 0;
    for (int i = 0; i < p.count; ++i) if (done.done[i] || p.goals[i].kind == Kind::Main) sum += share(p, i);
    return std::min(100, sum) * pool / 100;
}
// The main objective is taken when no enemy vehicle is left in the circle and half of the main
// force is destroyed. Extra garrisons don't count, or a second objective would delay the win.
inline bool mainTaken(int inside, int dead, int total) { return total > 0 && !inside && dead * 2 >= total; }
// A full attack comes in waves, and half of it is dead before the second one arrives. It is beaten
// at 70% with nobody left on the way. After 15 minutes 70% is enough, or half with nobody on the way, and after
// 20 minutes half: a few stragglers must not hold up the win.
inline constexpr int beatenShare = 70, spentAfter = 900, overAfter = 1200; // percent, seconds
inline constexpr float comingM = 3500; // one this near to the line is still coming, even when it stands to shoot
inline bool attackBeaten(int inside, int dead, int total, int seconds, bool coming) {
    if (!mainTaken(inside, dead, total)) return false;
    const bool most = dead * 100 >= total * beatenShare, spent = seconds >= spentAfter;
    return coming ? (most && spent) || seconds >= overAfter : most || spent;
}
// The line breaks when enemy vehicles stay in the circle and half of our side is gone.
struct Line {
    enum State { Holds, Breaking, Broken };
    static constexpr int breach = 3, seconds = 30;
    int since = -1, ours = 0; // when it began to break, and the most vehicles we had
    State update(int second, int inside, int alive) {
        ours = std::max(ours, alive);
        if (inside < breach || alive * 2 > ours) { since = -1; return Holds; }
        if (since < 0) since = second;
        return second - since >= seconds ? Broken : Breaking;
    }
};

// Runtime, objectives.cpp.
inline Plan planned;
inline Progress now;
void installHooks();
void newBattle();
void frame();
void follow(const Plan& plan, const Progress& progress); // a wingman takes both from the host
bool active();
bool banked();
} // namespace m1::objectives
