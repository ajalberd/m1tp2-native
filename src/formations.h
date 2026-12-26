#pragma once
// Headless persistent formations (order of battle) for both sides.
// Maps vehicle inventories onto verified native M1TP2 platoon table IDs (0x4847E0).
// No Win32 UI or engine pointer dependencies. See docs/DYNAMIC_CAMPAIGN.md section 5.2.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace m1::dynamic {

inline constexpr int kMaxFormations     = 12; // 6 Blue + 6 Red
inline constexpr int kMaxFormationTypes = 4;
inline constexpr uint8_t kUnitUnused    = 0xFF;
inline constexpr uint8_t kFrontReserve  = 4;
inline constexpr uint8_t kNoFormation   = 0xFF;

enum class Side : uint8_t { Blue = 0, Red = 1 };
enum class Posture : uint8_t {
    Reserve   = 0,
    Attack    = 1,
    Defend    = 2,
    Withdrawn = 3,
    Depleted  = 4,
};
enum class FormationRole : uint8_t {
    Armor     = 0,
    Mech      = 1,
    Recon     = 2,
    Coalition = 3,
    Reserve   = 4,
};

inline const char* postureName(uint8_t p) {
    switch (static_cast<Posture>(p)) {
        case Posture::Reserve:   return "Reserve";
        case Posture::Attack:    return "Attack";
        case Posture::Defend:    return "Defend";
        case Posture::Withdrawn: return "Withdrawn";
        case Posture::Depleted:  return "Depleted";
        default:                 return "?";
    }
}

inline const char* qualityName(uint8_t q) {
    switch (q) {
        case 0: return "Green";
        case 1: return "Regular";
        case 2: return "Veteran";
        case 3: return "Elite";
        default: return "?";
    }
}

inline const char* unitShortName(uint8_t unitType) {
    switch (unitType) {
        case 0:  return "M1A2";
        case 1:  return "M2A3";
        case 2:  return "M3A3";
        case 3:  return "M5 ADV";
        case 8:  return "Avenger";
        case 15: return "M113A3";
        case 16: return "M901";
        case 27: return "T-90E";
        case 28: return "T-80U";
        case 29: return "T-72B1";
        case 30: return "T-72M1";
        case 31: return "BMP-3";
        case 32: return "BMP-2";
        case 33: return "BMP-1";
        case 39: return "BRDM-2";
        case 40: return "2S6";
        case 41: return "ZSU-23";
        case 50: return "SA-15";
        case 51: return "Chall.II";
        case 52: return "Warrior";
        case 53: return "Leo 2A5";
        case 54: return "Marder";
        default: return "Veh";
    }
}

// Broad tactical class for medium/low-intel rough estimates: 0=MBT, 1=IFV/APC, 2=Recon, 3=AD/SAM.
inline int unitTacticalClass(uint8_t unitType) {
    switch (unitType) {
        case 0: case 27: case 28: case 29: case 30: case 51: case 53: return 0; // MBT
        case 1: case 15: case 16: case 31: case 32: case 33: case 52: case 54: return 1; // IFV/APC
        case 2: case 39: return 2; // Recon
        case 3: case 8: case 40: case 41: case 50: return 3; // AD/SAM
        default: return 1;
    }
}

// Older Soviet equipment issued when high-end formations take heavy losses.
inline uint8_t downgradeUnit(uint8_t unitType) {
    switch (unitType) {
        case 27: return 28; // T-90E -> T-80U
        case 28: return 29; // T-80U -> T-72B1
        case 29: return 30; // T-72B1 -> T-72M1
        case 31: return 32; // BMP-3 -> BMP-2
        case 32: return 33; // BMP-2 -> BMP-1
        case 40: return 41; // 2S6 -> ZSU-23-4
        default: return unitType;
    }
}

struct VehiclePool {
    uint8_t unitType = kUnitUnused;
    uint8_t count    = 0;
    uint8_t maxCount = 0;
    uint8_t pad      = 0;
};
static_assert(sizeof(VehiclePool) == 4);

struct Formation {
    char        name[24]{};
    uint8_t     valid       = 0;
    uint8_t     side        = 0; // Side
    uint8_t     front       = 0; // 0..3 or kFrontReserve (4)
    uint8_t     posture     = 0; // Posture
    uint8_t     quality     = 1; // 0..3
    uint8_t     readiness   = 100;
    uint8_t     supply      = 100;
    uint8_t     role        = 0; // FormationRole
    uint8_t     poolCount   = 0; // 0..4
    uint8_t     battles     = 0;
    uint8_t     victories   = 0;
    uint8_t     mergedCount = 0;
    VehiclePool pools[kMaxFormationTypes]{};
    uint16_t    lostTotal   = 0;
    uint16_t    lastBattle  = 0;

