#pragma once
// Headless strategic campaign state, versioned save file and 6-hour clock.
// No engine pointers, Win32 UI or rendering dependencies so it compiles and
// runs directly in unit tests and future headless simulations.
// See docs/DYNAMIC_CAMPAIGN.md section 5.1.
#include "campaign_hud.h"
#include "formations.h"
#include "sectors.h"
#include "war_ledger.h"
#include "dynamic_engine.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif

namespace m1::dynamic {

struct StrategicClock {
    static constexpr int32_t kTickHours = 6;
    static constexpr int32_t kMaxHours  = 100000;

    int32_t nativeHours = 0; // last observed native CampaignSnapshot::elapsedHours
    int32_t restHours   = 0; // extra strategic hours from rest/refit (Phase 5)
    int32_t lastTick    = 0; // totalHours() / kTickHours last processed
    int32_t totalTicks  = 0; // cumulative strategic ticks processed

    int32_t totalHours() const { return nativeHours + restHours; }
    int32_t day() const { return totalHours() / 24 + 1; }
    int32_t hourOfDay() const { return totalHours() % 24; }
    int32_t hoursToNextTick() const { return kTickHours - (totalHours() % kTickHours); }

    bool valid() const {
        if (nativeHours < 0 || nativeHours > kMaxHours) return false;
        if (restHours < 0 || restHours > kMaxHours) return false;
        int32_t expectedTick = totalHours() / kTickHours;
        return lastTick >= 0 && lastTick <= expectedTick && totalTicks >= 0 && totalTicks <= expectedTick;
    }

    int32_t advanceTo(int32_t nextNativeHours) {
        if (nextNativeHours < 0) nextNativeHours = 0;
        if (nextNativeHours > kMaxHours) nextNativeHours = kMaxHours;
        if (nextNativeHours > nativeHours) nativeHours = nextNativeHours;
        return consumeTicks();
    }

    int32_t addRest(int32_t hours) {
        if (hours <= 0) return 0;
        int32_t room = std::max(0, kMaxHours - restHours);
        restHours += std::min(hours, room);
        return consumeTicks();
    }

private:
    int32_t consumeTicks() {
        int32_t target = totalHours() / kTickHours;
        if (target <= lastTick) return 0;
        int32_t elapsed = target - lastTick;
        lastTick = target;
        totalTicks += elapsed;
        return elapsed;
    }
};

struct StrategicTheaterSummary {
    int32_t iadsStatus          = 0; // 0=active, 1=degraded, 2=suppressed
    int32_t iadsTurns           = 0;
    int32_t artyDisruptedTurns  = 0;
    int32_t fuelDegradedTurns   = 0;
    int32_t airbaseControlTurns = 0;
    int32_t reconIntelTurns     = 0;
    int32_t lastDefenseBattle   = 0;

    bool operator==(const StrategicTheaterSummary&) const = default;

    template<class T>
    static StrategicTheaterSummary from(const T& src) {
        StrategicTheaterSummary out{};
        out.iadsStatus          = src.iadsStatus;
        out.iadsTurns           = src.iadsTurns;
        out.artyDisruptedTurns  = src.artyDisruptedTurns;
        out.fuelDegradedTurns   = src.fuelDegradedTurns;
        out.airbaseControlTurns = src.airbaseControlTurns;
        out.reconIntelTurns     = src.reconIntelTurns;
        out.lastDefenseBattle   = src.lastDefenseBattle;
        return out;
    }

    bool valid() const {
        return iadsStatus >= 0 && iadsStatus <= 2 &&
               iadsTurns >= 0 && iadsTurns <= 100 &&
               artyDisruptedTurns >= 0 && artyDisruptedTurns <= 100 &&
               fuelDegradedTurns >= 0 && fuelDegradedTurns <= 100 &&
               airbaseControlTurns >= 0 && airbaseControlTurns <= 100 &&
               reconIntelTurns >= 0 && reconIntelTurns <= 100 &&
               lastDefenseBattle >= 0 && lastDefenseBattle <= 20000;
    }
};

struct DynamicCampaignSlot {
    uint32_t valid         = 0;
    uint32_t campaignKey   = 0; // CampaignSnapshot::repairKey
    uint32_t lastUsedSeq   = 0;
    int32_t  theaterId     = 0;
    int32_t  difficulty    = 1;
    int32_t  serviceBranch = 2;
    int32_t  lastWins      = 0;
    int32_t  lastLosses    = 0;
    int32_t  lastBattles   = 0;
    int32_t  playerFront   = 0;
    StrategicClock          clock{};
    StrategicTheaterSummary theater{};
    uint8_t                 oobInitialized    = 0;
    uint8_t                 lastBlueFormation = kNoFormation;
    uint8_t                 lastRedFormation  = kNoFormation;
    uint8_t                 oobPad            = 0;
    Formation               formations[kMaxFormations]{};
    // v3 strategic map, dynamic mission board, economy & enemy AI state
    uint8_t                 worldInitialized  = 0;
    uint8_t                 selectedMission   = 0;
    uint8_t                 lastBattleSector  = kNoSector;
    // How the war ended. Zero in saves from before the final battle existed.
    enum End : uint8_t { Undecided, Victory, FreePlay, Defeat };
    uint8_t                 warEnd            = Undecided;
    Sector                  sectors[kMaxSectors]{};
    DynamicMission          missions[kMaxMissions]{};
    DynamicEconomy          economy{};
    // v4 fuel stocks and the history shown on the Intel page
    WarLedger               ledger{};

