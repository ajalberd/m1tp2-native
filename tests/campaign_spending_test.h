#pragma once
#include "campaign_spending.h"
#include <cassert>

inline void testCampaignSpending() {
    using namespace m1::dynamic;
    using namespace spending;
    assert(extraBudget(-1) == 0 && extraBudget(1) == 0);
    assert(extraBudget(2) == 1 && extraBudget(5) == 2 && extraBudget(500) == 3);
    DynamicEconomy eco{};
    eco.commandPoints = 6;
    eco.salvage = 4;
    const Pending order{17, 5, 2, 7, 3, true};
    assert(order.affordable(eco));
    auto pending = order;
    pending.extra = 4;
    assert(!pending.affordable(eco));
    pending.extra = -1;
    assert(!pending.affordable(eco));
    pending = order;
    eco.commandPoints = 5;
    assert(!pending.settle(eco, 17, 6, 2, 7));
    assert(eco.commandPoints == 5 && eco.salvage == 4);
    eco.commandPoints = 6;
    eco.salvage = 3;
    assert(!order.affordable(eco));
    eco.salvage = 4;

    m1::damage::Repairs saved{};
    saved.campaign = 17;
    saved.wins = 5;
    saved.hours = 10;
    saved.tank[0].heat[2] = 3;
    saved.rest[0] = 9;
    saved.tank[1].heat[1] = 1;
    auto preview = saved;
    advanceTo(preview, 15);
    assert(preview.tank[0].heat[2] == 2 && preview.rest[0] == 2);
    assert(accelerate(preview));
    assert(preview.tank[0].heat[2] == 1 && preview.rest[0] == 2 && !preview.tank[1].pending());
    assert(saved.tank[0].heat[2] == 3 && saved.rest[0] == 9);
    // Cancel or reload discards the in-memory order. Wrong campaign, turn or mission also expires it.
    pending = {};
    assert(!pending.settle(eco, 17, 6, 2, 7));
    pending = order;
    assert(!pending.settle(eco, 18, 6, 2, 7));
    pending = order;
    assert(!pending.settle(eco, 17, 5, 2, 7));
    pending = order;
    assert(!pending.settle(eco, 17, 6, 2, 8));
    assert(eco.commandPoints == 6 && eco.salvage == 4);

    pending = order;
    auto actual = saved;
    advanceTo(actual, 15);
    assert(pending.apply(actual) && !pending.apply(actual));
    assert(actual.tank[0].heat[2] == preview.tank[0].heat[2]);
    assert(pending.settle(eco, 17, 6, 2, 7));
    assert(!pending.settle(eco, 17, 6, 2, 7));
    assert(eco.commandPoints == 0 && eco.salvage == 0 && eco.validEconomy());

    // Normal recovery finished the work or the damage hook never ran. Only requisition is due.
    pending = order;
    eco.commandPoints = 7;
    eco.salvage = 5;
    advanceTo(actual, 27);
    assert(!pending.apply(actual));
    assert(pending.settle(eco, 17, 6, 2, 7));
    assert(eco.commandPoints == 1 && eco.salvage == 5);

    assert(supportCost(Barrage) == 2 && supportCost(AirCover) == 4);
    assert(supportCost(Rockets | AirCover) == kRocketsCp + kAirCoverCp);
    assert(!sellsSupport(0, false) && sellsSupport(1, false) && sellsSupport(2, false) && !sellsSupport(2, true));
    // Support shares the same purse as extra platoons and is charged once, after the battle.
    Pending guns{17, 5, 2, 7, 1, false};
    guns.support = Barrage | AirCover;
    assert(guns.cp() == 8);
    eco.commandPoints = 7;
    assert(!guns.affordable(eco));
    eco.commandPoints = 9;
    assert(guns.affordable(eco) && guns.settle(eco, 17, 6, 2, 7) && eco.commandPoints == 1);
    assert(!guns.settle(eco, 17, 6, 2, 7) && eco.commandPoints == 1);

    // Recon is paid at once, and only once for each mission.
    DynamicMission m{};
    assert(!recon(eco, m, 20));
    m.valid = 1;
    m.sectorIdx = 0;
    assert(!recon(eco, m, 20) && m.intelConfidence == 70);
    eco.commandPoints = 5;
    assert(recon(eco, m, 20) && eco.commandPoints == 3 && m.estimatedEnemy == 20 && m.validMission());
    assert(!recon(eco, m, 20) && eco.commandPoints == 3);
}