    int totalAlive() const {
        int s = 0;
        for (int i = 0; i < poolCount && i < kMaxFormationTypes; ++i)
            if (pools[i].unitType != kUnitUnused) s += pools[i].count;
        return s;
    }
    int totalMax() const {
        int s = 0;
        for (int i = 0; i < poolCount && i < kMaxFormationTypes; ++i)
            if (pools[i].unitType != kUnitUnused) s += pools[i].maxCount;
        return s;
    }
    int strengthPct() const {
        int mx = totalMax();
        return mx > 0 ? (totalAlive() * 100) / mx : 0;
    }
    bool combatCapable() const {
        return valid && totalAlive() > 0 && strengthPct() >= 25 && readiness >= 30 &&
               static_cast<Posture>(posture) != Posture::Withdrawn &&
               static_cast<Posture>(posture) != Posture::Depleted;
    }
    bool canAttack() const {
        return combatCapable() && strengthPct() >= 55 && readiness >= 55 && supply >= 45;
    }
    bool validFormation() const {
        if (!valid) return true;
        if (valid != 1 || side > 1 || front > kFrontReserve || posture > 4 ||
            quality > 3 || readiness > 100 || supply > 100 || role > 4 ||
            poolCount > kMaxFormationTypes || !std::memchr(name, 0, sizeof name)) {
            return false;
        }
        for (int i = 0; i < poolCount; ++i) {
            if (pools[i].unitType == kUnitUnused || pools[i].unitType >= 94) return false;
            if (pools[i].count > pools[i].maxCount) return false;
        }
        return true;
    }
    void setPool(int idx, uint8_t unitType, uint8_t maxCount) {
        if (idx < 0 || idx >= kMaxFormationTypes) return;
        pools[idx] = {unitType, maxCount, maxCount, 0};
        if (idx + 1 > poolCount) poolCount = uint8_t(idx + 1);
    }
    int findPool(uint8_t unitType) const {
        for (int i = 0; i < poolCount && i < kMaxFormationTypes; ++i)
            if (pools[i].unitType == unitType) return i;
        return -1;
    }
    void addVehicle(uint8_t unitType, int qty) {
        if (qty <= 0 || unitType >= 94) return;
        int idx = findPool(unitType);
        if (idx >= 0) {
            pools[idx].count = uint8_t(std::min(int(pools[idx].maxCount), int(pools[idx].count) + qty));
            return;
        }
        if (poolCount < kMaxFormationTypes) {
            uint8_t add = uint8_t(std::min(255, qty));
            pools[poolCount++] = {unitType, add, add, 0};
        }
    }
};
static_assert(sizeof(Formation) == 56);

// Destroyed vehicles tallied by native unit ID (0..93) for one side in a battle.
struct BattleLoss {
    static constexpr int kUnits = 94;
    uint8_t counts[kUnits]{};
    int total() const {
        int s = 0;
        for (auto c : counts) s += c;
        return s;
    }
    void add(int unitType, int n = 1) {
        if (unitType >= 0 && unitType < kUnits && n > 0)
            counts[unitType] = uint8_t(std::min(255, int(counts[unitType]) + n));
    }
};

// Enemy tanks and infantry carriers come in several models. A dug-in outpost has its own, so its
// platoon is paid from the pool of that kind with the most left outside the attack. -1: it has none.
inline int outpostPool(const Formation& f, const BattleLoss& attacking, int unit) {
    auto kind = [](int u) { return u >= 27 && u <= 30 ? 1 : u >= 31 && u <= 33 ? 2 : 0; };
    int best = -1, most = -256;
    for (int i = 0; i < f.poolCount && i < kMaxFormationTypes; ++i) {
        const int u = f.pools[i].unitType;
        if (!f.pools[i].count || u >= BattleLoss::kUnits || !kind(u) || kind(u) != kind(unit)) continue;
        const int spare = int(f.pools[i].count) - attacking.counts[u];
        if (spare > most) { best = u; most = spare; }
    }
    return best;
}

struct FormationLossSummary {
    int  removed   = 0;
    bool withdrew  = false;
    bool depleted  = false;
    bool lostAttck = false;
};

struct FormationTickSummary {
    int reinforced = 0;
    int returned   = 0;
    int merged     = 0;
};

// Short status/quality badge for tooltips and briefing cards.
inline const char* formationThreatBadge(const Formation& f) {
    if (!f.valid || f.totalAlive() <= 0) return "DEPLETED";
    if (static_cast<Posture>(f.posture) == Posture::Withdrawn) return "REARGUARD";
    if (f.front == kFrontReserve) return "RESERVE";
    return qualityName(f.quality);
}

