#pragma once
// Main gun rounds for the player's own tanks, picked on the Task force page.
#include <algorithm>
#include <cstdio>

namespace m1::loadout {
enum Round { Sabot, Heat, Mpat, Staff, Rounds };
inline constexpr int firstWeapon = 22;      // 22 APFSDS, 23 HEAT, 24 MPAT, 25 STAFF
inline constexpr int racks = 40;            // stock 20 + 12 + 4 + 4
inline constexpr int least[Rounds] = {4, 0, 0, 0}, most[Rounds] = {40, 36, 20, 8};
inline constexpr const char* names[Rounds] = {"Sabot", "HEAT", "MPAT", "STAFF"};
inline constexpr const char* uses[Rounds] = {"Tanks", "Bunkers, trucks, APCs", "Helicopters, APCs", "Tanks, from above"};

struct Load {
    int n[Rounds]{20, 12, 4, 4};
    bool operator==(const Load& o) const { return std::equal(n, n + Rounds, o.n); }
    bool valid() const {
        int sum = 0;
        for (int i = 0; i < Rounds; ++i) {
            if (n[i] < least[i] || n[i] > most[i]) return false;
            sum += n[i];
        }
        return sum == racks;
    }
    // The racks stay full: a round more of one kind replaces the kind carried most, and a round
    // less makes room for sabot, or for HEAT when the sabot itself is cut.
    bool change(int kind, int by) {
        if (kind < 0 || kind >= Rounds || (by != 1 && by != -1)) return false;
        int other = kind == Sabot ? Heat : Sabot;
        if (by > 0) {
            other = -1;
            for (int i = 0; i < Rounds; ++i)
                if (i != kind && n[i] > least[i] && (other < 0 || n[i] > n[other])) other = i;
            if (other < 0) return false;
        }
        Load next = *this;
        next.n[kind] += by;
        next.n[other] -= by;
        if (!next.valid()) return false;
        *this = next;
        return true;
    }
};

enum Preset { Balanced, TankKiller, BunkerBuster, Presets };
struct Named { const char* name; Load load; };
inline constexpr Named presets[Presets] = {
    {"Balanced", {{20, 12, 4, 4}}}, {"Tank killer", {{28, 4, 2, 6}}}, {"Bunker buster", {{12, 20, 6, 2}}}};
inline int presetOf(const Load& l) {
    for (int i = 0; i < Presets; ++i) if (presets[i].load == l) return i;
    return -1;
}
// What the known enemy calls for. Tanks and vehicles are counts, bunkers from the prepared line.
inline Preset suggest(int tanks, int vehicles, int bunkers) {
    if (vehicles > 0 && tanks * 2 >= vehicles) return TankKiller;
    return bunkers > 0 ? BunkerBuster : Balanced;
}
inline bool parse(const char* text, Load& out) {
    Load l;
    if (!text || std::sscanf(text, "%d %d %d %d", &l.n[0], &l.n[1], &l.n[2], &l.n[3]) != 4 || !l.valid()) return false;
    out = l;
    return true;
}
} // namespace m1::loadout
