#pragma once
#include "proving_grounds.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace m1::coop {

// Fixed-width Win32 wire record. Never send game pointers, a save, or a file
// path. Clients generate the small non-spawning battle file locally.
struct Mission {
    uint32_t version = 1, content = 0;
    int32_t machine = 0;
    char world[16]{};
    int32_t x = 0, z = 0, hour = 0, weather = 0, visibility = 0;
    int32_t site = 0, siteX = 0, siteZ = 0;
    float facing = 0;
    int32_t defending = 0, blueX = 0, blueZ = 0;
    float dx = 0, dz = 0;
    char orders[4096]{};
    char range[256]{};   // a practice range instead of a campaign battle: range::Setup::encode()
    int32_t firstId = 0; // for a player who joins a battle under way: vehicle ids nobody has used yet

    bool valid() const {
        if (version != 1 || machine < 2 || machine > 4 || !world[0] || world[sizeof world - 1] ||
            !orders[0] || orders[sizeof orders - 1] || range[sizeof range - 1]) return false;
        bool known = false;
        for (auto name : {"poland","iraq","mold","egypt","lybia1","lybia2","ntc","vlad"})
            if (std::strcmp(world,name)==0) known = true;
        if (!known || x < 60 || x > 1860 || z < 60 || z > 1860 ||
            hour < 0 || hour > 23 || weather < 0 || weather > 11 || visibility < 0 || visibility > 16) return false;
        auto coord = [](int n) { return n >= 0 && n <= 1920 * 25600; };
        if ((site && (site < 6 || site > 10)) || !coord(siteX) || !coord(siteZ) ||
            !coord(blueX) || !coord(blueZ) || !(std::abs(facing) <= 3.15f) ||
            !(std::abs(dx) <= 1.01f) || !(std::abs(dz) <= 1.01f) || (defending != 0 && defending != 1) ||
            firstId < 0 || firstId > 0x800000) return false;
        for (auto p=orders; *p; ++p)
            if ((*p < ' ' && *p != '\n' && *p != '\r') || *p > '~') return false;
        return true;
    }

    std::string wingmanBattle() const {
        if (!valid()) return {};
        char out[192];
        std::snprintf(out,sizeof out,
            "BATTLEFIELD: %s %d %d 0 %d %d %d\r\nSIDE: 0\r\nMACHINE: %d\r\nSTART: 250 220\r\n",
            world,x,z,hour,weather,visibility,machine);
        return out;
    }
};
static_assert(sizeof(Mission)==4440);

// Freeze the Director's output through the stock type 5/6 exchange and its retries.
bool freeze(Mission& out);
// battle: the whole battle file on the host of a practice range. A wingman loads only the ground.
bool accept(const Mission& in, const std::string* battle = nullptr);
void install();
void tick();  // in the battle
void lobby(); // everywhere else
void hostLeft(); // wingman: the host has ended the battle
void openReport(); // the last battle's report, from the lobby
bool called();     // wingman: the next battle is about to start
bool remoteTank(int machine);
int playerTank(uint32_t dpid); // tank of a wingman in this battle, 0 if none
void recordTank(int machine, int status, const int32_t dead[4]);
bool hosting();
// The next battle is a practice range. It uses the lobby and the tanks, and leaves the campaign alone.
bool practiceNext();
void setPractice(bool on);
void endForAll(); // host: tell the wingmen that the battle is over
bool allowDamaged();
void setAllowDamaged(bool allow);
void publishAdvertNow();
bool assignSeatHost(uint32_t dpid, int tank); // host UI helper: tank 2..4 or 0=unseat
// Floating overhead name tags above player-occupied tanks (on by default).
void collectLabels(range::Project project);
void drawLabels(int height);
bool hasLabels();
} // namespace m1::coop