// "Several T-80U, BMP-2, few ZSU-23": a word is not repeated.
// Scouts report sizes in words. Exact enemy numbers take a recon flight.
inline constexpr int kExactIntel = 95;
inline const char* countWord(int n) { return n <= 0 ? "no" : n == 1 ? "one" : n <= 3 ? "few" : n <= 9 ? "several" : "many"; }
inline const char* strengthWord(int alive, int full) {
    if (alive <= 0) return "destroyed";
    return alive * 20 >= full * 17 ? "strong" : alive * 2 > full ? "weakened" : alive * 4 > full ? "badly weakened" : "nearly destroyed";
}
inline const char* fortWord(int level) { return level >= 3 ? "Heavily dug in" : level == 2 ? "Well dug in" : "Lightly dug in"; }

// Formats an evocative force makeup summary instead of dry "Est. X veh".
// BLUE formations show exact live pools; RED formations scale detail with intelConfidence
// (deterministic fuzzy estimates so text never flickers between frames).
inline void formatForceEstimate(const Formation& f, int intelConfidence, char* out, size_t cap,
                                bool compact = false) {
    if (!out || !cap) return;
    out[0] = '\0';
    if (!f.valid || f.totalAlive() <= 0) {
        std::snprintf(out, cap, "Depleted");
        return;
    }
    const bool isBlue = (f.side == uint8_t(Side::Blue));
    const int intel = isBlue ? 100 : std::clamp(intelConfidence, 15, 100);
    // Deterministic small jitter per pool for RED so estimates feel like real recon.
    auto fuzzy = [&](int actual, int salt) -> int {
        if (isBlue || intel >= kExactIntel || actual <= 2) return actual;
        uint32_t h = uint32_t(f.name[0]) * 2654435761u ^ uint32_t(salt * 2246822519u) ^ uint32_t(actual * 3266489917u);
        int spread = std::max(1, (100 - intel) * actual / 220);
        int delta = int((h >> 16) % uint32_t(2 * spread + 1)) - spread;
        return std::max(1, actual + delta);
    };

    if (intel >= 70) {
        // High intel (or BLUE): real vehicle types (e.g. "several T-80U, few BMP-2")
        int pos = 0, shown = 0;
        const char* last = "";
        const int maxPools = compact ? 3 : kMaxFormationTypes;
        bool hasAd = false;
        for (int i = 0; i < f.poolCount && i < kMaxFormationTypes; ++i) {
            const auto& pl = f.pools[i];
            if (pl.unitType == kUnitUnused || pl.count == 0) continue;
            if (unitTacticalClass(pl.unitType) == 3) hasAd = true;
            if (shown >= maxPools) continue;
            int n = fuzzy(pl.count, i + 1);
            const char* prefix = shown == 0 ? "" : ", ";
            const char* word = countWord(n);
            const bool same = !std::strcmp(word, last);
            last = word;
            int w = intel >= kExactIntel
                        ? std::snprintf(out + pos, cap - size_t(pos), "%s%d %s", prefix, n, unitShortName(pl.unitType))
                        : std::snprintf(out + pos, cap - size_t(pos), "%s%s%s%s", prefix, same ? "" : word, same ? "" : " ", unitShortName(pl.unitType));
            if (w > 0 && size_t(pos + w) < cap) pos += w;
            ++shown;
        }
        if (compact && hasAd && shown == maxPools && size_t(pos + 5) < cap) {
            // Ensure air-defense presence is never hidden when a 4th pool is AD.
            bool adShown = false;
            for (int i = 0; i < std::min<int>(f.poolCount, maxPools); ++i)
                if (f.pools[i].count > 0 && unitTacticalClass(f.pools[i].unitType) == 3) adShown = true;
            if (!adShown) std::snprintf(out + pos, cap - size_t(pos), "+AD");
        }
        out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
        return;
    }

    int cls[4]{};
    for (int i = 0; i < f.poolCount && i < kMaxFormationTypes; ++i) {
        const auto& pl = f.pools[i];
        if (pl.unitType == kUnitUnused || pl.count == 0) continue;
        cls[unitTacticalClass(pl.unitType)] += pl.count;
    }
    if (intel >= 50) {
        // Medium intel: class-level makeup (e.g. "many MBT, several IFV, AD")
        static const char* const kCls[4] = {"MBT", "IFV", "Recon", "AD"};
        int pos = 0, shown = 0;
        const char* last = "";
        for (int c = 0; c < 4; ++c) {
            if (cls[c] <= 0) continue;
            int n = fuzzy(cls[c], c + 11);
            const char* prefix = shown == 0 ? "" : ", ";
            const char* word = countWord(n);
            const bool same = !std::strcmp(word, last);
            last = word;
            int w = (c == 3 && compact)
                        ? std::snprintf(out + pos, cap - size_t(pos), "%sAD", shown == 0 ? "" : ", ")
                        : std::snprintf(out + pos, cap - size_t(pos), "%s%s%s%s", prefix, same ? "" : word, same ? "" : " ", kCls[c]);
            if (w > 0 && size_t(pos + w) < cap) pos += w;
            ++shown;
        }
        out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
        return;
    }

    // Low intel: only what kind of force it is
    const char* kind = (cls[0] >= 12) ? "Heavy Armor"
                     : (cls[0] >= 6)  ? "Armor Group"
                     : (cls[2] >= cls[1] && cls[2] > 0) ? "Recon Screen"
                     : "Mech Force";
    std::snprintf(out, cap, "%s", kind);
}

