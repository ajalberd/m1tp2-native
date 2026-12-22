#pragma once
// Fuel of both sides, and the record behind the Intel page. Headless, like the rest of the
// strategic layer. Stocks are kept in tenths of a percent.
#include "formations.h"
#include "sectors.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace m1::dynamic {

namespace fuel {
inline constexpr int kFull = 1000, kShort = 300;     // below 30% an army runs short
inline constexpr int kStart[2] = {750, 750};
inline constexpr int kHome = 16, kSites = 68;        // income per update: from home, and from the sites held at the start
inline constexpr int kIdle = 30, kRunning = 50;      // use per update: fixed, and by a full-strength army
inline constexpr int kBattle = 20;                   // each side, for a battle the player fights
inline constexpr int kRaid = 250, kPartRaid = 100, kSite = 150; // burned by a fuel raid, or a fuel site taken on the way

// Weight of a sector as a source of fuel. The three refineries stand on the Iraq map at these sectors.
inline bool refinery(int theaterId, int sector) {
    return theaterId == 4 && (sector == 4 || sector == 5 || sector == 14);
}
// Elsewhere fuel comes in by rail to the rear sectors of each side.
enum class Source { None, Depot, Railhead, Refinery };
inline Source source(const Sector& s, int theaterId, int index) {
    if (!s.valid) return Source::None;
    if (refinery(theaterId, index)) return Source::Refinery;
    if (s.kind == uint8_t(SectorKind::Depot)) return Source::Depot;
    return theaterId != 4 && (s.depth == 0 || s.depth == kSectorsPerFront - 1) ? Source::Railhead : Source::None;
}
inline int output(const Sector& s, int theaterId, int index) {
    const Source from = source(s, theaterId, index);
    return from == Source::None ? 0 : from == Source::Refinery ? 2 : 1;
}
// Contested sites deliver to nobody.
inline int held(const Sector sectors[kMaxSectors], int theaterId, Side side) {
    int sum = 0;
    for (int i = 0; i < kMaxSectors; ++i)
        if (sectors[i].owner == uint8_t(side == Side::Blue ? SectorOwner::Blue : SectorOwner::Red))
            sum += output(sectors[i], theaterId, i);
    return sum;
}
struct Flow { int in = 0, out = 0; int net() const { return in - out; } };
inline Flow flow(const Sector sectors[kMaxSectors], const Formation oob[kMaxFormations], int theaterId, Side side) {
    Sector start[kMaxSectors]{};
    seedSectors(start, theaterId);
    const int ref = std::max(1, held(start, theaterId, side));
    int alive = 0, full = 0;
    for (int i = 0; i < kMaxFormations; ++i)
        if (oob[i].valid && oob[i].side == uint8_t(side)) { alive += oob[i].totalAlive(); full += oob[i].totalMax(); }
    return {kHome + kSites * held(sectors, theaterId, side) / ref, kIdle + kRunning * alive / std::max(1, full)};
}
} // namespace fuel

// One point on the graphs.
struct WarSample {
    uint16_t tick = 0;
    uint16_t vehicles[2]{};
    uint8_t  fuel[2]{}, supply[2]{}, sectors[2]{}; // percent, percent, count
    uint8_t  intel = 0, pad = 0;
};
static_assert(sizeof(WarSample) == 14);

struct WarLedger {
    static constexpr int kSamples = 64;
    uint8_t  ready = 0;   // zero in saves from before fuel was a stock
    uint8_t  count = 0;
    uint16_t stride = 1;  // updates between samples, doubled whenever the record fills up
    uint16_t fuel[2]{};
    WarSample samples[kSamples]{};

    bool valid() const {
        if (ready > 1 || count > kSamples || (ready && !stride) || fuel[0] > fuel::kFull || fuel[1] > fuel::kFull) return false;
        for (int i = 0; i < count; ++i) {
            const auto& s = samples[i];
            for (int k = 0; k < 2; ++k) if (s.fuel[k] > 100 || s.supply[k] > 100 || s.sectors[k] > kMaxSectors) return false;
            if (s.intel > 100 || (i && s.tick <= samples[i - 1].tick)) return false;
        }
        return true;
    }
    bool isShort(Side side) const { return ready && fuel[int(side)] < fuel::kShort; }
    int percent(Side side) const { return (fuel[int(side)] + 5) / 10; }
    // Returns what was really there to lose.
    int burn(Side side, int amount) {
        if (!ready) return 0;
        auto& f = fuel[int(side)];
        amount = std::clamp(amount, 0, int(f));
        f = uint16_t(f - amount);
        return amount;
    }
    WarSample measure(const Sector sectors[kMaxSectors], const Formation oob[kMaxFormations], int intel, int tick) const {
        WarSample s{};
        s.tick = uint16_t(std::clamp(tick, 0, 65535));
        s.intel = uint8_t(std::clamp(intel, 0, 100));
        int red = 0, blue = 0, contested = 0, units[2]{}, supply[2]{};
        countSectorControl(sectors, blue, red, contested);
        s.sectors[0] = uint8_t(blue);
        s.sectors[1] = uint8_t(red);
        for (int i = 0; i < kMaxFormations; ++i) {
            const auto& f = oob[i];
            if (!f.valid || f.side > 1 || !f.totalAlive()) continue;
            s.vehicles[f.side] = uint16_t(s.vehicles[f.side] + f.totalAlive());
            supply[f.side] += f.supply;
            ++units[f.side];
        }
        for (int k = 0; k < 2; ++k) {
            s.fuel[k] = uint8_t(percent(static_cast<Side>(k)));
            s.supply[k] = uint8_t(units[k] ? supply[k] / units[k] : 0);
        }
        return s;
    }
    void record(const WarSample& s) {
        if (count && s.tick < samples[count - 1].tick + stride) return;
        if (count == kSamples) {
            for (int i = 0; i < kSamples / 2; ++i) samples[i] = samples[i * 2];
            count = kSamples / 2;
            stride = uint16_t(std::min(1024, stride * 2));
        }
        samples[count++] = s;
    }
};
static_assert(sizeof(WarLedger) == 904);

// What NATO intelligence makes of an enemy figure. The truth always lies between lo and hi, and
// the middle is off by a slowly drifting error, so it can't be read as the truth.
struct Estimate { float lo = 0, mid = 0, hi = 0; };
inline Estimate estimate(float truth, float limit, int intel, uint32_t key, int tick) {
    const float doubt = float(100 - std::clamp(intel, 0, 100)) / 100 * .45f * limit;
    auto noise = [&](int step) {
        uint32_t x = key ^ (uint32_t(step) * 0x9e3779b9u);
        x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
        return float(x % 1401u) / 1000 - .7f;
    };
    const float at = float(tick) / 10, t = at - std::floor(at);
    const float mid = truth + doubt * (noise(int(at)) * (1 - t) + noise(int(at) + 1) * t);
    return {std::clamp(mid - doubt, 0.f, limit), std::clamp(mid, 0.f, limit), std::clamp(mid + doubt, 0.f, limit)};
}

} // namespace m1::dynamic
