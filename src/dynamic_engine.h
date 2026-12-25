#pragma once
// Headless dynamic campaign engine: mission board generation & expiration,
// resource economy, enemy strategic AI, emergent events, and headless simulation.
// Zero Win32/ImGui/engine dependencies. See docs/DYNAMIC_CAMPAIGN.md sections 5.4-5.10.
#include "sectors.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace m1::dynamic {

inline constexpr int kMaxMissions = 4;

// Deterministic PRNG for strategic AI, offscreen battles, and emergent events.
inline uint32_t stratRand(uint32_t& seed) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

struct DynamicMission {
    uint8_t valid           = 0;
    uint8_t sectorIdx       = kNoSector;
    uint8_t front           = 0;
    uint8_t redFormation    = kNoFormation;
    uint8_t blueFormation   = kNoFormation;
    uint8_t opKind          = 0; // 0=Maneuver, 1=SEAD/Raid, 2=Defense, 3=Airfield/Depot
    uint8_t intelConfidence = 70; // 0..100
    uint8_t priority        = 1;  // 0=Low, 1=Normal, 2=Critical
    uint16_t expiresAtTick   = 0;
    int16_t estimatedEnemy  = 0;
    int16_t rewardCp        = 2;
    int16_t expiryPenalty   = 14;
    char    title[36]{};
    char    consequence[64]{};

    bool validMission() const {
        if (!valid) return true;
        return valid == 1 &&
               (sectorIdx < kMaxSectors) &&
               front <= 3 &&
               intelConfidence <= 100 &&
               priority <= 2 &&
               rewardCp >= 0 && rewardCp <= 20 &&
               expiryPenalty >= 0 && expiryPenalty <= 60 &&
               std::memchr(title, 0, sizeof title) != nullptr &&
               std::memchr(consequence, 0, sizeof consequence) != nullptr;
    }
};
static_assert(sizeof(DynamicMission) == 116);
// The final battle has no deadline. This value also marks it.
inline constexpr uint16_t kNoDeadline = 0xFFFF;
inline bool isFinale(const DynamicMission& m) { return m.valid && m.expiresAtTick == kNoDeadline; }

enum class EventKind : uint8_t {
    None          = 0,
    Reinforce     = 1,
    SectorPress   = 2,
    IntelWindfall = 3,
    VetRecovery   = 4,
    AiReserve     = 5,
    RestRefit     = 6,
    MissionExpire = 7,
};

struct DynamicEconomy {
    int16_t  commandPoints    = 6;
    int16_t  salvage          = 0;
    int16_t  manpower         = 100;
    uint16_t restCount        = 0;
    uint8_t  intelAccuracy    = 70;
    uint8_t  aiPressure       = 25;
    uint8_t  lastEventKind    = 0;
    uint8_t  pad              = 0;
    int32_t  aiLastActionTick = -1;
    uint32_t rngSeed          = 0x20261219u;
    char     lastEventText[96]{};

    bool validEconomy() const {
        return commandPoints >= 0 && commandPoints <= 500 &&
               salvage >= 0 && salvage <= 500 &&
               manpower >= 0 && manpower <= 500 &&
               intelAccuracy <= 100 &&
               aiPressure <= 100 &&
               lastEventKind <= 7 &&
               std::memchr(lastEventText, 0, sizeof lastEventText) != nullptr;
    }
    void setEvent(EventKind kind, const char* text) {
        lastEventKind = static_cast<uint8_t>(kind);
        std::snprintf(lastEventText, sizeof lastEventText, "%s", text ? text : "");
    }
};
static_assert(sizeof(DynamicEconomy) == 116);

// Computes fuzzy enemy count shown on the mission board (never reveals exact armor tweaks).
inline int estimateForce(int actual, int intelConfidence, uint32_t& seed) {
    if (actual <= 0) return 0;
    int spread = std::max(0, (100 - std::clamp(intelConfidence, 15, 100)) * actual / 180);
    if (spread == 0) return actual;
    int delta = int(stratRand(seed) % uint32_t(2 * spread + 1)) - spread;
    return std::max(1, actual + delta);
}

