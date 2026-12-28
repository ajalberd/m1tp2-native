#pragma once
#include "damage_model.h"
#include "dynamic_engine.h"

namespace m1::dynamic::spending {

inline constexpr int kCpPerPoint = 2;
inline constexpr int kMaxExtra = 3;
inline constexpr int kRepairCost = 4;
inline constexpr int kRepairHours = 12;

// Support for one battle, on top of what the mission already has. Settled with the platoons.
// The ammunition truck is called during the battle, the others before it.
enum Support : int { Barrage = 1, AirCover = 2, Resupply = 4, Rockets = 8 };
inline constexpr int kBarrageCp = 3, kAirCoverCp = 3, kResupplyCp = 3, kRocketsCp = 3;

// From Medium a mission comes with its mortars and one 155 mm battery. Attack helicopters and rocket launchers cost CP.
// Easy keeps all the fire support of the original game, and the battle that ends the war gets everything.
inline bool sellsSupport(int difficulty, bool finale) { return difficulty >= 1 && !finale; }
// Recon is paid at once: it shows the enemy before the player commits.
inline constexpr int kReconCp = 2, kReconIntel = 100;

inline int supportCost(int support) {
    return (support & Barrage ? kBarrageCp : 0) + (support & AirCover ? kAirCoverCp : 0) +
           (support & Resupply ? kResupplyCp : 0) + (support & Rockets ? kRocketsCp : 0);
}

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
        r.wait[i] = r.waiting(i, hours);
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
    int support = 0;

    int cp() const { return extra * kCpPerPoint + supportCost(support); }

    bool affordable(const DynamicEconomy& eco) const {
        return extra >= 0 && extra <= kMaxExtra && cp() <= eco.commandPoints &&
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
        eco.commandPoints -= order.cp();
        if (order.rush && order.applied) eco.salvage -= kRepairCost;
        return true;
    }
};

inline bool canRecon(const DynamicEconomy& eco, const DynamicMission& m) {
    return m.valid && m.intelConfidence < kReconIntel && eco.commandPoints >= kReconCp;
}

inline bool recon(DynamicEconomy& eco, DynamicMission& m, int enemyVehicles) {
    if (!canRecon(eco, m)) return false;
    eco.commandPoints -= kReconCp;
    m.intelConfidence = kReconIntel;
    m.estimatedEnemy = int16_t(enemyVehicles);
    return true;
}
} // namespace m1::dynamic::spending