    static constexpr size_t legacyV1Size() { return 84; }
    static constexpr size_t legacyV2Size() { return 760; }
    static constexpr size_t legacyV3Size() { return 1984; }

    // A raid stops the enemy for a set number of battles, an empty stock for as long as it stays empty.
    bool fuelShort(Side side) const {
        return ledger.isShort(side) || (side == Side::Red && theater.fuelDegradedTurns > 0);
    }
    WarSample sample() const { return ledger.measure(sectors, formations, economy.intelAccuracy, clock.lastTick); }
    bool ensureLedger() {
        if (ledger.ready || !worldInitialized) return false;
        ledger = {};
        ledger.ready = 1;
        for (int i = 0; i < 2; ++i) ledger.fuel[i] = uint16_t(fuel::kStart[i]);
        ledger.record(sample());
        return true;
    }
    // One 6-hour update of deliveries and use.
    void tickFuel(int tick) {
        ensureLedger();
        for (Side side : {Side::Blue, Side::Red}) {
            auto& f = ledger.fuel[int(side)];
            f = uint16_t(std::clamp(f + fuel::flow(sectors, formations, theaterId, side).net(), 0, fuel::kFull));
        }
        ledger.record(ledger.measure(sectors, formations, economy.intelAccuracy, tick));
    }

    War war() const {
        if (warEnd == FreePlay) return War::Fighting;
        if (warEnd == Victory) return War::Won;
        if (warEnd == Defeat) return War::Lost;
        int blue, red;
        const auto now = evaluateTheaterOutcome(sectors, formations, blue, red);
        if (now == TheaterOutcome::OpforVictory) return War::Lost;
        if (now == TheaterOutcome::Ongoing) return War::Fighting;
        // With no enemy unit left to fight there is nothing more to win.
        for (const auto& f : formations) if (canSupplyMission(f, Side::Red)) return War::Final;
        return War::Won;
    }
    // An ending stays once reached, even if units refit afterwards.
    War settleWar() {
        const War now = war();
        if (now == War::Won) warEnd = Victory;
        if (now == War::Lost) warEnd = Defeat;
        return now;
    }

    void ensureOob() {
        if (oobInitialized) return;
        seedOrderOfBattle(formations, theaterId, difficulty);
        oobInitialized = 1;
    }

    void ensureWorld() {
        ensureOob();
        if (worldInitialized) {
            // Auto-migrate older Poland saves to real-geography sector coordinates & names
            // while preserving 100% of live owner, control, damage, fortified, and battle stats.
            if (theaterId == 1 || theaterId == 4) {
                Sector canon[kMaxSectors]{};
                seedSectors(canon, theaterId);
                bool migrated = false;
                for (int i = 0; i < kMaxSectors; ++i) {
                    if (!sectors[i].valid || !canon[i].valid) continue;
                    if (sectors[i].gx != canon[i].gx || sectors[i].gz != canon[i].gz ||
                        std::strcmp(sectors[i].name, canon[i].name) != 0) {
                        std::memcpy(sectors[i].name, canon[i].name, sizeof sectors[i].name);
                        sectors[i].gx    = canon[i].gx;
                        sectors[i].gz    = canon[i].gz;
                        sectors[i].kind  = canon[i].kind;
                        sectors[i].value = canon[i].value;
                        migrated = true;
                    }
                }
                if (migrated) {
                    for (auto& m : missions) {
                        if (!m.valid || m.sectorIdx >= kMaxSectors || isFinale(m)) continue;
                        const char* sn = sectors[m.sectorIdx].name;
                        const char* verb = (m.opKind == 2) ? "Hold"
                                         : (m.opKind == 3) ? "Seize"
                                         : (m.opKind == 1) ? "Raid" : "Push";
                        std::snprintf(m.title, sizeof m.title, "%s %s", verb, sn);
                    }
                }
            }
            return;
        }
        seedSectors(sectors, theaterId);
        economy = DynamicEconomy{};
        economy.rngSeed = campaignKey ? (campaignKey ^ 0xA5A55A5Au) : 0x20261219u;
        generateMissionBoard(missions, sectors, formations, economy, playerFront, clock.lastTick, difficulty);
        selectedMission = 0;
        worldInitialized = 1;
        ensureLedger();
    }

