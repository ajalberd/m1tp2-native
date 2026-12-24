#pragma once
// Tactical inputs are estimates or supplied by a script. The operation,
// clock, mission board, offscreen fighting and victory rules are shared.
#include "campaign_resolution.h"
#include "campaign_manifest.h"
#include "campaign_air.h"

namespace m1::dynamic {

enum class Strategy { Urgent, Rotate, Push };

struct SimResult {
    int blueSectors = 0, redSectors = 0, contested = 0;
    int blueVehicles = 0, redVehicles = 0;
    int battles = 0, wins = 0, offscreen = 0, expired = 0, reserves = 0, merges = 0;
    int shortTicks[2]{};
    int redTotal = 0, redRoster = 0, blueRoster = 0, flights = 0, idle = 0;
    TheaterOutcome outcome = TheaterOutcome::Ongoing;
    bool valid = true;
};

struct SimOrder {
    int front = -1; // -1 lets the strategy choose
    int hours = 12;
    bool rest = false;
    // Negative means sample a tactical outcome.
    int win = -1, rosterKills = 0, attachedKills = 0, blueKills = 0;
    bool bonus = false;
};

struct SimStep {
    LastBattleReport report{};
    int deployed = 0, expired = 0, offscreen = 0;
    EnemyFlight flight{};
};

struct CampaignSimulation {
    DynamicCampaignSlot state{};
    SimResult result{};
    uint32_t random = 1; // separate from the live strategic event generator
    AirWing wing{};

    void start(const DynamicCampaignSlot& initial, uint32_t seed) {
        state = initial;
        state.ensureWorld();
        state.repairMissionBoard();
        random = seed;
        wing = {};
        result = {};
        measure();
    }

    void fresh(int theater, int difficulty, uint32_t seed) {
        CampaignSnapshot snap{};
        snap.valid = true;
        snap.theaterId = theater;
        snap.difficulty = difficulty;
        snap.repairKey = seed ? seed : 1;
        DynamicCampaignSlot initial{};
        initial.resetForCampaign(snap, 1);
        start(initial, seed);
    }

    // Reconstruct a bounded example with 13 survivors, 11 deployable.
    // Two T-90s cannot form a three-tank platoon. The precise mix of the
    // two undeployed vehicles in the historical battle is unknown.
    void lodz(uint32_t seed) {
        fresh(1, 1, seed);
        state.playerFront = 2;
        auto& red = state.formations[6];
        red.front = 2;
        red.posture = uint8_t(Posture::Defend);
        red.pools[0].count = 2;
        red.pools[1].count = 3;
        state.formations[8].front = 0;
        state.sectors[11].owner = uint8_t(SectorOwner::Contested);
        state.sectors[11].control = 40;
        state.sectors[12].owner = uint8_t(SectorOwner::Red);
        state.sectors[12].control = 10;
        generateMissionBoard(state.missions, state.sectors, state.formations, state.economy, 2, 0, 1);
        auto& m = state.missions[0];
        m.opKind = 1;
        std::snprintf(m.title, sizeof m.title, "Raid Lodz Ridge");
        measure();
    }

    void measure() {
        evaluateTheaterOutcome(state.sectors, state.formations, result.blueSectors, result.redSectors);
        const War war = state.war();
        result.outcome = war == War::Won ? TheaterOutcome::NatoVictory : war == War::Lost ? TheaterOutcome::OpforVictory
                                                                                          : TheaterOutcome::Ongoing;
        result.contested = kMaxSectors - result.blueSectors - result.redSectors;
        result.blueVehicles = result.redVehicles = 0;
        for (const auto& f : state.formations) {
            if (!f.valid) continue;
            (f.side == uint8_t(Side::Blue) ? result.blueVehicles : result.redVehicles) += f.totalAlive();
        }
        result.valid &= state.validSlot() && result.redRoster <= result.redTotal;
        for (const auto& m : state.missions) {
            if (!m.valid) continue;
            result.valid &= m.expiresAtTick > state.clock.lastTick && m.redFormation < kMaxFormations &&
                            m.blueFormation < kMaxFormations && m.sectorIdx < kMaxSectors;
        }
    }

    int choose(Strategy strategy, int front) const {
        int best = -1, score = -1000000;
        for (int i = 0; i < kMaxMissions; ++i) {
            const auto& m = state.missions[i];
            if (!m.valid || (front >= 0 && m.front != front)) continue;
            int rank = -int(m.expiresAtTick) * 10 + m.priority;
            if (strategy == Strategy::Rotate) rank = -((int(m.front) - result.battles % 4 + 4) % 4);
            if (strategy == Strategy::Push) rank = 100 * (m.front == state.playerFront) + m.rewardCp;
            if (rank > score) { best = i; score = rank; }
        }
        return best;
    }

