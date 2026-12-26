#pragma once
#include "formations.h"

namespace m1::dynamic {

// One battle only. Native callsigns (PLATOON field 9) identify platoons
// independently on each side. Only roster platoons can debit a formation.
struct BattleManifest {
    BattleLoss blueTotal{}, redTotal{}, blueRoster{}, redRoster{};

    // Register each emitted platoon once. A missing, ambiguous or independent
    // callsign still contributes to the battlefield totals at debrief.
    // `pool` is the unit type the formation pays with when the platoon fights in another model.
    void add(Side side, int slot, int pid, bool roster, int count = 0, int pool = -1) {
        if (slot < 0 || slot >= kSlots) return;
        auto& p = platoons[int(side)][slot];
        if (p.used) {
            p.size = 0;
            return;
        }
        p.used = true;
        if (!roster || count < 0) return;
        // The player's pid 0 and the AI's pid 1 use the same four M1A2s.
        for (const auto& m : kPlatoonMap) {
            if (m.pid != (pid == 0 ? 1 : pid)) continue;
            if (m.size > sizeof p.models) return;
            p.pool = pool >= 0 ? uint8_t(pool) : m.unitType;
            p.size = count ? uint8_t(std::min(count, int(m.size))) : m.size;
            std::fill_n(p.models, p.size, m.unitType);
            // Mixed rows in the v1.2 platoon table at 0x4847E0. The OOB
            // draws the entire platoon from one pool, including its variants.
            if (pid == 2) p.models[0] = 89;
            if (pid == 3) p.models[0] = 93;
            if (pid == 56) p.models[2] = p.models[3] = 49;
            if (pid == 60) p.models[3] = 38;
            return;
        }
    }

    BattleLoss deployed(Side side) const {
        BattleLoss out{};
        for (const auto& p : platoons[int(side)]) out.add(p.pool, p.size);
        return out;
    }

    void recordDeath(Side side, int slot, int unitType) {
        (side == Side::Blue ? blueTotal : redTotal).add(unitType);
        if (slot < 0 || slot >= kSlots || unitType < 0 || unitType >= BattleLoss::kUnits) return;
        auto& p = platoons[int(side)][slot];
        for (int i = 0; i < p.size; ++i) {
            if (p.models[i] != unitType) continue;
            p.models[i] = kUnitUnused;
            (side == Side::Blue ? blueRoster : redRoster).add(p.pool);
            return;
        }
    }

private:
    static constexpr int kSlots = 24;
    struct Platoon {
        bool used = false;
        uint8_t pool = kUnitUnused;
        uint8_t size = 0;
        uint8_t models[4]{};
    };
    Platoon platoons[2][kSlots]{};
};

} // namespace m1::dynamic