    // Keep outstanding orders, including their original countdown, even if
    // the player changes corridors. Rebuild only slots that need new orders.
    bool repairMissionBoard(int tick = -1) {
        if (tick < 0) tick = clock.lastTick;
        DynamicMission next[kMaxMissions]{};
        auto scratch = economy;
        const War stage = settleWar();
        int n = 0;
        if (stage == War::Final) {
            // The enemy uses the time it has left to dig in around its capital.
            auto& city = sectors[capitalSector(theaterId)];
            const bool open = std::any_of(missions, missions + kMaxMissions, [](auto& m) { return isFinale(m); });
            if (!open && city.owner != uint8_t(SectorOwner::Blue)) city.fortified = 3;
            n = generateFinalBattle(next, sectors, formations, theaterId);
        } else if (stage == War::Fighting) {
            n = generateMissionBoard(next, sectors, formations, scratch, playerFront, tick, difficulty);
        }
        bool issued = false;
        int selection = 0;
        for (int i = 0; i < n; ++i) {
            auto& fresh = next[i];
            const DynamicMission* old = nullptr;
            for (int j = 0; j < kMaxMissions; ++j) {
                const auto& m = missions[j];
                if (!m.valid || m.front != fresh.front || m.sectorIdx != fresh.sectorIdx || isFinale(m) != isFinale(fresh)) continue;
                old = &m;
                if (selectedMission == j) selection = i;
                break;
            }
            if (!old) { issued = true; continue; }
            // Reinforcing a threatened sector does not buy a new deadline.
            fresh.expiresAtTick = old->expiresAtTick;
            if (old->blueFormation == fresh.blueFormation && old->redFormation == fresh.redFormation &&
                (old->opKind == 2) == (fresh.opKind == 2)) {
                fresh = *old;
            } else {
                issued = true;
            }
        }
        if (!n && !std::any_of(missions, missions + kMaxMissions, [](auto& m){ return m.valid; }))
            return false;
        if (issued) {
            economy.rngSeed = scratch.rngSeed;
            economy.intelAccuracy = scratch.intelAccuracy;
        }
        if (selectedMission == selection && !std::memcmp(missions, next, sizeof next)) return false;
        std::memcpy(missions, next, sizeof next);
        selectedMission = uint8_t(selection);
        return true;
    }

    bool validSlot() const {
        if (!valid) return true;
        if (!(valid == 1 &&
              campaignKey != 0 &&
              theaterId >= 0 && theaterId <= 16 &&
              difficulty >= 0 && difficulty <= 2 &&
              serviceBranch >= 1 && serviceBranch <= 3 &&
              lastWins >= 0 && lastWins <= 10000 &&
              lastLosses >= 0 && lastLosses <= 10000 &&
              lastBattles == lastWins + lastLosses &&
              playerFront >= 0 && playerFront <= 3 &&
              clock.valid() &&
              theater.valid() &&
              ledger.valid() &&
              oobInitialized <= 1 &&
              worldInitialized <= 1 &&
              warEnd <= Defeat &&
              selectedMission < kMaxMissions)) {
            return false;
        }
        if (oobInitialized) {
            for (const auto& f : formations) {
                if (!f.validFormation()) return false;
            }
        }
        if (worldInitialized) {
            for (const auto& s : sectors) if (!s.validSector()) return false;
            for (const auto& m : missions) if (!m.validMission()) return false;
            if (!economy.validEconomy()) return false;
        }
        return true;
    }

