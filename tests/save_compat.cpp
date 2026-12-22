// Opens campaign files written by released versions. See tests/test_save_compat.py.
// The writer is built against an old release's own headers, the reader against the current ones.
#define NOMINMAX
#include <windows.h>
#include "dynamic_campaign_state.h"
#include "theater_state.h"
#if RELEASE != 2
#include "campaign_simulation.h"
#endif
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace m1;
using namespace m1::dynamic;

static CampaignSnapshot snapOf(const DynamicCampaignSlot& s) {
    CampaignSnapshot c{};
    c.valid = true; c.repairKey = s.campaignKey; c.theaterId = s.theaterId; c.difficulty = s.difficulty;
    c.serviceBranch = s.serviceBranch; c.wins = s.lastWins; c.losses = s.lastLosses;
    c.totalBattles = s.lastWins + s.lastLosses; c.elapsedHours = s.clock.nativeHours; c.playerFront = s.playerFront;
    return c;
}

#if RELEASE
static void play(DynamicCampaignSlot& s, int battles) {
#if RELEASE == 2
    for (int n = 0; n < battles; ++n) {
        s.lastWins += n % 3 != 0; s.lastLosses += n % 3 == 0; ++s.lastBattles;
        const int from = s.clock.lastTick;
        s.clock.advanceTo(s.clock.nativeHours + 11);
        for (int t = from + 1; t <= s.clock.lastTick; ++t) {
            tickFormations(s.formations, s.theater.fuelDegradedTurns, s.theater.artyDisruptedTurns);
            tickStrategicAi(s.formations, s.sectors, s.economy, s.playerFront, t, s.difficulty, true);
            if (expireMissions(s.missions, s.sectors, s.economy, t))
                generateMissionBoard(s.missions, s.sectors, s.formations, s.economy, s.playerFront, t, s.difficulty);
        }
    }
#else
    CampaignSimulation sim{};
    sim.start(s, s.campaignKey);
    for (int n = 0; n < battles; ++n) { SimStep step{}; if (!sim.advance(SimOrder{}, Strategy::Urgent, step)) break; }
    s = sim.state;
#endif
}

int main(int, char** argv) {
    DynamicCampaignStore store{};
    TheaterStateStore theater{};
    for (int i = 0; i < 8; ++i) {
        CampaignSnapshot c{};
        c.valid = true; c.repairKey = 0x5000u + i; c.theaterId = i & 1 ? 4 : 1; c.difficulty = i % 3; c.serviceBranch = 2;
        auto* s = store.sync(c);
        assert(s);
        play(*s, i * 3); // from day one to a long war
        const auto now = snapOf(*s);
        theater.SyncForCampaign(now);
    }
    const std::string dir = argv[1];
    if (!store.save((dir + "\\war.bin").c_str()) || !theater.Save((dir + "\\theater.bin").c_str())) return 1;
    std::printf("wrote format %u\n", store.version);
}
#else
static void carryOn(const DynamicCampaignSlot& from, const char* what) {
    CampaignSimulation sim{};
    sim.start(from, from.campaignKey);
    int n = 0;
    for (; n < 40 && sim.result.outcome == TheaterOutcome::Ongoing; ++n) {
        SimStep step{};
        if (!sim.advance(SimOrder{}, Strategy::Urgent, step)) break;
    }
    if (!sim.result.valid) { std::printf("FAIL %s key=%X broke after %d battles\n", what, from.campaignKey, n); std::exit(1); }
}

int main(int argc, char** argv) {
    for (int a = 1; a < argc; ++a) {
        const std::string dir = argv[a];
        DynamicCampaignStore store{};
        int dropped = -1, battles = 0;
        if (!store.load((dir + "\\war.bin").c_str(), &dropped) || dropped) { std::printf("FAIL %s: %d dropped\n", argv[a], dropped); return 1; }
        TheaterStateStore theater{};
        if (!theater.Load((dir + "\\theater.bin").c_str())) { std::printf("FAIL %s: theater file\n", argv[a]); return 1; }
        for (auto& s : store.slots) {
            const auto was = s;
            DynamicCampaignTick t{};
            auto* now = store.sync(snapOf(was), nullptr, &t);
            // The war goes on where it stopped: same map, same battalions, fuel starts at its usual level.
            bool same = now == &s && !t.created && !t.reset && s.ledger.ready && s.validSlot() &&
                        !std::memcmp(was.formations, s.formations, sizeof s.formations);
            for (int i = 0; i < kMaxSectors; ++i)
                same &= was.sectors[i].owner == s.sectors[i].owner && was.sectors[i].control == s.sectors[i].control;
            const auto& th = theater.SyncForCampaign(snapOf(was));
            same &= th.campaignKey == was.campaignKey && th.lastWins == was.lastWins;
            if (!same) { std::printf("FAIL %s: campaign %X changed on loading\n", argv[a], was.campaignKey); return 1; }
            battles += was.lastBattles;
            carryOn(s, argv[a]);
        }
        std::printf("%s: 8 campaigns, %d battles, all continue OK\n", argv[a], battles);
    }
    // v0.4.0 and older kept only the stock roster: a campaign under way gets a new map on its current day.
    for (int theaterId : {1, 4}) {
        DynamicCampaignStore store{};
        CampaignSnapshot c{};
        c.valid = true; c.repairKey = 0x9000u + theaterId; c.theaterId = theaterId; c.difficulty = 1; c.serviceBranch = 2;
        c.wins = 8; c.losses = 3; c.totalBattles = 11; c.elapsedHours = 190;
        DynamicCampaignTick t{};
        auto* s = store.sync(c, nullptr, &t);
        if (!s || !t.created || s->war() != War::Fighting || s->clock.day() != 8 || !s->validSlot()) { std::puts("FAIL stock campaign"); return 1; }
        carryOn(*s, "stock campaign");
    }
    std::puts("stock 11-battle campaigns start a new war map on day 8 OK\nPASS");
}
#endif