    // Sample without replacement from the actual platoons that fit the
    // operation. Local defenders and reserves have their own loss count.
    BattleLoss sample(BattleLoss deployed, int casualties) {
        BattleLoss lost{};
        int left = deployed.total();
        for (int n = 0; n < casualties && left; ++n) {
            int pick = int(stratRand(random) % unsigned(left--));
            for (int u = 0; u < BattleLoss::kUnits; ++u) {
                pick -= deployed.counts[u];
                if (pick < 0) {
                    --deployed.counts[u];
                    lost.add(u);
                    break;
                }
            }
        }
        return lost;
    }

    bool fight(const ActiveMission& mission, const SimOrder& order, SimStep& step, Commitments& busy) {
        auto& s = state;
        if (mission.redFormation >= kMaxFormations || mission.blueFormation >= kMaxFormations ||
            mission.sectorIdx >= kMaxSectors) return false;
        auto& red = s.formations[mission.redFormation];
        auto& blue = s.formations[mission.blueFormation];
        auto& sec = s.sectors[mission.sectorIdx];
        const bool raid = mission.opKind == 1;
        int pids[7]{}, counts[7]{};
        int n = planPlatoons(red, raid ? 5 : 7, pids, counts);
        BattleManifest manifest{};
        for (int i = 0; i < n; ++i) manifest.add(Side::Red, i, pids[i], true, counts[i]);
        manifest.add(Side::Blue, 0, 0, true);
        auto deployed = manifest.deployed(Side::Red);
        step.deployed = deployed.total();
        if (!n || order.rosterKills > step.deployed || order.blueKills > 4) return false;
        AirSituation air{};
        air.wing = wing;
        air.seed = s.campaignKey ^ (uint32_t(s.lastBattles) * 0x27d4eb2du);
        air.fuelShort = s.fuelShort(Side::Red);
        air.natoPatrols = sideControlsAirfield(s.sectors, Side::Blue);
        air.runwayShort = (s.theaterId == 1 || s.theaterId == 4) && !sideControlsAirfield(s.sectors, Side::Red);
        step.flight = air.plan(raid ? 1 : 2, mission.sectorIdx, mission.opKind == 2);
        result.flights += step.flight.pid != 0;

        BattleResult battle{};
        int kills = order.rosterKills, attached = order.attachedKills;
        if (order.win < 0) {
            auto draw = [&](int limit) { return int(stratRand(random) % unsigned(limit)); };
            const float bp = formationPower(blue, sec, mission.opKind == 2);
            const float rp = formationPower(red, sec, mission.opKind != 2);
            const int odds = int(100.f * bp / std::max(1.f, bp + rp)) + (s.difficulty - 1) * 6
                           + (s.theater.iadsTurns ? 5 : 0) - (step.flight.pid ? 6 : 0);
            battle.won = draw(100) < std::clamp(odds, 10, 90);
            // Transparent assumptions, adjustable via scripted battle inputs.
            int pct = battle.won ? 45 + draw(56) : 10 + draw(36);
            kills = (step.deployed * pct + 50) / 100;
            attached = battle.won ? 3 + draw(9) : draw(5);
            battle.blueTotal = battle.won ? draw(3) : 1 + draw(4);
            battle.bonusAdvance = battle.won && !raid;
            // Attacks have a second site. Three in four players push on, and it falls three times in
            // five. A third of the failures cost the whole platoon.
            if (mission.opKind != 2) {
                battle.goals.count = 2;
                battle.goals.goals[1].kind = objectives::Kind::Site;
                battle.goals.goals[1].type = objectives::Village;
                battle.progress.done[0] = battle.progress.banked = battle.won;
                if (battle.won && draw(100) < 75) {
                    if (draw(100) < 60) battle.progress.done[1] = true;
                    else if (draw(100) < 33) { battle.progress.platoonLost = true; battle.blueTotal = 4; }
                }
            } else {
                // A hold has a garrison ahead of the line. One win in three takes it, others shoot it up.
                battle.goals.count = 2;
                battle.goals.hold = true;
                battle.goals.goals[1].kind = objectives::Kind::Site;
                battle.goals.goals[1].type = objectives::Village;
                battle.progress.done[0] = battle.progress.banked = battle.won;
                battle.progress.garrison = 4;
                battle.progress.hit = draw(battle.won ? 4 : 2);
                if (battle.won && draw(100) < 33) { battle.progress.done[1] = true; battle.progress.hit = 4; }
            }
        } else {
            battle.won = order.win != 0;
            battle.blueTotal = order.blueKills;
            battle.bonusAdvance = order.bonus;
        }
        // One or two strongpoints cover the approach. Assume half are cleared in a win.
        if (order.win < 0 && mission.opKind != 2) {
            const int posts = strongpoint::strength(sec.fortified, sec.damage, raid ? 1 : 2) >= 2 ? 2 : 1;
            for (int i = 0; i < posts; ++i)
                battle.strongpoints += int(stratRand(random) % 100u) < (battle.won ? 50 : 15);
        }
        battle.redRoster = sample(deployed, kills);
        battle.blueRoster = sample(manifest.deployed(Side::Blue), battle.blueTotal);
        battle.redTotal = kills + attached;
        auto& th = s.theater;
        int duration = th.airbaseControlTurns ? 3 : 2;
        wing.finish(step.flight, {}, air.fuelShort);
        const bool suppressed = th.iadsStatus == 2 && th.iadsTurns > 0;
        const bool artilleryDown = th.artyDisruptedTurns > 0;
        for (auto timer : {&th.iadsTurns, &th.artyDisruptedTurns, &th.fuelDegradedTurns,
                           &th.airbaseControlTurns, &th.reconIntelTurns})
            if (*timer > 0) --*timer;
        if (!th.iadsTurns) th.iadsStatus = 0;
        if (battle.won && raid) {
            if (!suppressed) { th.iadsTurns = duration; th.iadsStatus = 2; }
            else if (!artilleryDown) th.artyDisruptedTurns = duration;
            else { th.fuelDegradedTurns = duration; battle.fuelBurned = fuel::kRaid; }
        }
        if (battle.won && mission.opKind == 3 && sec.kind == uint8_t(SectorKind::Airfield))
            th.airbaseControlTurns = 3;
        ++s.lastBattles;
        ++(battle.won ? s.lastWins : s.lastLosses);
        auto resolution = resolveOperation(s, mission, battle);
        busy = resolution.busy;
        step.report = resolution.report;
        result.redRoster += step.report.redLosses;
        result.redTotal += battle.redTotal;
        result.blueRoster += step.report.blueLosses;
        ++result.battles;
        result.wins += battle.won;
        return step.report.hasBattle && step.report.redLosses == kills;
    }

