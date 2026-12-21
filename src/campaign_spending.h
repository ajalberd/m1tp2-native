#pragma once
#include "damage_model.h"
#include "dynamic_engine.h"

namespace m1::dynamic::spending {

inline constexpr int kCpPerPoint = 2;
inline constexpr int kMaxExtra = 3;
inline constexpr int kRepairCost = 4;
inline constexpr int kRepairHours = 12;

inline int extraBudget(int cp) {
    return std::clamp(cp / kCpPerPoint, 0, kMaxExtra);
}

// Both the preview and the deployment start with the same saved record.
// Apply passive recovery first so salvage never buys work already completed.
inline void advanceTo(damage::Repairs& r, int hours) {
    if (hours <= r.hours) return;
    for (int i = 0; i < 4; ++i) {
        uint8_t carry = 0;
        r.tank[i] = r.rested(i, hours, carry);
        r.rest[i] = carry;
    }
    r.hours = hours;
}

inline bool accelerate(damage::Repairs& r) {
    bool changed = false;
    for (auto& tank : r.tank) {
        if (!tank.pending()) continue;
        tank.repair(kRepairHours / 12);
        changed = true;
    }
    return changed;
}

// Ephemeral order. No money or repair file changes while viewing orders,
// cancelling the native briefing or reloading a campaign.
struct Pending {
    uint32_t campaign = 0;
    int battle = 0, mission = -1, sector = -1;
    int extra = 0;
    bool rush = false, applied = false;

    bool affordable(const DynamicEconomy& eco) const {
        return extra >= 0 && extra <= extraBudget(eco.commandPoints) &&
               (!rush || eco.salvage >= kRepairCost);
    }

    bool apply(damage::Repairs& r) {
        if (!rush || applied || !campaign || r.campaign != campaign || r.wins + r.losses != battle)
            return false;
        applied = accelerate(r);
        return applied;
    }

    bool settle(DynamicEconomy& eco, uint32_t key, int completed, int index, int target) {
        const auto order = *this;
        *this = {};
        if (!order.campaign || order.campaign != key || completed != order.battle + 1 ||
            order.mission != index || order.sector != target || !order.affordable(eco))
            return false;
        eco.commandPoints -= order.extra * kCpPerPoint;
        if (order.rush && order.applied) eco.salvage -= kRepairCost;
        return true;
    }
};
} // namespace m1::dynamic::spending