// Rebuilds the dynamic mission board from live sectors and persistent formations.
inline int generateMissionBoard(DynamicMission out[kMaxMissions],
                                const Sector sectors[kMaxSectors],
                                const Formation oob[kMaxFormations],
                                DynamicEconomy& eco,
                                int playerFront,
                                int currentTick,
                                int difficulty) {
    for (int i = 0; i < kMaxMissions; ++i) out[i] = DynamicMission{};
    int baseIntel = (difficulty == 2) ? 85 : (difficulty == 1 ? 70 : 55);
    if (sideControlsAirfield(sectors, Side::Blue)) baseIntel += 10;
    eco.intelAccuracy = uint8_t(std::clamp(baseIntel, 30, 98));

    // Order fronts: player's front first for UI continuity, never to bias stakes.
    int frontOrder[4] = {0, 1, 2, 3};
    int pf = std::clamp(playerFront, 0, 3);
    std::swap(frontOrder[0], frontOrder[pf]);

    int raidsOnBoard = 0;
    int count = 0;
    for (int oi = 0; oi < 4 && count < kMaxMissions; ++oi) {
        int f = frontOrder[oi];
        int sIdx = activeSectorForFront(sectors, f);
        if (sIdx < 0 || !sectors[sIdx].valid) continue;
        int ri = pickMissionFormation(oob, Side::Red, f);
        int bi = pickMissionFormation(oob, Side::Blue, f);
        if (ri < 0 || bi < 0) continue;

        const Sector& sec = sectors[sIdx];
        const Formation& redF = oob[ri];
        const Formation& blueF = oob[bi];

        DynamicMission& m = out[count++];
        m.valid           = 1;
        m.sectorIdx       = uint8_t(sIdx);
        m.front           = uint8_t(f);
        m.redFormation    = uint8_t(ri);
        m.blueFormation   = uint8_t(bi);
        m.intelConfidence = uint8_t(std::clamp(int(eco.intelAccuracy) + (f == pf ? 8 : -4), 25, 98));
        m.estimatedEnemy  = int16_t(estimateForce(redF.totalAlive(), m.intelConfidence, eco.rngSeed));

        // Score true sector crisis independently of which front the player just left.
        bool redAttacking = sec.owner == uint8_t(SectorOwner::Blue) ||
                            (sec.owner != uint8_t(SectorOwner::Red) &&
                             static_cast<Posture>(redF.posture) == Posture::Attack && redF.canAttack());
        bool isMajorCity = (sec.kind == uint8_t(SectorKind::City) && sec.value >= 2);
        bool isHub = (sec.kind == uint8_t(SectorKind::Depot) || sec.kind == uint8_t(SectorKind::Airfield));
        int redPower = redF.totalAlive();
        int bluePower = blueF.totalAlive();
        bool outnumbered = redPower >= bluePower + 3;
        bool bleeding = (sec.owner == uint8_t(SectorOwner::Contested) && sec.control <= 52) ||
                        (sec.owner == uint8_t(SectorOwner::Blue) && sec.control <= 85);

        // Distinct mission archetypes create real tradeoffs between urgency, ignore risk,
        // CP payoff, and theater-wide strategic effects (no single dominant option).
        //  - Defense:  urgent + steep control loss if ignored, modest CP (firefighting).
        //  - Raid:     long window + low ignore risk, high CP + theater debuff (opportunity).
        //  - Hub:      medium window + moderate risk, high CP + permanent bonus (objective).
        //  - Maneuver: medium window + balanced stakes (steady momentum).
        bool allowRaid = !redAttacking && !isHub && raidsOnBoard == 0 &&
                         (redPower >= 10 || (stratRand(eco.rngSeed) % 100u) < 40u);
        if (redAttacking) {
            m.opKind        = 2; // Defense (crisis prevention)
            bool critical   = isMajorCity || bleeding || outnumbered;
            m.priority      = critical ? 2 : 1;
            m.expiresAtTick = uint16_t(currentTick + (bleeding || outnumbered ? 3 : 4));
            m.rewardCp      = int16_t(sec.value >= 2 ? 3 : 2);
            m.expiryPenalty = int16_t(std::clamp(8 + 2 * sec.value + (outnumbered ? 2 : 0) + (bleeding ? 2 : 0), 8, 16));
            std::snprintf(m.title, sizeof m.title, "Hold %s", sec.name);
            std::snprintf(m.consequence, sizeof m.consequence, "Ignore: -%d%% control (%s attacks)", m.expiryPenalty, redF.name);
        } else if (isHub) {
            m.opKind        = 3; // High-value supply hub / airfield
            m.priority      = 2;
            m.expiresAtTick = uint16_t(currentTick + (sec.control <= 40 ? 5 : 4));
            m.rewardCp      = int16_t(sec.kind == uint8_t(SectorKind::Airfield) ? 5 : 4);
            m.expiryPenalty = int16_t(sec.control >= 40 ? 6 : 4);
            std::snprintf(m.title, sizeof m.title, "Seize %s", sec.name);
            std::snprintf(m.consequence, sizeof m.consequence, "Ignore: -%d%% control", m.expiryPenalty);
        } else if (allowRaid) {
            m.opKind        = 1; // Spoiling Raid (high payoff, low urgency, optional)
            ++raidsOnBoard;
            m.priority      = 1;
            m.expiresAtTick = uint16_t(currentTick + 5 + int(stratRand(eco.rngSeed) % 2u));
            m.rewardCp      = int16_t(isMajorCity ? 5 : 4);
            m.expiryPenalty = int16_t(bleeding ? 3 : 0);
            std::snprintf(m.title, sizeof m.title, "Raid %s", sec.name);
            std::snprintf(m.consequence, sizeof m.consequence,
                          m.expiryPenalty > 0 ? "Ignore: -%d%% control" : "Ignore: no loss",
                          m.expiryPenalty);
        } else {
            m.opKind        = 0; // Maneuver / Push
            m.priority      = (isMajorCity && bleeding) ? 2 : 1;
            m.expiresAtTick = uint16_t(currentTick + (bleeding ? 4 : 5));
            m.rewardCp      = int16_t(2 + sec.value + (isMajorCity ? 1 : 0));
            m.expiryPenalty = int16_t(bleeding ? 7 : (sec.owner == uint8_t(SectorOwner::Contested) ? 4 : 0));
            std::snprintf(m.title, sizeof m.title, "Push %s", sec.name);
            std::snprintf(m.consequence, sizeof m.consequence,
                          m.expiryPenalty > 0 ? "Ignore: -%d%% control" : "Ignore: no loss",
                          m.expiryPenalty);
        }
    }
    return count;
}