    bool advance(const SimOrder& order, Strategy strategy, SimStep& step) {
        step = {};
        if (!result.valid || result.outcome != TheaterOutcome::Ongoing || order.hours <= 0 ||
            state.clock.totalHours() + order.hours > StrategicClock::kMaxHours ||
            state.lastWins >= 10000 || state.lastLosses >= 10000) return false;
        Commitments busy = 0;
        const int before = state.clock.lastTick;
        auto m = missionAt(state, choose(strategy, order.front));
        if (order.rest || !m.valid) {
            if (!order.rest && (order.front >= 0 || order.win >= 0)) return false;
            if (!order.rest) ++result.idle;
            state.clock.addRest(order.hours);
            if (state.economy.restCount < 65535) ++state.economy.restCount;
        } else {
            if (!fight(m, order, step, busy)) return false;
            state.clock.advanceTo(state.clock.nativeHours + order.hours);
        }
        for (int tick = before + 1; tick <= state.clock.lastTick; ++tick) {
            auto t = advanceStrategicTick(state, tick, busy);
            step.offscreen += t.ai.offscreenBattles;
            step.expired += t.expired;
            for (int i = 0; i < 2; ++i) result.shortTicks[i] += state.ledger.isShort(static_cast<Side>(i));
            result.reserves += t.ai.reservesCommitted;
            result.merges += t.formations.merged;
        }
        if (before == state.clock.lastTick) state.repairMissionBoard();
        result.offscreen += step.offscreen;
        result.expired += step.expired;
        measure();
        return result.valid;
    }
};

inline SimResult simulateHeadlessCampaign(int theaterId, int difficulty, int ticks, uint32_t seed) {
    CampaignSimulation sim{};
    sim.fresh(theaterId, difficulty, seed);
    for (int t = 0; t < ticks && sim.result.outcome == TheaterOutcome::Ongoing; t += 2) {
        SimStep step{};
        SimOrder order{};
        if (ticks - t == 1) { order.rest = true; order.hours = 6; }
        if (!sim.advance(order, Strategy::Urgent, step)) { sim.result.valid = false; break; }
    }
    return sim.result;
}

} // namespace m1::dynamic
