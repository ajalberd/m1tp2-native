#pragma once
// Headless Poland strategic sector map & territory control.
// 20 sectors arranged across the 4 fronts (5 per corridor, depth 0 Blue HQ .. 4 Red HQ).
// No Win32 UI or engine pointer dependencies. See docs/DYNAMIC_CAMPAIGN.md section 5.3.
#include "formations.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace m1::dynamic {

inline constexpr int kMaxSectors       = 20; // 4 fronts x 5 depths
inline constexpr int kSectorsPerFront  = 5;
inline constexpr uint8_t kNoSector     = 0xFF;

enum class SectorKind : uint8_t {
    Town     = 0,
    City     = 1,
    Crossing = 2,
    Depot    = 3,
    Airfield = 4,
    Ridge    = 5,
};

enum class SectorOwner : uint8_t {
    Blue      = 0,
    Red       = 1,
    Contested = 2,
};

inline const char* sectorKindName(uint8_t k) {
    switch (static_cast<SectorKind>(k)) {
        case SectorKind::Town:     return "Town";
        case SectorKind::City:     return "City";
        case SectorKind::Crossing: return "Junction";
        case SectorKind::Depot:    return "Depot";
        case SectorKind::Airfield: return "Airfield";
        case SectorKind::Ridge:    return "Ridge";
        default:                   return "?";
    }
}

inline const char* sectorOwnerName(uint8_t o) {
    switch (static_cast<SectorOwner>(o)) {
        case SectorOwner::Blue:      return "NATO";
        case SectorOwner::Red:       return "OPFOR";
        case SectorOwner::Contested: return "Contested";
        default:                     return "?";
    }
}

struct Sector {
    char    name[16]{};
    uint8_t valid     = 0;
    uint8_t front     = 0;  // 0..3 (RED, GRN, YEL, BLU)
    uint8_t depth     = 0;  // 0=Blue rear .. 4=Red rear
    uint8_t kind      = 0;  // SectorKind
    uint8_t owner     = 2;  // SectorOwner
    uint8_t value     = 1;  // 1=standard, 2=key objective
    uint8_t control   = 50; // 0=full Red, 50=contested, 100=full Blue
    uint8_t damage    = 0;  // 0..100 battlefield devastation
    int16_t gx        = 0;  // Poland world grid X (0..1920)
    int16_t gz        = 0;  // Poland world grid Z (0..1920)
    uint8_t fortified = 0;  // 0..3
    uint8_t battles   = 0;  // battles fought in sector
    uint8_t pad[2]{};

    bool validSector() const {
        if (!valid) return true;
        return valid == 1 &&
               front <= 3 &&
               depth < kSectorsPerFront &&
               kind <= 5 &&
               owner <= 2 &&
               value >= 1 && value <= 3 &&
               control <= 100 &&
               damage <= 100 &&
               fortified <= 3 &&
               std::memchr(name, 0, sizeof name) != nullptr;
    }
};
static_assert(sizeof(Sector) == 32);

inline Sector makeSector(const char* name, uint8_t front, uint8_t depth, SectorKind kind,
                         int16_t gx, int16_t gz, uint8_t value = 1) {
    Sector s{};
    std::snprintf(s.name, sizeof s.name, "%s", name);
    s.valid   = 1;
    s.front   = front;
    s.depth   = depth;
    s.kind    = static_cast<uint8_t>(kind);
    s.value   = value;
    s.gx      = gx;
    s.gz      = gz;
    if (depth <= 1) {
        s.owner   = uint8_t(SectorOwner::Blue);
        s.control = depth == 0 ? 100 : 85;
    } else if (depth == 2) {
        s.owner   = uint8_t(SectorOwner::Contested);
        s.control = 50;
    } else {
        s.owner   = uint8_t(SectorOwner::Red);
        s.control = depth == 3 ? 15 : 0;
    }
    s.fortified = (kind == SectorKind::City || kind == SectorKind::Crossing) ? 1 : 0;
    return s;
}