    bool isNewOrRewound(const CampaignSnapshot& snap) const {
        if (theaterId != snap.theaterId || difficulty != snap.difficulty ||
            serviceBranch != snap.serviceBranch) return true;
        bool fresh = (snap.wins == 0 && snap.losses == 0 && snap.elapsedHours == 0 &&
                      (lastWins > 0 || lastLosses > 0 || clock.nativeHours > 0));
        bool rewound = (snap.wins < lastWins || snap.losses < lastLosses ||
                        snap.elapsedHours < clock.nativeHours);
        return fresh || rewound;
    }

    void resetForCampaign(const CampaignSnapshot& snap, uint32_t seq) {
        *this = DynamicCampaignSlot{};
        valid         = 1;
        campaignKey   = snap.repairKey;
        lastUsedSeq   = seq;
        theaterId     = snap.theaterId;
        difficulty    = std::clamp(snap.difficulty, 0, 2);
        serviceBranch = std::clamp(snap.serviceBranch, 1, 3);
        lastWins      = std::max(0, snap.wins);
        lastLosses    = std::max(0, snap.losses);
        lastBattles   = lastWins + lastLosses;
        playerFront   = std::clamp(snap.playerFront, 0, 3);
        clock.advanceTo(snap.elapsedHours);
        ensureWorld();
    }
};

struct DynamicCampaignTick {
    bool                 valid        = false;
    bool                 created      = false;
    bool                 reset        = false;
    bool                 changed      = false;
    int32_t              ticksElapsed = 0;
    int32_t              fromTick     = 0;
    int32_t              toTick       = 0;
    int32_t              fromHours    = 0;
    int32_t              toHours      = 0;
};

struct DynamicCampaignStore {
    static constexpr uint32_t kMagic    = 0x3143444Du; // "MDC1"
    static constexpr uint32_t kVersion  = 4u;
    static constexpr int      kMaxSlots = 8;
    static inline constexpr const char* kFileName = "m1tp2_dynamic_campaign.bin";

    uint32_t magic   = kMagic;
    uint32_t version = kVersion;
    uint32_t nextSeq = 1;
    DynamicCampaignSlot slots[kMaxSlots]{};

    const DynamicCampaignSlot* find(uint32_t key) const {
        if (!key) return nullptr;
        for (const auto& s : slots) {
            if (s.valid && s.campaignKey == key) return &s;
        }
        return nullptr;
    }

    DynamicCampaignSlot* find(uint32_t key) {
        if (!key) return nullptr;
        for (auto& s : slots) {
            if (s.valid && s.campaignKey == key) return &s;
        }
        return nullptr;
    }

    bool validStore() const {
        if (magic != kMagic || version != kVersion || nextSeq == 0) return false;
        for (const auto& s : slots) {
            if (!s.validSlot()) return false;
        }
        return true;
    }

    // A damaged campaign is dropped on its own; the others in the file stay. 'dropped' counts them.
    bool load(const char* path, int* dropped = nullptr) {
        if (dropped) *dropped = 0;
        if (!path || !*path) return false;
        FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        DynamicCampaignStore tmp{};
        bool ok = std::fread(&tmp, 12, 1, f) == 1 &&
                  tmp.magic == kMagic &&
                  (tmp.version >= 1u && tmp.version <= kVersion) &&
                  tmp.nextSeq > 0;
        const size_t stride = (tmp.version == 1u) ? DynamicCampaignSlot::legacyV1Size()
                            : (tmp.version == 2u) ? DynamicCampaignSlot::legacyV2Size()
                            : (tmp.version == 3u) ? DynamicCampaignSlot::legacyV3Size()
                            : sizeof(DynamicCampaignSlot);
        for (auto& slot : tmp.slots) {
            ok = ok && std::fread(&slot, stride, 1, f) == 1;
        }
        ok = ok && std::fgetc(f) == EOF;
        std::fclose(f);
        if (!ok) return false;
        tmp.version = kVersion;
        for (auto& slot : tmp.slots) {
            if (slot.validSlot()) continue;
            slot = DynamicCampaignSlot{};
            if (dropped) ++*dropped;
        }
        if (!tmp.validStore()) return false;
        *this = tmp;
        return true;
    }