inline Formation makeFormation(const char* name, Side side, uint8_t front, Posture posture,
                               uint8_t quality, FormationRole role,
                               uint8_t readiness = 100, uint8_t supply = 100) {
    Formation f{};
    std::snprintf(f.name, sizeof f.name, "%s", name);
    f.valid     = 1;
    f.side      = static_cast<uint8_t>(side);
    f.front     = front;
    f.posture   = static_cast<uint8_t>(posture);
    f.quality   = quality;
    f.readiness = readiness;
    f.supply    = supply;
    f.role      = static_cast<uint8_t>(role);
    return f;
}

// Seeds the starting Order of Battle. Poland (theaterId == 1) gets named historical
// and coalition formations; other theaters receive a generic fallback OOB.
// Difficulty tunes initial RED readiness/supply (never armor or weapon values).
inline void seedOrderOfBattle(Formation out[kMaxFormations], int theaterId, int difficulty) {
    for (int i = 0; i < kMaxFormations; ++i) out[i] = Formation{};
    const uint8_t redReady  = (difficulty == 0) ? 95 : (difficulty == 1 ? 88 : 80);
    const uint8_t redSupply = (difficulty == 0) ? 95 : (difficulty == 1 ? 85 : 75);

    if (theaterId == 1) {
        // BLUE — Poland
        auto& b0 = out[0] = makeFormation("1st Cav Armor Bn", Side::Blue, 0, Posture::Defend, 2, FormationRole::Armor);
        b0.setPool(0, 0, 14); b0.setPool(1, 1, 6);  b0.setPool(2, 2, 3);  b0.setPool(3, 8, 2);

        auto& b1 = out[1] = makeFormation("2nd Mech Inf Bn", Side::Blue, 1, Posture::Defend, 1, FormationRole::Mech);
        b1.setPool(0, 1, 14); b1.setPool(1, 0, 4);  b1.setPool(2, 16, 4); b1.setPool(3, 3, 2);

        auto& b2 = out[2] = makeFormation("3rd Armd Cav Sqn", Side::Blue, 2, Posture::Defend, 2, FormationRole::Recon);
        b2.setPool(0, 2, 9);  b2.setPool(1, 0, 6);  b2.setPool(2, 15, 6); b2.setPool(3, 8, 2);

        auto& b3 = out[3] = makeFormation("PzBtl 104 (DE)", Side::Blue, 3, Posture::Defend, 2, FormationRole::Coalition);
        b3.setPool(0, 53, 12); b3.setPool(1, 54, 8); b3.setPool(2, 3, 2);

        auto& b4 = out[4] = makeFormation("1st Rgt (UK)", Side::Blue, kFrontReserve, Posture::Reserve, 2, FormationRole::Coalition, 90, 90);
        b4.setPool(0, 51, 10); b4.setPool(1, 52, 8); b4.setPool(2, 8, 2);

        auto& b5 = out[5] = makeFormation("IV Corps Reserve", Side::Blue, kFrontReserve, Posture::Reserve, 1, FormationRole::Reserve, 85, 95);
        b5.setPool(0, 0, 8); b5.setPool(1, 1, 8); b5.setPool(2, 16, 4); b5.setPool(3, 3, 4);

        // RED — Poland
        auto& r0 = out[6] = makeFormation("11th Gds Tank Rgt", Side::Red, 0, Posture::Attack, 2, FormationRole::Armor, redReady, redSupply);
        r0.setPool(0, 27, 9); r0.setPool(1, 28, 6); r0.setPool(2, 31, 6); r0.setPool(3, 40, 2);

        auto& r1 = out[7] = makeFormation("24th Motor Rifle", Side::Red, 1, Posture::Defend, 1, FormationRole::Mech, redReady, redSupply);
        r1.setPool(0, 29, 12); r1.setPool(1, 32, 12); r1.setPool(2, 39, 4); r1.setPool(3, 41, 2);

        auto& r2 = out[8] = makeFormation("42nd Tank Rgt", Side::Red, 2, Posture::Attack, 1, FormationRole::Armor, redReady, redSupply);
        r2.setPool(0, 28, 9); r2.setPool(1, 29, 8); r2.setPool(2, 32, 6); r2.setPool(3, 40, 2);

        auto& r3 = out[9] = makeFormation("7th Recon Bn", Side::Red, 3, Posture::Defend, 2, FormationRole::Recon, redReady, redSupply);
        r3.setPool(0, 39, 8); r3.setPool(1, 32, 6); r3.setPool(2, 30, 4); r3.setPool(3, 41, 2);

        auto& r4 = out[10] = makeFormation("19th Shock Tank", Side::Red, kFrontReserve, Posture::Reserve, 3, FormationRole::Reserve, redReady, redSupply);
        r4.setPool(0, 27, 6); r4.setPool(1, 28, 9); r4.setPool(2, 31, 6); r4.setPool(3, 50, 2);

        auto& r5 = out[11] = makeFormation("33rd Res Mot Rifle", Side::Red, kFrontReserve, Posture::Reserve, 0, FormationRole::Reserve, uint8_t(redReady > 10 ? redReady - 10 : redReady), redSupply);
        r5.setPool(0, 30, 12); r5.setPool(1, 33, 12); r5.setPool(2, 39, 4); r5.setPool(3, 41, 2);
        return;
    }

    if (theaterId == 4) {
        // BLUE — Coalition VII Corps & UK (Operation Desert Storm)
        auto& b0 = out[0] = makeFormation("1st Armd Div US", Side::Blue, 0, Posture::Defend, 2, FormationRole::Armor);
        b0.setPool(0, 0, 14); b0.setPool(1, 1, 6);  b0.setPool(2, 2, 3);  b0.setPool(3, 8, 2);

        auto& b1 = out[1] = makeFormation("2nd ACR", Side::Blue, 1, Posture::Defend, 2, FormationRole::Recon);
        b1.setPool(0, 2, 10); b1.setPool(1, 0, 6);  b1.setPool(2, 15, 6); b1.setPool(3, 8, 2);

        auto& b2 = out[2] = makeFormation("3rd Armd Div US", Side::Blue, 2, Posture::Defend, 2, FormationRole::Armor);
        b2.setPool(0, 0, 12); b2.setPool(1, 1, 8);  b2.setPool(2, 16, 4); b2.setPool(3, 3, 2);

        auto& b3 = out[3] = makeFormation("1st Armd Div UK", Side::Blue, 3, Posture::Defend, 2, FormationRole::Coalition);
        b3.setPool(0, 51, 12); b3.setPool(1, 52, 8); b3.setPool(2, 8, 2);

        auto& b4 = out[4] = makeFormation("24th Mech Inf", Side::Blue, kFrontReserve, Posture::Reserve, 2, FormationRole::Mech, 90, 95);
        b4.setPool(0, 1, 12); b4.setPool(1, 0, 6);  b4.setPool(2, 16, 4); b4.setPool(3, 3, 2);

        auto& b5 = out[5] = makeFormation("1st Cav Div", Side::Blue, kFrontReserve, Posture::Reserve, 1, FormationRole::Reserve, 88, 95);
        b5.setPool(0, 0, 10); b5.setPool(1, 1, 8);  b5.setPool(2, 2, 4);  b5.setPool(3, 3, 2);

        // RED — Iraqi Army & Republican Guard
        auto& r0 = out[6] = makeFormation("Hammurabi RG", Side::Red, 0, Posture::Attack, 2, FormationRole::Armor, redReady, redSupply);
        r0.setPool(0, 28, 10); r0.setPool(1, 29, 8); r0.setPool(2, 32, 6); r0.setPool(3, 40, 2);

        auto& r1 = out[7] = makeFormation("Tawakalna RG", Side::Red, 1, Posture::Defend, 2, FormationRole::Mech, redReady, redSupply);
        r1.setPool(0, 29, 12); r1.setPool(1, 32, 10); r1.setPool(2, 39, 4); r1.setPool(3, 41, 2);

        auto& r2 = out[8] = makeFormation("Medina RG Div", Side::Red, 2, Posture::Attack, 2, FormationRole::Armor, redReady, redSupply);
        r2.setPool(0, 28, 9); r2.setPool(1, 29, 9); r2.setPool(2, 32, 6); r2.setPool(3, 40, 2);

        auto& r3 = out[9] = makeFormation("3rd Armd Iraq", Side::Red, 3, Posture::Defend, 1, FormationRole::Armor, redReady, redSupply);
        r3.setPool(0, 30, 10); r3.setPool(1, 33, 10); r3.setPool(2, 39, 4); r3.setPool(3, 41, 2);

        auto& r4 = out[10] = makeFormation("Nebuchadnezzar", Side::Red, kFrontReserve, Posture::Reserve, 2, FormationRole::Reserve, redReady, redSupply);
        r4.setPool(0, 29, 10); r4.setPool(1, 32, 8); r4.setPool(2, 39, 4); r4.setPool(3, 50, 2);

        auto& r5 = out[11] = makeFormation("12th Armd Iraq", Side::Red, kFrontReserve, Posture::Reserve, 0, FormationRole::Reserve, uint8_t(redReady > 10 ? redReady - 10 : redReady), redSupply);
        r5.setPool(0, 30, 12); r5.setPool(1, 33, 12); r5.setPool(2, 39, 4); r5.setPool(3, 41, 2);
        return;
    }

    // Generic fallback OOB for non-Poland theaters.
    const char* blueNames[6] = {"1st Armor Bn", "2nd Mech Bn", "3rd Cav Sqn", "4th Armor Bn", "1st Coal. Rgt", "Corps Reserve"};
    const char* redNames[6]  = {"1st Tank Rgt", "2nd Mot Rifle", "3rd Tank Rgt", "4th Recon Bn", "Shock Reserve", "2nd Ech. Rgt"};
    for (int i = 0; i < 6; ++i) {
        uint8_t front = (i < 4) ? uint8_t(i) : kFrontReserve;
        Posture post  = (i < 4) ? Posture::Defend : Posture::Reserve;
        auto& b = out[i] = makeFormation(blueNames[i], Side::Blue, front, post, 1, i < 4 ? FormationRole::Armor : FormationRole::Reserve);
        b.setPool(0, 0, 12); b.setPool(1, 1, 8); b.setPool(2, 16, 4);
        auto& r = out[6 + i] = makeFormation(redNames[i], Side::Red, front, post, 1, i < 4 ? FormationRole::Armor : FormationRole::Reserve, redReady, redSupply);
        r.setPool(0, 29, 12); r.setPool(1, 32, 8); r.setPool(2, 39, 4);
    }
}