// Seeds the 20-sector theater map. Poland (theaterId == 1) anchors EVERY sector
// to real World/poland/objects.txt cities (TOWN 1/2), airbases (TOWN 4), depots
// (TOWN 7/8), river crossings, and highland ridges — zero empty pastures or lakes.
inline void seedSectors(Sector out[kMaxSectors], int theaterId) {
    for (int i = 0; i < kMaxSectors; ++i) out[i] = Sector{};
    if (theaterId == 1) {
        // Front 0 (RED — Northern corridor: real airbases, major cities & 5-11 highway hubs)
        out[0]  = makeSector("West Airbase",   0, 0, SectorKind::Airfield, 359,  855,  2); // stock T4 + T1 river city
        out[1]  = makeSector("Torun Junction", 0, 1, SectorKind::Crossing, 423,  375,  1); // real T2 + 5 highways
        out[2]  = makeSector("Bydgoszcz Hub",  0, 2, SectorKind::City,     746,  393,  2); // real T1 + T4 strip + 7 roads
        out[3]  = makeSector("Olsztyn Depot",  0, 3, SectorKind::Depot,    1046, 329,  2); // real T1 + 11 highways
        out[4]  = makeSector("East Airbase",   0, 4, SectorKind::Airfield, 1315, 287,  2); // stock T4 + T1 + 5 roads
        // Front 1 (GRN — North-Central corridor: river city -> central junctions -> eastern twin city)
        out[5]  = makeSector("Poznan Staging", 1, 0, SectorKind::Depot,    431,  1038, 2); // real T1 river city (6.7% river, 6 roads)
        out[6]  = makeSector("Konin Town",     1, 1, SectorKind::Ridge,    790,  751,  1); // real T2 + 5 roads
        out[7]  = makeSector("Plock Junction", 1, 2, SectorKind::Crossing, 918,  978,  2); // real T2 + 6 highways
        out[8]  = makeSector("Ostroleka",      1, 3, SectorKind::Town,     1151, 753,  1); // real T1 + 5 roads
        out[9]  = makeSector("Bialystok HQ",   1, 4, SectorKind::City,     1627, 844,  2); // real twin T1 + lakes + 3 roads
        // Front 2 (YEL — South-Central corridor: staging city -> ridge FOB -> 10-road twin city -> 4-district citadel)
        out[10] = makeSector("Wroclaw Depot",  2, 0, SectorKind::Depot,    435,  1369, 2); // real T1 + river + 4 roads
        out[11] = makeSector("Lodz Ridge",     2, 1, SectorKind::Town,     760,  1280, 1); // real T7 FOB on 870m ridge
        out[12] = makeSector("Radom City",     2, 2, SectorKind::City,     907,  1248, 2); // real twin T1 + T8 works + 10 roads
        out[13] = makeSector("Siedlce Yard",   2, 3, SectorKind::Depot,    1140, 1162, 2); // real twin T1 + lake + 4 roads
        out[14] = makeSector("Brest Citadel",  2, 4, SectorKind::Crossing, 1590, 1353, 2); // real 4x T1 mega-city + SAM + 5 roads
        // Front 3 (BLU — Southern highland corridor: highland cities & ridges)
        out[15] = makeSector("Opole City",     3, 0, SectorKind::City,     600,  1601, 2); // real T1 highland city (773m, 5 roads)
        out[16] = makeSector("Kielce Heights", 3, 1, SectorKind::Ridge,    870,  1608, 1); // real T3 + 769m ridge + 4 roads
        out[17] = makeSector("Tarnow Pass",    3, 2, SectorKind::Crossing, 1106, 1650, 2); // real T2 + 859m highland pass
        out[18] = makeSector("Lublin Depot",   3, 3, SectorKind::Depot,    1338, 1548, 2); // real twin T1 + 6 roads
        out[19] = makeSector("Chelm Sector",   3, 4, SectorKind::City,     1413, 1689, 2); // real T7 FOB + SAM + 4x T1 city + 5 roads
        return;
    }

    if (theaterId == 4) {
        // Iraq (Operation Desert Storm) — compressed, fun landmark corridors anchored
        // to populated World/Iraq/objects.txt airbases, SAM belts, depots, refineries & oases.
        // Front 0 (North — Euphrates / Left Hook)
        out[0]  = makeSector("Al-Salman FOB",  0, 0, SectorKind::Depot,    498,  481,  2); // oasis staging FOB
        out[1]  = makeSector("Tallil Airbase", 0, 1, SectorKind::Airfield, 728,  141,  2); // real T4 airbase + T7 depot
        out[2]  = makeSector("Jalibah Depot",  0, 2, SectorKind::Depot,    1010, 315,  2); // depot on Highway 8, midway along the corridor
        out[3]  = makeSector("Rumaila Airbase",0, 3, SectorKind::Airfield, 1305, 480,  2); // real T4 airbase + desert town
        out[4]  = makeSector("Basra Refinery", 0, 4, SectorKind::City,     1749, 190,  2); // real T8 industrial + T6 SAM
        // Front 1 (North-Central — 73 Easting & Airbase Belt)
        out[5]  = makeSector("KKMC Staging",   1, 0, SectorKind::Depot,    446,  949,  2); // real T8 logistics hub
        out[6]  = makeSector("Al-Batin Ridge", 1, 1, SectorKind::Airfield, 485,  764,  2); // real T4 forward airbase
        out[7]  = makeSector("73 Easting",     1, 2, SectorKind::Crossing, 762,  1079, 2); // iconic desert tank clash
        out[8]  = makeSector("Ali Al-Salem",   1, 3, SectorKind::Airfield, 1019, 938,  2); // real T4 airbase + T7 depot
        out[9]  = makeSector("Safwan Depot",   1, 4, SectorKind::Depot,    1619, 611,  2); // real T7 supply depot
        // Front 2 (South-Central — Highway of Death & Burning Oilfields)
        out[10] = makeSector("Hafar Staging",  2, 0, SectorKind::Depot,    443,  1274, 2); // real T6 fortified base
        out[11] = makeSector("Al-Jaber Base",  2, 1, SectorKind::Airfield, 572,  1399, 2); // real T4 airbase + T8 refinery
        out[12] = makeSector("Mutla Ridge",    2, 2, SectorKind::Ridge,    719,  1328, 2); // Highway of Death chokepoint
        out[13] = makeSector("Highway 80",     2, 3, SectorKind::Crossing, 1437, 1463, 2); // real T6 SAM ambush corridor
        out[14] = makeSector("Burgan Oilfield",2, 4, SectorKind::City,     1471, 1252, 2); // real T8 burning oilfield hub
        // Front 3 (South — SAM Belt & Coastal Kuwait)
        out[15] = makeSector("Khafji Base",    3, 0, SectorKind::Town,     334,  1586, 1); // real T9 coastal checkpoint
        out[16] = makeSector("SAM Belt West",  3, 1, SectorKind::Ridge,    541,  1621, 2); // real T6 fortified SAM line
        out[17] = makeSector("Al-Wafra Field", 3, 2, SectorKind::Airfield, 934,  1602, 2); // real T4 desert airbase
        out[18] = makeSector("Mina Depot",     3, 3, SectorKind::Depot,    1352, 1609, 2); // real T9 oasis supply depot
        out[19] = makeSector("Kuwait City",    3, 4, SectorKind::City,     1680, 1593, 2); // real T6 coastal SAM + HQ
        // The Saddam Line, Mutla Ridge and the capital start with deeper works.
        out[7].fortified = out[12].fortified = out[13].fortified = out[16].fortified = 2;
        out[19].fortified = 3;
        return;
    }

    static const char* const kFrontTag[4] = {"N", "NC", "SC", "S"};
    for (int f = 0; f < 4; ++f) {
        for (int d = 0; d < kSectorsPerFront; ++d) {
            char name[16]{};
            SectorKind k = (d == 0 || d == 4) ? SectorKind::City
                         : (d == 2) ? SectorKind::Crossing
                         : (d == 3) ? SectorKind::Depot : SectorKind::Town;
            std::snprintf(name, sizeof name, "%s Sector %d", kFrontTag[f], d + 1);
            out[f * kSectorsPerFront + d] = makeSector(name, uint8_t(f), uint8_t(d), k,
                                                       int16_t(350 + d * 300), int16_t(450 + f * 350),
                                                       (k == SectorKind::City || k == SectorKind::Depot) ? 2 : 1);
        }
    }
}

