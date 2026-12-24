#pragma once
// Strategic rules shared by the running campaign and the standalone simulator.
#include "dynamic_campaign.h"
#include "strongpoint.h"
#include "objectives.h"

namespace m1::dynamic {

inline ActiveMission missionAt(const DynamicCampaignSlot& s, int idx) {
    ActiveMission out{};
    if (idx < 0 || idx >= kMaxMissions || !s.missions[idx].valid) return out;
    const auto& m = s.missions[idx];
    if (m.sectorIdx >= kMaxSectors || !s.sectors[m.sectorIdx].valid) return out;
    const auto& sec = s.sectors[m.sectorIdx];
    out.valid         = true;
    out.missionIdx    = uint8_t(idx);
    out.sectorIdx     = m.sectorIdx;
    out.sectorKind    = sec.kind;
    out.front         = m.front;
    out.redFormation  = m.redFormation;
    out.blueFormation = m.blueFormation;
    out.opKind        = m.opKind;
    out.rewardCp      = m.rewardCp;
    out.finale        = isFinale(m);
    out.gx            = sec.gx;
    out.gz            = sec.gz;
    // Attacks come from the sector behind this one, enemy offensives from the one beyond it.
    // At either end of a corridor, continue the line through the only neighbour.
    const int step = m.opKind == 2 ? 1 : -1;
    auto neighbour = [&](int d) { return sectorIndex(sec.front, sec.depth + d); };
    if (int i = neighbour(step); i >= 0 && s.sectors[i].valid) {
        out.axisX = int16_t(s.sectors[i].gx - sec.gx);
        out.axisZ = int16_t(s.sectors[i].gz - sec.gz);
    } else if (i = neighbour(-step); i >= 0 && s.sectors[i].valid) {
        out.axisX = int16_t(sec.gx - s.sectors[i].gx);
        out.axisZ = int16_t(sec.gz - s.sectors[i].gz);
    }
    out.fortified     = sec.fortified;
    out.owner         = sec.owner;
    out.control       = sec.control;
    out.damage        = sec.damage;
    out.intel         = m.intelConfidence;
    std::snprintf(out.title, sizeof out.title, "%s", m.title);
    std::snprintf(out.sectorName, sizeof out.sectorName, "%s", sec.name);
    if (m.redFormation < kMaxFormations && s.formations[m.redFormation].valid)
        std::snprintf(out.redName, sizeof out.redName, "%s", s.formations[m.redFormation].name);
    if (m.blueFormation < kMaxFormations && s.formations[m.blueFormation].valid)
        std::snprintf(out.blueName, sizeof out.blueName, "%s", s.formations[m.blueFormation].name);
    return out;
}

struct BattleResult {
    bool won = false, kia = false, bonusAdvance = false;
    int blueTotal = 0, redTotal = 0, airKills = 0;
    BattleLoss blueRoster{}, redRoster{};
    int strongpoints = 0;
    objectives::Plan goals{};
    objectives::Progress progress{};
    int fuelBurned = 0; // by a raid on a fuel site, in the units of fuel::kFull
};
// Plain ground taken near the sector in a lost battle is worth this much control of it.
inline constexpr int siteControl = 6;

struct Resolution {
    LastBattleReport report{};
    Commitments busy = 0;
};

// The calling code has already advanced the clock and recorded the W/L.
// Remove the committed offer before processing any strategic time it took.
inline Resolution resolveOperation(DynamicCampaignSlot& s, const ActiveMission& mission, const BattleResult& battle) {
    Resolution result{};
    auto& rep = result.report;
    const bool victory = battle.won && !battle.kia;
    const int front = mission.valid ? mission.front : s.playerFront;
    const int sector = mission.valid ? mission.sectorIdx : activeSectorForFront(s.sectors, front);
    if (sector < 0 || sector >= kMaxSectors || !s.sectors[sector].valid) return result;
    auto& sec = s.sectors[sector];
    for (auto& m : s.missions)
        if (m.valid && m.front == front && m.sectorIdx == sector) m.valid = 0;
    rep.hasBattle = true;
    rep.won = battle.won;
    rep.kia = battle.kia;
    rep.finale = mission.finale;
    rep.platoonLost = victory && battle.progress.platoonLost;
    rep.front = uint8_t(front);
    rep.opKind = mission.opKind;
    rep.blueBattleLosses = int16_t(battle.blueTotal);
    rep.redBattleLosses = int16_t(battle.redTotal);
    rep.redAirLosses = int16_t(battle.airKills);
    rep.sectorIdx = uint8_t(sector);
    rep.ctrlBefore = sec.control;
    rep.ownerBefore = sec.owner;
    std::snprintf(rep.title, sizeof rep.title, "%s", mission.valid ? mission.title : "Sector Engagement");
    std::snprintf(rep.sectorName, sizeof rep.sectorName, "%s", sec.name);

    // Never substitute another unit after a battle. Only the deployed unit
    // can incur losses, withdraw or trigger a breakthrough.
    auto charge = [&](Side side, int idx, const BattleLoss& losses) {
        if (!mission.valid) idx = pickMissionFormation(s.formations, side, front);
        if (idx < 0 || idx >= kMaxFormations) return false;
        auto& f = s.formations[idx];
        if (!f.valid || f.side != uint8_t(side) || !f.totalAlive()) return false;
        result.busy |= formationBit(idx);
        const bool blue = side == Side::Blue;
        const auto ls = applyLosses(f, losses, blue == victory, s.lastBattles);
        (blue ? s.lastBlueFormation : s.lastRedFormation) = uint8_t(idx);
        (blue ? rep.blueLosses : rep.redLosses) = int16_t(ls.removed);
        (blue ? rep.blueAlive : rep.redAlive) = int16_t(f.totalAlive());
        (blue ? rep.blueMax : rep.redMax) = int16_t(f.totalMax());
        std::snprintf(blue ? rep.blueName : rep.redName, sizeof rep.blueName, "%s", f.name);
        return ls.depleted;
    };
    charge(Side::Blue, mission.blueFormation, battle.blueRoster);
    const bool wiped = charge(Side::Red, mission.redFormation, battle.redRoster);
    // Broken positions stay broken, win or lose. The enemy digs new ones over time.
    // Settle this first, so the ground gained counts the works that are left.
    rep.strongpoints = uint8_t(std::clamp(battle.strongpoints, 0, strongpoint::maxPosts));
    rep.fortBefore = sec.fortified;
    sec.fortified = uint8_t(std::max(0, sec.fortified - rep.strongpoints));
    rep.fortAfter = sec.fortified;
    s.ensureLedger();
    int burned = battle.fuelBurned;
    rep.goalCount = uint8_t(battle.goals.count);
    rep.goalMain = uint8_t(std::max(0, battle.goals.main()));
    rep.goalHold = battle.goals.hold;
    rep.guards = uint8_t(std::clamp(battle.progress.garrison, 0, 255));
    rep.guardsHit = uint8_t(std::clamp(battle.progress.hit, 0, int(rep.guards)));
    rep.guardGround = uint8_t(objectives::damaged(battle.progress, objectives::holdDamage));
    for (int i = 0; i < battle.goals.count; ++i) {
        const auto& g = battle.goals.goals[i];
        rep.goalDone[i] = battle.progress.done[i];
        rep.goalKind[i] = uint8_t(g.kind);
        rep.goalType[i] = uint8_t(g.type);
        rep.goalShare[i] = uint8_t(objectives::share(battle.goals, i));
        std::snprintf(rep.goalName[i], sizeof rep.goalName[i], "%s", g.name);
        if (g.kind == objectives::Kind::Main) continue;
        if (!rep.goalDone[i]) {
            if (!battle.goals.hold) continue;
            // A garrison that was only shot up. A win counts it in the ground gained.
            if (battle.progress.halved()) rep.goalCp += objectives::damageCp;
            if (!victory) sec.control = uint8_t(std::min(100, sec.control + objectives::damaged(battle.progress, siteControl / 2)));
            continue;
        }
        rep.goalCp += objectives::rewardCp;
        if (g.type == objectives::Fuel) burned += fuel::kSite;
        const bool target = g.type == objectives::Sam || g.type == objectives::Depot ||
                            g.type == objectives::Fuel || g.type == objectives::Airfield;
        if (!victory && g.kind == objectives::Kind::Site && (!target || battle.goals.hold)) sec.control = uint8_t(std::min(100, sec.control + siteControl));
    }
    rep.fuelBurned = int16_t((s.ledger.burn(Side::Red, burned) + 5) / 10);
    for (Side side : {Side::Blue, Side::Red}) s.ledger.burn(side, fuel::kBattle);
    rep.goalCp = int16_t(std::min(500 - s.economy.commandPoints, int(rep.goalCp)));
    s.economy.commandPoints += rep.goalCp;
    auto out = applyBattleToSectorIndex(s.sectors, sector, victory, battle.blueTotal + battle.redTotal,
                                        battle.bonusAdvance || wiped, wiped, objectives::gained(battle.goals, battle.progress),
                                        rep.platoonLost);
    // The war ends in the capital, and only with a platoon left to hold it.
    if (mission.finale && victory && !rep.platoonLost) {
        out.flipped = rep.ownerBefore != uint8_t(SectorOwner::Blue);
        sec.control = 100;
        sec.owner = uint8_t(SectorOwner::Blue);
        s.warEnd = DynamicCampaignSlot::Victory;
    }
    rep.ctrlAfter = sec.control;
    rep.ownerAfter = sec.owner;
    rep.flipped = out.flipped;
    s.lastBattleSector = rep.sectorIdx;
    s.playerFront = front;
    if (victory) {
        rep.rewardCp = int16_t(std::min(500 - s.economy.commandPoints, std::max(1, int(mission.rewardCp))));
        // Wrecks from local defenders can be recovered too.
        rep.salvage = int16_t(std::min(500 - s.economy.salvage, battle.redTotal));
        s.economy.commandPoints += rep.rewardCp;
        s.economy.salvage += rep.salvage;
    }
    const char* city = s.sectors[capitalSector(s.theaterId)].name;
    char news[96] = "";
    switch (s.settleWar()) {
        case War::Won:   std::snprintf(news, sizeof news, "The war is over. NATO has won."); break;
        case War::Lost:  std::snprintf(news, sizeof news, "The war is lost. The enemy overran the theater."); break;
        case War::Final: std::snprintf(news, sizeof news, "The road to %s is open. One battle ends the war.", city); break;
        default: break;
    }
    if (news[0]) s.economy.setEvent(EventKind::VetRecovery, news);
    return result;
}

struct TickResult {
    FormationTickSummary formations{};
    AiTickSummary ai{};
    int expired = 0;
};

inline TickResult advanceStrategicTick(DynamicCampaignSlot& s, int tick, Commitments busy = 0) {
    s.ensureWorld();
    TickResult result{};
    result.expired = expireMissions(s.missions, s.sectors, s.economy, tick);
    result.formations = tickFormations(s.formations, s.fuelShort(Side::Red), s.theater.artyDisruptedTurns,
                                       s.fuelShort(Side::Blue));
    result.ai = tickStrategicAi(s.formations, s.sectors, s.economy, s.playerFront, tick, s.difficulty, true, busy);
    s.tickFuel(tick);
    // No new orders are offered mid-operation. An offscreen battle may
    // supersede an ignored objective before its deadline, however.
    if (busy && tick < s.clock.lastTick) {
        for (auto& m : s.missions)
            if (m.valid && activeSectorForFront(s.sectors, m.front) != m.sectorIdx) m.valid = 0;
    } else {
        s.repairMissionBoard(tick);
    }
    return result;
}

} // namespace m1::dynamic