// Only remove vehicles of the attributed type. A support vehicle is never
// interchangeable with a tank held in reserve.
inline FormationLossSummary applyLosses(Formation& f, const BattleLoss& losses, bool won, int battleNumber) {
    FormationLossSummary res{};
    if (!f.valid) return res;
    int beforeAlive = f.totalAlive();
    int beforeMax   = std::max(1, f.totalMax());
    for (int u = 0; u < BattleLoss::kUnits; ++u) {
        if (!losses.counts[u]) continue;
        int i = f.findPool(uint8_t(u));
        if (i < 0) continue;
        int take = std::min(int(f.pools[i].count), int(losses.counts[u]));
        f.pools[i].count -= uint8_t(take);
        res.removed += take;
    }

    f.lostTotal  = uint16_t(std::min(65535, int(f.lostTotal) + res.removed));
    f.battles    = uint8_t(std::min(255, int(f.battles) + 1));
    if (won) f.victories = uint8_t(std::min(255, int(f.victories) + 1));
    f.lastBattle = uint16_t(std::clamp(battleNumber, 0, 65535));

    // Operational wear: fighting burns supply and drops readiness proportional to losses.
    int lossPct = (res.removed * 100) / std::max(1, beforeAlive);
    int rDrop = 4 + (res.removed * 100) / beforeMax + (won ? 0 : 8);
    int sDrop = 6 + (res.removed * 40) / beforeMax + (lossPct > 25 ? 6 : 0);
    f.readiness = uint8_t(std::max(0, int(f.readiness) - rDrop));
    f.supply    = uint8_t(std::max(0, int(f.supply) - sDrop));

    int str = f.strengthPct();
    if (f.totalAlive() == 0) {
        f.posture = static_cast<uint8_t>(Posture::Depleted);
        res.depleted = true;
    } else if (str < 35 || f.readiness < 25) {
        if (static_cast<Posture>(f.posture) != Posture::Withdrawn) res.withdrew = true;
        f.posture = static_cast<uint8_t>(Posture::Withdrawn);
    } else if (static_cast<Posture>(f.posture) == Posture::Attack && str < 55) {
        f.posture = static_cast<uint8_t>(Posture::Defend);
        res.lostAttck = true;
    }
    return res;
}