inline int sectorIndex(int front, int depth) {
    if (front < 0 || front > 3 || depth < 0 || depth >= kSectorsPerFront) return -1;
    return front * kSectorsPerFront + depth;
}

// Returns the active frontline sector index (0..19) for `front`.
inline int activeSectorForFront(const Sector sectors[kMaxSectors], int front) {
    if (front < 0 || front > 3) return -1;
    int base = front * kSectorsPerFront;
    for (int d = 0; d < kSectorsPerFront; ++d)
        if (sectors[base + d].valid && sectors[base + d].owner == uint8_t(SectorOwner::Contested))
            return base + d;
    for (int d = 0; d < kSectorsPerFront - 1; ++d) {
        uint8_t a = sectors[base + d].owner;
        uint8_t b = sectors[base + d + 1].owner;
        if (a != b) return (b == uint8_t(SectorOwner::Red)) ? (base + d + 1) : (base + d);
    }
    if (sectors[base].owner == uint8_t(SectorOwner::Blue)) return base + kSectorsPerFront - 1;
    return base;
}

struct SectorOutcome {
    int  sectorIdx = -1;
    bool flipped   = false;
    uint8_t oldOwner = 2;
    uint8_t newOwner = 2;
};

// Updates control, owner, damage, and front line progression for a specific sector.
inline SectorOutcome applyBattleToSectorIndex(Sector sectors[kMaxSectors], int idx,
                                              bool blueWon, int totalLosses, bool bonusAdvance,
                                              bool defenderDestroyed = false, int share = 100,
                                              bool keepContested = false) {
    SectorOutcome out{};
    if (idx < 0 || idx >= kMaxSectors || !sectors[idx].valid) return out;
    Sector& s = sectors[idx];
    const int front = s.front;
    out.sectorIdx = idx;
    out.oldOwner  = s.owner;

    int delta = blueWon ? (bonusAdvance ? 42 : 28) : -26;
    // Crossing / fortified terrain slows attackers.
    if (delta > 0 && s.fortified > 0) delta = std::max(14, delta - 4 * s.fortified);
    // A win that stops at the main objective gains only part of the ground.
    if (delta > 0) delta = (delta * std::clamp(share, 0, 200) + 50) / 100;
    s.control = uint8_t(std::clamp(int(s.control) + delta, 0, 100));
    if (blueWon && defenderDestroyed && s.control < 70) s.control = 72;
    // Nobody is left to hold ground that wasn't NATO's before.
    if (blueWon && keepContested && out.oldOwner != uint8_t(SectorOwner::Blue)) s.control = std::min<uint8_t>(s.control, 69);
    s.battles = uint8_t(std::min(255, int(s.battles) + 1));
    s.damage  = uint8_t(std::min(100, int(s.damage) + std::clamp(totalLosses * 4 + 6, 6, 28)));

    if (s.control >= 70) s.owner = uint8_t(SectorOwner::Blue);
    else if (s.control <= 30) s.owner = uint8_t(SectorOwner::Red);
    else s.owner = uint8_t(SectorOwner::Contested);

    out.newOwner = s.owner;
    out.flipped  = (out.oldOwner != out.newOwner);
    // The enemy's works face the wrong way once NATO holds the ground.
    if (out.flipped && s.owner == uint8_t(SectorOwner::Blue)) s.fortified = 0;

    // Push the line of contact into the neighbor when a sector changes hands cleanly.
    if (out.flipped && s.owner == uint8_t(SectorOwner::Blue) && s.depth + 1 < kSectorsPerFront) {
        int next = sectorIndex(front, s.depth + 1);
        if (next >= 0 && sectors[next].owner == uint8_t(SectorOwner::Red)) {
            sectors[next].owner   = uint8_t(SectorOwner::Contested);
            sectors[next].control = 40;
        }
    } else if (out.flipped && s.owner == uint8_t(SectorOwner::Red) && s.depth > 0) {
        int prev = sectorIndex(front, s.depth - 1);
        if (prev >= 0 && sectors[prev].owner == uint8_t(SectorOwner::Blue)) {
            sectors[prev].owner   = uint8_t(SectorOwner::Contested);
            sectors[prev].control = 60;
        }
    }
    return out;
}