// One battle for the enemy capital, against the strongest unit the enemy has left. If NATO already
// owns the city, the enemy comes to take it back.
inline int generateFinalBattle(DynamicMission out[kMaxMissions], const Sector sectors[kMaxSectors],
                               const Formation oob[kMaxFormations], int theaterId) {
    for (int i = 0; i < kMaxMissions; ++i) out[i] = DynamicMission{};
    const int idx = capitalSector(theaterId);
    const Sector& sec = sectors[idx];
    int red = -1;
    for (int i = 0; i < kMaxFormations; ++i)
        if (canSupplyMission(oob[i], Side::Red) && (red < 0 || oob[i].totalAlive() > oob[red].totalAlive())) red = i;
    const int blue = pickMissionFormation(oob, Side::Blue, sec.front);
    if (!sec.valid || red < 0 || blue < 0) return 0;
    auto& m = out[0];
    m.valid = 1;
    m.sectorIdx = uint8_t(idx);
    m.front = sec.front;
    m.redFormation = uint8_t(red);
    m.blueFormation = uint8_t(blue);
    m.opKind = sec.owner == uint8_t(SectorOwner::Blue) ? 2 : 0;
    m.intelConfidence = 85;
    m.priority = 2;
    m.expiresAtTick = kNoDeadline;
    m.estimatedEnemy = int16_t(oob[red].totalAlive());
    m.rewardCp = 5;
    m.expiryPenalty = 0;
    std::snprintf(m.title, sizeof m.title, "Final battle: %s", sec.name);
    std::snprintf(m.consequence, sizeof m.consequence, "Win here and the war is over");
    return 1;
}

// Expires missions whose deadline passed at `currentTick` and applies stated penalties.
inline int expireMissions(DynamicMission board[kMaxMissions],
                          Sector sectors[kMaxSectors],
                          DynamicEconomy& eco,
                          int currentTick) {
    int expired = 0;
    for (int i = 0; i < kMaxMissions; ++i) {
        auto& m = board[i];
        if (!m.valid || currentTick < m.expiresAtTick) continue;
        if (m.sectorIdx < kMaxSectors && sectors[m.sectorIdx].valid && m.expiryPenalty > 0) {
            Sector& sec = sectors[m.sectorIdx];
            sec.control = uint8_t(std::max(0, int(sec.control) - m.expiryPenalty));
            if (sec.control <= 30) sec.owner = uint8_t(SectorOwner::Red);
            else if (sec.control < 70) sec.owner = uint8_t(SectorOwner::Contested);
            char msg[96];
            std::snprintf(msg, sizeof msg, "Missed %s. Control fell %d%% to %d%%.", m.title, m.expiryPenalty, sec.control);
            eco.setEvent(EventKind::MissionExpire, msg);
        }
        m.valid = 0;
        ++expired;
    }
    return expired;
}