inline bool hasNativePlatoon(const Formation& f);

// Advances all formations by one 6-hour strategic tick: resupply, recovery,
// replacements (with older hulls for damaged RED formations), returning survivors,
// and merging shattered same-side units.
inline FormationTickSummary tickFormations(Formation oob[kMaxFormations],
                                           int fuelDegradedTurns = 0,
                                           int artyDisruptedTurns = 0,
                                           bool blueFuelShort = false) {
    FormationTickSummary sum{};
    for (int i = 0; i < kMaxFormations; ++i) {
        Formation& f = oob[i];
        if (!f.valid) continue;
        Posture post = static_cast<Posture>(f.posture);
        if (post == Posture::Depleted || f.totalAlive() == 0) continue;

        const bool dry = f.side == uint8_t(Side::Red) ? fuelDegradedTurns > 0 : blueFuelShort;
        int sGain = dry ? 5 : 10;
        if (f.side == static_cast<uint8_t>(Side::Red) && artyDisruptedTurns > 0) sGain = std::max(3, sGain - 2);
        int rGain = (post == Posture::Withdrawn || post == Posture::Reserve) ? 8
                  : (post == Posture::Defend) ? 4 : 2;
        f.supply    = uint8_t(std::min(100, int(f.supply) + sGain));
        f.readiness = uint8_t(std::min(100, int(f.readiness) + rGain));

        // Fragments can still exceed the withdrawal threshold with no complete
        // native platoon. Let them refit at the regular rate and supply cost.
        bool needsPlatoon = f.side == uint8_t(Side::Red) && !hasNativePlatoon(f);
        if ((post == Posture::Withdrawn || post == Posture::Reserve || needsPlatoon) &&
            f.supply >= 55 && f.strengthPct() < 90) {
            int worst = -1, worstDeficit = 0;
            for (int p = 0; p < f.poolCount; ++p) {
                int def = int(f.pools[p].maxCount) - int(f.pools[p].count);
                if (def > worstDeficit) { worstDeficit = def; worst = p; }
            }
            if (worst >= 0) {
                uint8_t u = f.pools[worst].unitType;
                if (f.side == static_cast<uint8_t>(Side::Red) && f.strengthPct() < 55) {
                    uint8_t older = downgradeUnit(u);
                    int idx = f.findPool(older);
                    // A full downgrade pool cannot absorb another replacement.
                    if (older != u && (idx >= 0 ? f.pools[idx].count < f.pools[idx].maxCount
                                                : f.poolCount < kMaxFormationTypes)) {
                        f.addVehicle(older, 1);
                    } else {
                        f.pools[worst].count = uint8_t(f.pools[worst].count + 1);
                    }
                } else {
                    f.pools[worst].count = uint8_t(f.pools[worst].count + 1);
                }
                f.supply = uint8_t(std::max(0, int(f.supply) - 5));
                ++sum.reinforced;
            }
        }

        // Survivors that recovered return to the line.
        if (post == Posture::Withdrawn && f.strengthPct() >= 50 && f.readiness >= 50 && f.supply >= 45) {
            f.posture = static_cast<uint8_t>(Posture::Defend);
            ++sum.returned;
        }
    }

    // Merge shattered same-side formations (<=25% strength, Withdrawn) into one survivor unit.
    for (uint8_t side = 0; side <= 1; ++side) {
        int a = -1, b = -1;
        for (int i = 0; i < kMaxFormations; ++i) {
            const auto& f = oob[i];
            if (!f.valid || f.side != side) continue;
            if (static_cast<Posture>(f.posture) != Posture::Withdrawn) continue;
            if (f.totalAlive() == 0 || f.strengthPct() > 25) continue;
            if (a < 0) a = i;
            else if (b < 0) { b = i; break; }
        }
        if (a >= 0 && b >= 0) {
            if (oob[b].totalAlive() > oob[a].totalAlive()) std::swap(a, b);
            Formation& dst = oob[a];
            Formation& src = oob[b];
            for (int p = 0; p < src.poolCount; ++p) {
                if (!src.pools[p].count) continue;
                int before = dst.totalAlive();
                dst.addVehicle(src.pools[p].unitType, src.pools[p].count);
                src.pools[p].count -= uint8_t(dst.totalAlive() - before);
            }
            dst.mergedCount = uint8_t(std::min(255, int(dst.mergedCount) + 1));
            dst.readiness   = uint8_t(std::max(int(dst.readiness), int(src.readiness)));
            if (dst.strengthPct() >= 50 && dst.readiness >= 50)
                dst.posture = static_cast<uint8_t>(Posture::Defend);
            if (src.totalAlive() == 0) src.posture = static_cast<uint8_t>(Posture::Depleted);
            ++sum.merged;
        }
    }
    return sum;
}