// Updates control, owner, damage, and front line progression after a battle on `front`.
inline SectorOutcome applyBattleToSector(Sector sectors[kMaxSectors], int front,
                                         bool blueWon, int totalLosses, bool bonusAdvance) {
    return applyBattleToSectorIndex(sectors, activeSectorForFront(sectors, front), blueWon, totalLosses, bonusAdvance);
}

// Continuous NATO control percentage (0..100) across a corridor's 5 sectors.
inline int corridorProgressPct(const Sector sectors[kMaxSectors], int front) {
    if (front < 0 || front > 3) return 50;
    int sum = 0, count = 0;
    for (int d = 0; d < kSectorsPerFront; ++d) {
        int idx = sectorIndex(front, d);
        if (idx >= 0 && sectors[idx].valid) { sum += sectors[idx].control; ++count; }
    }
    return count > 0 ? std::clamp(sum / count, 0, 100) : 50;
}

// Maps 0..100% NATO advance onto native front node index (0 = Enemy HQ, maxNodes-1 = Friendly HQ).
inline int corridorNodeFromPct(int pct, int maxNodes) {
    if (maxNodes <= 1) return 0;
    int clamped = std::clamp(pct, 0, 100);
    return ((maxNodes - 1) * (100 - clamped) + 50) / 100;
}