// What a rest cost. Shorter than `room` characters.
struct Missed { std::string sector; int fell = 0; };
inline void collectMissed(std::vector<Missed>& out, const DynamicMission* board, const Sector* sectors, int tick) {
    for (int i = 0; i < kMaxMissions; ++i) {
        const auto& m = board[i];
        if (!m.valid || tick < m.expiresAtTick || m.sectorIdx >= kMaxSectors || !sectors[m.sectorIdx].valid) continue;
        if (const int fell = std::min(int(m.expiryPenalty), int(sectors[m.sectorIdx].control)); fell > 0)
            out.push_back({sectors[m.sectorIdx].name, fell});
    }
}
inline std::string restNews(int hours, const std::vector<Missed>& missed, int expired, size_t room = 256) {
    const std::string text = "Rested " + std::to_string(hours) + "h. ";
    auto count = [](size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    if (missed.empty())
        return text + (expired ? count(expired, "operation") + " expired, no ground lost." : "Repairs and supply progressed.");
    const std::string start = text + "Missed " + count(missed.size(), "operation") + ". Control fell in ";
    std::string where;
    for (size_t i = 0; i < missed.size(); ++i)
        where += (!i ? "" : i + 1 == missed.size() ? " and " : ", ") + missed[i].sector + " (-" + std::to_string(missed[i].fell) + "%)";
    if (start.size() + where.size() + 1 >= room) where = count(missed.size(), "sector");
    return start + where + ".";
}

struct AiTickSummary {
    int  reservesCommitted = 0;
    int  offscreenBattles  = 0;
    int  fortified         = 0;
    bool eventTriggered    = false;
};

// Offscreen skirmish power score based purely on real formation stats (no cheating).
inline float formationPower(const Formation& f, const Sector& sec, bool defending) {
    float base = float(f.totalAlive()) * (0.75f + 0.15f * float(f.quality));
    float mods = (0.5f + 0.005f * float(f.readiness)) * (0.6f + 0.004f * float(f.supply));
    if (defending) {
        mods *= (1.0f + 0.08f * float(sec.fortified));
        if (sec.kind == uint8_t(SectorKind::Crossing)) mods *= 1.18f;
        else if (sec.kind == uint8_t(SectorKind::City)) mods *= 1.14f;
    }
    return base * mods;
}

// Offscreen battles can draw only local forces or an uncommitted reserve.
// A unit shown on several alternative player offers still fights only once.
using Commitments = uint32_t;
static_assert(kMaxFormations <= 32);
inline Commitments formationBit(int index) {
    return index >= 0 && index < kMaxFormations ? (1u << index) : 0;
}

inline int availableFormation(const Formation* oob, Side side, int front, Commitments busy) {
    int reserve = -1;
    for (int i = 0; i < kMaxFormations; ++i) {
        auto& f = oob[i];
        if ((busy & formationBit(i)) || f.side != uint8_t(side) || !f.combatCapable()) continue;
        if (f.front == front) return i;
        if (f.front == kFrontReserve && reserve < 0) reserve = i;
    }
    return reserve;
}

inline BattleLoss offscreenLosses(const Formation& f, int count) {
    BattleLoss loss{};
    for (int i = 0; i < f.poolCount && count > 0; ++i) {
        int n = std::min(count, int(f.pools[i].count));
        loss.add(f.pools[i].unitType, n);
        count -= n;
    }
    return loss;
}

// Runs one 6-hour Enemy Strategic AI + offscreen front resolution + emergent event tick.
inline AiTickSummary tickStrategicAi(Formation oob[kMaxFormations],
                                     Sector sectors[kMaxSectors],
                                     DynamicEconomy& eco,
                                     int playerFront,
                                     int currentTick,
                                     int difficulty,
                                     bool resolveOffscreen = true, Commitments busy = 0) {
    AiTickSummary sum{};
    // Sector depot/airfield bonuses feed supply to both sides' formations.
    for (int i = 0; i < kMaxFormations; ++i) {
        if (!oob[i].valid || oob[i].front >= 4) continue;
        int bonus = sectorSupplyBonus(sectors, static_cast<Side>(oob[i].side), oob[i].front);
        oob[i].supply = uint8_t(std::min(100, int(oob[i].supply) + bonus));
    }
    // Daily Command Point dividend from NATO-held Major Cities (every 4 ticks = 24h).
    if (currentTick > 0 && (currentTick % 4) == 0) {
        int cpGain = computeTheaterBonuses(sectors, Side::Blue).dailyCpBonus();
        if (cpGain > 0) {
            eco.commandPoints = int16_t(std::min(500, int(eco.commandPoints) + cpGain));
        }
    }

    // Hard AI checks more aggressively for threatened sectors and reserve commits.
    int commitThreshold = (difficulty == 0) ? 55 : (difficulty == 1 ? 45 : 35);
    for (int f = 0; f < 4; ++f) {
        int ri = pickEngagedFormation(oob, Side::Red, f);
        if (ri >= 0 && !(busy & formationBit(ri)) && oob[ri].front == f && oob[ri].strengthPct() < commitThreshold) {
            // Find a fresh RED reserve formation to rotate onto this front.
            for (int r = 0; r < kMaxFormations; ++r) {
                if (!(busy & formationBit(r)) && oob[r].valid && oob[r].side == uint8_t(Side::Red) &&
                    oob[r].front == kFrontReserve && oob[r].canAttack()) {
                    oob[r].front   = uint8_t(f);
                    oob[r].posture = uint8_t(Posture::Attack);
                    oob[ri].front  = kFrontReserve;
                    oob[ri].posture = uint8_t(Posture::Reserve);
                    ++sum.reservesCommitted;
                    eco.aiLastActionTick = currentTick;
                    char msg[96];
                    std::snprintf(msg, sizeof msg, "OPFOR sent %s to front %d.", oob[r].name, f + 1);
                    eco.setEvent(EventKind::AiReserve, msg);
                    break;
                }
            }
        }
        // NATO HQ also rotates reserves onto badly battered sectors so allied fronts don't collapse passively.
        int bi = pickEngagedFormation(oob, Side::Blue, f);
        if (bi >= 0 && !(busy & formationBit(bi)) && oob[bi].front == f && oob[bi].strengthPct() < 45) {
            for (int r = 0; r < kMaxFormations; ++r) {
                if (!(busy & formationBit(r)) && oob[r].valid && oob[r].side == uint8_t(Side::Blue) &&
                    oob[r].front == kFrontReserve && oob[r].combatCapable() && oob[r].strengthPct() >= 60) {
                    oob[r].front   = uint8_t(f);
                    oob[r].posture = uint8_t(Posture::Defend);
                    oob[bi].front  = kFrontReserve;
                    oob[bi].posture = uint8_t(Posture::Reserve);
                    char msg[96];
                    std::snprintf(msg, sizeof msg, "NATO sent %s to front %d.", oob[r].name, f + 1);
                    eco.setEvent(EventKind::Reinforce, msg);
                    break;
                }
            }
        }
        // Defending RED on key sectors digs in slowly.
        int sIdx = activeSectorForFront(sectors, f);
        if (sIdx >= 0 && sectors[sIdx].owner == uint8_t(SectorOwner::Red) &&
            sectors[sIdx].fortified < 3 && (stratRand(eco.rngSeed) % 100) < (difficulty == 0 ? 22u : 12u)) {
            ++sectors[sIdx].fortified;
            ++sum.fortified;
        }
        // Contested ground left alone gets works too, so waiting has a price.
        else if (sIdx >= 0 && sectors[sIdx].owner == uint8_t(SectorOwner::Contested) &&
                 sectors[sIdx].fortified < 3 && (stratRand(eco.rngSeed) % 100) < 4u) {
            const int level = ++sectors[sIdx].fortified;
            ++sum.fortified;
            char msg[96];
            std::snprintf(msg, sizeof msg, level >= 3 ? "Enemy armor at %s is dug in and under nets."
                                         : level == 2 ? "The enemy is digging in more tanks at %s."
                                                      : "The enemy is digging in at %s.", sectors[sIdx].name);
            eco.setEvent(EventKind::SectorPress, msg);
        }
    }

    // Resolve occasional offscreen clashes on non-player fronts so the whole theater lives.
    if (resolveOffscreen) {
        for (int f = 0; f < 4; ++f) {
            if (f == playerFront) continue;
            if ((stratRand(eco.rngSeed) % 100) >= 35u) continue;
            int sIdx = activeSectorForFront(sectors, f);
            int bi = availableFormation(oob, Side::Blue, f, busy);
            int ri = availableFormation(oob, Side::Red, f, busy);
            if (sIdx < 0 || bi < 0 || ri < 0) continue;
            busy |= formationBit(bi) | formationBit(ri);
            const Sector& sec = sectors[sIdx];
            bool redAtk = oob[ri].canAttack() && (static_cast<Posture>(oob[ri].posture) == Posture::Attack);
            float bp = formationPower(oob[bi], sec, redAtk);
            float rp = formationPower(oob[ri], sec, !redAtk);
            float roll = 0.80f + float(stratRand(eco.rngSeed) % 41u) * 0.01f; // 0.80 .. 1.20
            bool blueWon = (bp * roll) >= rp;

            int bLost = 1 + int(stratRand(eco.rngSeed) % 2u) + (blueWon ? 0 : 1);
            int rLost = 1 + int(stratRand(eco.rngSeed) % 2u) + (blueWon ? 1 : 0);
            auto bl = offscreenLosses(oob[bi], bLost);
            auto rl = offscreenLosses(oob[ri], rLost);
            applyLosses(oob[bi], bl, blueWon, currentTick);
            applyLosses(oob[ri], rl, !blueWon, currentTick);
            applyBattleToSector(sectors, f, blueWon, bl.total() + rl.total(), false);
            ++sum.offscreenBattles;
        }
    }

    // Update theater threat gauge.
    int redAlive = 0, blueAlive = 0;
    for (int i = 0; i < kMaxFormations; ++i) {
        const auto& f = oob[i];
        if (!f.valid) continue;
        if (f.side == uint8_t(Side::Red)) redAlive += f.totalAlive();
        else blueAlive += f.totalAlive();
    }
    int denom = std::max(1, redAlive + blueAlive);
    eco.aiPressure = uint8_t(std::clamp((redAlive * 100) / denom, 0, 100));

    // Small pool of emergent events (~12% per tick) for replayability.
    if ((stratRand(eco.rngSeed) % 100) < 12u) {
        sum.eventTriggered = true;
        uint32_t ev = stratRand(eco.rngSeed) % 4u;
        if (ev == 0) {
            eco.commandPoints = int16_t(std::min(500, int(eco.commandPoints) + 3));
            eco.intelAccuracy = uint8_t(std::min(98, int(eco.intelAccuracy) + 8));
            eco.setEvent(EventKind::IntelWindfall, "Recon flights gained 3 CP and better intel.");
        } else if (ev == 1) {
            int bi = pickEngagedFormation(oob, Side::Blue, playerFront);
            if (bi >= 0) {
                oob[bi].readiness = uint8_t(std::min(100, int(oob[bi].readiness) + 12));
                char msg[96];
                std::snprintf(msg, sizeof msg, "Veteran crews raised %s readiness by 12.", oob[bi].name);
                eco.setEvent(EventKind::VetRecovery, msg);
            }
        } else if (ev == 2) {
            for (int i = 0; i < kMaxFormations; ++i) {
                if (oob[i].front == kFrontReserve && canSupplyMission(oob[i], Side::Blue)) {
                    if (!oob[i].poolCount || oob[i].pools[0].count == oob[i].pools[0].maxCount) continue;
                    oob[i].addVehicle(oob[i].pools[0].unitType, 1);
                    char msg[96];
                    std::snprintf(msg, sizeof msg, "%s received a replacement vehicle.", oob[i].name);
                    eco.setEvent(EventKind::Reinforce, msg);
                    break;
                }
            }
        } else {
            int target = (playerFront + 1 + int(stratRand(eco.rngSeed) % 3u)) % 4;
            int sIdx = activeSectorForFront(sectors, target);
            if (sIdx >= 0) {
                sectors[sIdx].control = uint8_t(std::max(0, int(sectors[sIdx].control) - 8));
                if (sectors[sIdx].control <= 30) sectors[sIdx].owner = uint8_t(SectorOwner::Red);
                else if (sectors[sIdx].control < 70) sectors[sIdx].owner = uint8_t(SectorOwner::Contested);
                char msg[96];
                std::snprintf(msg, sizeof msg, "An enemy probe took 8%% control in %s.", sectors[sIdx].name);
                eco.setEvent(EventKind::SectorPress, msg);
            }
        }
    }
    return sum;
}

} // namespace m1::dynamic