// Selects the formation defending or attacking on `front` (falling back to reserves,
// then any remaining combat-capable formation on that side).
inline int pickEngagedFormation(const Formation oob[kMaxFormations], Side side, int front) {
    uint8_t s = static_cast<uint8_t>(side);
    for (int i = 0; i < kMaxFormations; ++i)
        if (oob[i].side == s && oob[i].front == front && oob[i].combatCapable()) return i;
    for (int i = 0; i < kMaxFormations; ++i)
        if (oob[i].side == s && oob[i].front == kFrontReserve && oob[i].combatCapable()) return i;
    for (int i = 0; i < kMaxFormations; ++i)
        if (oob[i].side == s && oob[i].combatCapable()) return i;
    return -1;
}

// Exact native platoon table IDs (0x4847E0) verified against M1TP2_bin.exe.
struct PlatoonMapping {
    uint8_t unitType;
    int16_t pid;
    uint8_t size;
};

inline constexpr PlatoonMapping kPlatoonMap[] = {
    // RED
    {27, 35, 3}, // T-90E
    {28, 37, 3}, // T-80U
    {29, 39, 4}, // T-72B1
    {30, 41, 4}, // T-72M1
    {31, 43, 3}, // BMP-3
    {32, 45, 3}, // BMP-2
    {33, 47, 3}, // BMP-1
    {39, 60, 4}, // BRDM-2 (3x BRDM-2 + 1x BRDM-3)
    {40, 55, 2}, // 2S6 ADV
    {41, 56, 4}, // ZSU-23-4 / SA-13 mix
    {50, 72, 2}, // SA-15
    // BLUE
    {0,  1,  4}, // M1A2 (4x)
    {0,  79, 2}, // M1A2 (2x)
    {0,  104,1}, // M1A2 (1x)
    {53, 33, 4}, // Leopard 2A5 (4x)
    {53, 81, 2}, // Leopard 2A5 (2x)
    {51, 31, 4}, // Challenger II (4x)
    {51, 80, 2}, // Challenger II (2x)
    {1,  2,  4}, // M2A3 Bradley
    {2,  9,  3}, // M3A3 CFV
    {52, 32, 4}, // Warrior II
    {54, 34, 4}, // Marder II
    {15, 3,  4}, // M-113A3
    {16, 5,  2}, // M-901 ITOW
    {8,  6,  2}, // Avenger AA
    {3,  7,  2}, // M5 ADV
};