// The stock game ends the campaign when a battle is won at the first node or lost at the last.
inline int nodeInPlay(int node, int maxNodes) {
    return maxNodes < 3 ? node : std::clamp(node, 1, maxNodes - 2);
}

enum class TheaterOutcome : uint8_t {
    Ongoing      = 0,
    NatoVictory  = 1,
    OpforVictory = 2,
};

inline TheaterOutcome evaluateTheaterOutcome(const Sector sectors[kMaxSectors],
                                             const Formation oob[kMaxFormations],
                                             int& outBlueSec, int& outRedSec) {
    int cont = 0, blueHq = 0, redHq = 0;
    outBlueSec = outRedSec = 0;
    for (int i = 0; i < kMaxSectors; ++i) {
        const auto& s = sectors[i];
        if (!s.valid) continue;
        if (s.owner == uint8_t(SectorOwner::Blue)) {
            ++outBlueSec;
            if (s.depth == kSectorsPerFront - 1) ++redHq;
        } else if (s.owner == uint8_t(SectorOwner::Red)) {
            ++outRedSec;
            if (s.depth == 0) ++blueHq;
        } else {
            ++cont;
        }
    }
    int blueAlive = 0, redAlive = 0;
    for (int i = 0; i < kMaxFormations; ++i) {
        if (!oob[i].valid) continue;
        if (oob[i].side == uint8_t(Side::Blue)) blueAlive += oob[i].totalAlive();
        else redAlive += oob[i].totalAlive();
    }
    if (outBlueSec >= 15 || redHq == 4 || redAlive == 0) return TheaterOutcome::NatoVictory;
    if (outRedSec >= 15 || blueHq == 4 || blueAlive == 0) return TheaterOutcome::OpforVictory;
    (void)cont;
    return TheaterOutcome::Ongoing;
}

