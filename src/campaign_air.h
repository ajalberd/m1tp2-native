#pragma once
#include <algorithm>
#include <cstdint>

namespace m1 {

// The native platoon table has two Su-25 entries. PID 64 is a Mi-8 transport.
struct EnemyFlight {
    int pid = 0;
    bool intercepted = false;
    bool jets() const { return pid == 65 || pid == 96; }
    int size() const { return pid == 61 ? 3 : pid ? 2 : 0; }
    const char* name() const {
        switch (pid) {
            case 61: return "3 Mi-24F";
            case 62: return "2 Mi-28";
            case 63: return "2 Ka-36";
            case 65: case 96: return "2 Su-25";
            default: return intercepted ? "Intercepted" : "none";
        }
    }
};

struct AirLosses {
    int helicopters = 0, jets = 0;
    uint32_t seen[3]{};
    int confirmed(EnemyFlight flight) const {
        return std::min(flight.size(), flight.jets() ? jets : helicopters);
    }
    void record(int type, int unit, uint32_t flags, uint32_t id) {
        if ((flags & 0xc000u) != 0x4000u || (flags & 0xffu)) return;
        int count = helicopters + jets;
        if (count >= 3) return;
        for (int i = 0; i < count; ++i) if (seen[i] == id) return;
        if (type == 9 && unit >= 66 && unit <= 68) ++helicopters;
        else if (type == 14 && unit == 70) ++jets;
        else return;
        seen[count] = id;
    }
};

// Persistent local allocation, not the entire opposing air force.
struct AirWing {
    static constexpr int maxHelos = 6, maxJets = 4;
    uint8_t helicopters = maxHelos, jets = maxJets;
    uint8_t refit = 0, spare = 0;

    void finish(EnemyFlight flight, AirLosses losses, bool shortFuel) {
        if (!shortFuel && ++refit >= 3) {
            refit = 0;
            if (helicopters < maxHelos) ++helicopters;
            if (jets < maxJets) ++jets;
        }
        if (flight.jets()) jets -= std::min(losses.confirmed(flight), int(jets));
        else helicopters -= std::min(losses.confirmed(flight), int(helicopters));
    }
};

enum class FlightWeather { Normal, Overcast, Storm };

struct AirSituation {
    AirWing wing{};
    uint32_t seed = 0;
    bool fuelShort = false;
    bool runwayShort = false;
    bool natoPatrols = false;
    FlightWeather weather = FlightWeather::Normal;
    int stockPid = 0;

    // Separate deterministic draws. Restricting jets cannot suppress a helicopter
    // assignment and reviewing another operation cannot advance the campaign RNG.
    unsigned roll(int sector, unsigned stream) const {
        uint32_t x = seed ^ (uint32_t(sector + 1) * 0x9e3779b9u) ^ (stream * 0x85ebca6bu);
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        return (x ^ (x >> 16)) % 100;
    }

    // An attack on the player's line is when the enemy most wants its aircraft up. At full strength
    // most holds on Medium and nearly all on Hard bring a flight.
    EnemyFlight plan(int difficulty, int sector, bool holding = false) const {
        if (difficulty == 0 || weather == FlightWeather::Storm) return {};
        const bool hard = difficulty == 2;
        // One flight at most. Attack helicopters operate from forward sites.
        int rotary = (holding ? (hard ? 70 : 60) : hard ? 40 : 22) * wing.helicopters / AirWing::maxHelos;
        int fixed = (holding ? (hard ? 30 : 25) : hard ? 32 : 15) * wing.jets / AirWing::maxJets;
        if (fuelShort) { rotary /= 2; fixed /= 2; }
        if (weather == FlightWeather::Overcast) { rotary = rotary * 2 / 3; fixed = 0; }
        if (runwayShort) fixed /= 3;
        const unsigned draw = roll(sector, 1);
        if (draw < unsigned(rotary) && wing.helicopters >= 2) {
            int pid = stockPid >= 61 && stockPid <= 63 ? stockPid : roll(sector, 2) < 50 ? 61 : 62;
            if (pid == 61 && wing.helicopters < 3) pid = 62;
            return {pid};
        }
        // Fixed-wing slots occupy the opposite end of the roll, so helicopter
        // losses cannot make jets more likely. Patrols may turn a flight back.
        if (draw >= unsigned(100 - fixed) && wing.jets >= 2) {
            if (roll(sector, 3) < (natoPatrols ? 40u : 10u)) return {0, true};
            return {stockPid == 65 ? 65 : 96};
        }
        return {};
    }

    // With NATO fighters on patrol the planned flight never reaches the battle.
    EnemyFlight plan(int difficulty, int sector, bool holding, bool cover) const {
        const auto flight = plan(difficulty, sector, holding);
        return cover && flight.pid ? EnemyFlight{0, true} : flight;
    }
};

} // namespace m1