// Maps a formation's remaining vehicle inventory onto native platoon IDs without
// exceeding `maxPlatoons` or drawing more vehicles than the formation actually owns.
inline int planPlatoons(const Formation& f, int maxPlatoons, int* outPids, int* outCounts) {
    if (!f.valid || maxPlatoons <= 0 || !outPids || !outCounts) return 0;
    int emitted = 0;
    for (int p = 0; p < f.poolCount && emitted < maxPlatoons; ++p) {
        uint8_t u = f.pools[p].unitType;
        int left = f.pools[p].count;
        while (left > 0 && emitted < maxPlatoons) {
            int bestPid = -1, bestSize = 0;
            for (const auto& m : kPlatoonMap) {
                if (m.unitType != u) continue;
                if (m.size <= left && m.size > bestSize) {
                    bestPid = m.pid;
                    bestSize = m.size;
                }
            }
            if (bestPid < 0) break; // fewer vehicles left than smallest native platoon for this type
            outPids[emitted]   = bestPid;
            outCounts[emitted] = bestSize;
            left -= bestSize;
            ++emitted;
        }
    }
    return emitted;
}

inline bool hasNativePlatoon(const Formation& f) {
    int pid, count;
    return planPlatoons(f, 1, &pid, &count) != 0;
}

// The player brings their own platoon. RED needs a real platoon or the
// director would silently fall back to stock forces.
inline bool canSupplyMission(const Formation& f, Side side) {
    return f.valid && f.side == uint8_t(side) && f.posture != uint8_t(Posture::Depleted) &&
           f.totalAlive() > 0 && (side == Side::Blue || hasNativePlatoon(f));
}

// Player operations alone may engage a rearguard when every regular unit is
// unavailable. Keep the same unit through deployment and loss accounting.
inline int pickMissionFormation(const Formation oob[kMaxFormations], Side side, int front,
                                int assigned = -1) {
    if (assigned >= 0 && assigned < kMaxFormations && canSupplyMission(oob[assigned], side))
        return assigned;
    int best = -1, bestRank = 6;
    for (int i = 0; i < kMaxFormations; ++i) {
        const auto& f = oob[i];
        if (!canSupplyMission(f, side)) continue;
        int rank = (f.combatCapable() ? 0 : 3) +
                   (f.front == front ? 0 : f.front == kFrontReserve ? 1 : 2);
        if (rank < bestRank) { best = i; bestRank = rank; }
    }
    return best;
}

} // namespace m1::dynamic