// The war as the player sees it. Dominating the theater opens one final battle for the capital.
enum class War : uint8_t { Fighting, Final, Won, Lost };
inline int capitalSector(int theaterId) { return theaterId == 1 ? 14 : 19; } // Brest or Kuwait City

// Counts controlled sectors per side across the theater.
inline void countSectorControl(const Sector sectors[kMaxSectors], int& blue, int& red, int& contested) {
    blue = red = contested = 0;
    for (int i = 0; i < kMaxSectors; ++i) {
        if (!sectors[i].valid) continue;
        if (sectors[i].owner == uint8_t(SectorOwner::Blue)) ++blue;
        else if (sectors[i].owner == uint8_t(SectorOwner::Red)) ++red;
        else ++contested;
    }
}

// Extra supply per 6-hour tick granted by controlled Depots and Airbases on `front`.
inline int sectorSupplyBonus(const Sector sectors[kMaxSectors], Side side, int front) {
    uint8_t want = (side == Side::Blue) ? uint8_t(SectorOwner::Blue) : uint8_t(SectorOwner::Red);
    int bonus = 0;
    for (int d = 0; d < kSectorsPerFront; ++d) {
        int idx = sectorIndex(front, d);
        if (idx < 0 || !sectors[idx].valid || sectors[idx].owner != want) continue;
        auto k = static_cast<SectorKind>(sectors[idx].kind);
        if (k == SectorKind::Depot) bonus += 4;
        else if (k == SectorKind::Airfield) bonus += 2;
        else if (k == SectorKind::City) bonus += 1;
    }
    return bonus;
}

// True if `side` controls at least one airfield anywhere in the theater.
inline bool sideControlsAirfield(const Sector sectors[kMaxSectors], Side side) {
    uint8_t want = (side == Side::Blue) ? uint8_t(SectorOwner::Blue) : uint8_t(SectorOwner::Red);
    for (int i = 0; i < kMaxSectors; ++i)
        if (sectors[i].valid && sectors[i].kind == uint8_t(SectorKind::Airfield) && sectors[i].owner == want)
            return true;
    return false;
}

// Strategic bonuses earned by controlling Major Cities, Airfields, Depots, and Crossings.
struct TheaterControlBonuses {
    int cities    = 0;
    int airfields = 0;
    int depots    = 0;
    int crossings = 0;
    int reqBudgetBonus() const { return std::min(2, (cities + 1) / 2); } // +1 pt at 1+ cities, +2 pts at 3+ cities
    int dailyCpBonus()   const { return std::min(3, cities); }           // +1 CP/day per held Major City (cap +3)
    int intelBonus()     const { return airfields > 0 ? 10 : 0; }        // +10% intel when holding an airbase
};

inline TheaterControlBonuses computeTheaterBonuses(const Sector sectors[kMaxSectors], Side side = Side::Blue) {
    TheaterControlBonuses b{};
    uint8_t want = (side == Side::Blue) ? uint8_t(SectorOwner::Blue) : uint8_t(SectorOwner::Red);
    for (int i = 0; i < kMaxSectors; ++i) {
        const auto& s = sectors[i];
        if (!s.valid || s.owner != want) continue;
        switch (static_cast<SectorKind>(s.kind)) {
            case SectorKind::City:     ++b.cities;    break;
            case SectorKind::Airfield: ++b.airfields; break;
            case SectorKind::Depot:    ++b.depots;    break;
            case SectorKind::Crossing: ++b.crossings; break;
            default: break;
        }
    }
    return b;
}

} // namespace m1::dynamic