    bool save(const char* path) const {
        if (!path || !*path || !validStore()) return false;
        std::string tmpPath = std::string(path) + ".tmp";
        FILE* f = std::fopen(tmpPath.c_str(), "wb");
        if (!f) return false;
        bool ok = std::fwrite(this, sizeof *this, 1, f) == 1;
        if (std::fclose(f) != 0) ok = false;
        if (!ok) {
            std::remove(tmpPath.c_str());
            return false;
        }
#ifdef _WIN32
        if (!MoveFileExA(tmpPath.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileA(tmpPath.c_str());
            return false;
        }
#else
        if (std::rename(tmpPath.c_str(), path) != 0) {
            std::remove(tmpPath.c_str());
            return false;
        }
#endif
        return true;
    }

    DynamicCampaignSlot* sync(const CampaignSnapshot& snap,
                              const StrategicTheaterSummary* ts = nullptr,
                              DynamicCampaignTick* out = nullptr) {
        if (out) *out = DynamicCampaignTick{};
        if (!snap.valid || !snap.repairKey ||
            snap.wins < 0 || snap.wins > 10000 ||
            snap.losses < 0 || snap.losses > 10000 ||
            snap.elapsedHours < 0 || snap.elapsedHours > StrategicClock::kMaxHours ||
            snap.theaterId < 0 || snap.theaterId > 16 ||
            snap.difficulty < 0 || snap.difficulty > 2 ||
            snap.serviceBranch < 1 || snap.serviceBranch > 3) {
            return nullptr;
        }

        DynamicCampaignSlot* s = find(snap.repairKey);
        DynamicCampaignTick info{};
        info.valid = true;

        if (!s) {
            int idx = -1;
            for (int i = 0; i < kMaxSlots; ++i) {
                if (!slots[i].valid) { idx = i; break; }
            }
            if (idx < 0) {
                idx = 0;
                for (int i = 1; i < kMaxSlots; ++i) {
                    if (slots[i].lastUsedSeq < slots[idx].lastUsedSeq) idx = i;
                }
            }
            s = &slots[idx];
            s->resetForCampaign(snap, nextSeq++);
            if (ts && ts->valid()) s->theater = *ts;
            info.created   = true;
            info.changed   = true;
            info.fromTick  = s->clock.lastTick;
            info.toTick    = s->clock.lastTick;
            info.fromHours = s->clock.totalHours();
            info.toHours   = s->clock.totalHours();
            if (out) *out = info;
            return s;
        }

        if (s->isNewOrRewound(snap)) {
            info.reset     = true;
            info.changed   = true;
            s->resetForCampaign(snap, nextSeq++);
            if (ts && ts->valid()) s->theater = *ts;
            info.fromTick  = s->clock.lastTick;
            info.toTick    = s->clock.lastTick;
            info.fromHours = s->clock.totalHours();
            info.toHours   = s->clock.totalHours();
            if (out) *out = info;
            return s;
        }

        info.fromTick  = s->clock.lastTick;
        info.fromHours = s->clock.totalHours();
        int32_t elapsed = s->clock.advanceTo(snap.elapsedHours);
        info.ticksElapsed = elapsed;
        info.toTick       = s->clock.lastTick;
        info.toHours      = s->clock.totalHours();

        int32_t pf = std::clamp(snap.playerFront, 0, 3);
        int32_t battles = snap.wins + snap.losses;
        bool metaChanged = (s->lastWins != snap.wins || s->lastLosses != snap.losses ||
                            s->lastBattles != battles || s->playerFront != pf ||
                            info.toHours != info.fromHours || elapsed > 0);
        s->lastWins    = snap.wins;
        s->lastLosses  = snap.losses;
        s->lastBattles = battles;
        s->playerFront = pf;

        bool theaterChanged = false;
        if (ts && ts->valid() && !(*ts == s->theater)) {
            s->theater = *ts;
            theaterChanged = true;
        }
        if (!s->worldInitialized) {
            s->ensureWorld();
            theaterChanged = true;
        } else if (!elapsed && s->repairMissionBoard()) {
            theaterChanged = true;
        }
        if (s->ensureLedger()) theaterChanged = true;

        info.changed = metaChanged || theaterChanged;
        if (info.changed) s->lastUsedSeq = nextSeq++;
        if (out) *out = info;
        return s;
    }
};

static_assert(offsetof(DynamicCampaignStore, slots) == 12);
static_assert(sizeof(StrategicClock) == 16);
static_assert(sizeof(StrategicTheaterSummary) == 28);
static_assert(offsetof(DynamicCampaignSlot, oobInitialized) == DynamicCampaignSlot::legacyV1Size());
static_assert(offsetof(DynamicCampaignSlot, worldInitialized) == DynamicCampaignSlot::legacyV2Size());
static_assert(offsetof(DynamicCampaignSlot, ledger) == DynamicCampaignSlot::legacyV3Size());
static_assert(sizeof(DynamicCampaignSlot) == 2888);

} // namespace m1::dynamic
