#pragma once

#include "campaign_hud.h"
#include "campaign_air.h"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace m1 {

enum IadsStatus : int32_t {
    IADS_ACTIVE     = 0, // Hard ops: NATO air support denied
    IADS_DEGRADED   = 1, // Partial SEAD (>=60% HVT kills): Attack Helos ONLY on Hard ops (no A-10/AV-8B)
    IADS_SUPPRESSED = 2, // Full SEAD win: FULL AIR (A-10 CAS + Attack Helos) on Hard ops
};

struct ClearedLandmark {
    int16_t gx = 0;
    int16_t gz = 0;
    uint8_t type = 0;
    uint8_t turnsLeft = 0;
    uint16_t pad = 0;
};

struct TheaterSlot {
    int32_t valid = 0;
    int32_t theaterId = 0;
    int32_t difficulty = 1;
    int32_t lastWins = 0;
    int32_t lastLosses = 0;
    int32_t lastHours = 0;

    int32_t iadsStatus = IADS_ACTIVE;
    int32_t iadsTurns = 0;
    int32_t artyDisruptedTurns = 0;
    int32_t fuelDegradedTurns = 0;
    int32_t airbaseControlTurns = 0;
    int32_t reconIntelTurns = 0;

    int32_t clearedCount = 0;
    ClearedLandmark cleared[24]{};
    char lastAfterAction[160]{};
    int32_t lastDefenseBattle = 0;
    uint32_t campaignKey = 0;
    AirWing wing{};

    // Evaluated at briefing, consumed only by a completed operation. A failed
    // spoiling raid leaves the counterattack pending.
    const char* DefenseReason(const CampaignSnapshot& snap, bool native, bool breakthrough) const {
        if (native) return "Enemy offensive";
        if (!snap.valid) return nullptr;
        const int gap = snap.totalBattles - lastDefenseBattle;
        if (gap >= 4) return "Enemy reserves regrouped";
        if (gap < 2 || fuelDegradedTurns || artyDisruptedTurns) return nullptr;
        if (snap.flankEventActive && snap.flankEventIsPullback) return "Exposed flank";
        if (breakthrough) return "Enemy breakthrough";
        const auto& front = snap.fronts[std::clamp(snap.playerFront,0,3)];
        if (gap >= 3 && front.active && front.lastDelta < 0) return "Counterattack on recent gains";
        return nullptr;
    }

    void ResetForCampaign(int32_t tid, int32_t diff, int32_t wins, int32_t losses, int32_t hours) {
        *this = TheaterSlot{};
        valid = 1;
        theaterId = tid;
        difficulty = diff;
        lastWins = wins;
        lastLosses = losses;
        lastHours = hours;
        iadsStatus = IADS_ACTIVE;
        std::snprintf(lastAfterAction, sizeof lastAfterAction,
                      "SAMs active. Raid them for air support.");
    }

    // A new war under the same commander, whose battles and hours go on counting.
    void Restart(const CampaignSnapshot& snap) {
        ResetForCampaign(theaterId, difficulty, snap.wins, snap.losses, snap.elapsedHours);
        campaignKey = snap.repairKey;
        lastDefenseBattle = snap.totalBattles;
    }

    int32_t ShapingDuration() const {
        // 2 battles base, +1 battle bonus while holding a captured Forward Airbase
        return (airbaseControlTurns > 0) ? 3 : 2;
    }

    bool IsSiteCleared(int gx, int gz, int type) const {
        int n = std::clamp(clearedCount, 0, 24);
        for (int i = 0; i < n; ++i) {
            if (cleared[i].turnsLeft == 0) continue;
            if (type > 0 && cleared[i].type != static_cast<uint8_t>(type)) continue;
            int dx = static_cast<int>(cleared[i].gx) - gx;
            int dz = static_cast<int>(cleared[i].gz) - gz;
            if (dx * dx + dz * dz <= 16 * 16) return true; // within 1.6 km
        }
        return false;
    }

    void MarkSiteCleared(int gx, int gz, int type, int turns) {
        if (gx <= 0 || gz <= 0 || type <= 0 || turns <= 0) return;
        int n = std::clamp(clearedCount, 0, 24);
        for (int i = 0; i < n; ++i) {
            int dx = static_cast<int>(cleared[i].gx) - gx;
            int dz = static_cast<int>(cleared[i].gz) - gz;
            if (dx * dx + dz * dz <= 16 * 16 && cleared[i].type == static_cast<uint8_t>(type)) {
                cleared[i].turnsLeft = static_cast<uint8_t>(std::clamp(turns, 1, 12));
                return;
            }
        }
        if (n < 24) {
            cleared[n] = {static_cast<int16_t>(gx), static_cast<int16_t>(gz),
                          static_cast<uint8_t>(type), static_cast<uint8_t>(std::clamp(turns, 1, 12)), 0};
            clearedCount = n + 1;
        } else {
            std::memmove(cleared, cleared + 1, 23 * sizeof(ClearedLandmark));
            cleared[23] = {static_cast<int16_t>(gx), static_cast<int16_t>(gz),
                           static_cast<uint8_t>(type), static_cast<uint8_t>(std::clamp(turns, 1, 12)), 0};
        }
    }

    void TickDecay() {
        if (iadsTurns > 0) {
            --iadsTurns;
            if (iadsTurns == 0) iadsStatus = IADS_ACTIVE;
        } else {
            iadsStatus = IADS_ACTIVE;
        }
        if (artyDisruptedTurns > 0)  --artyDisruptedTurns;
        if (fuelDegradedTurns > 0)   --fuelDegradedTurns;
        if (airbaseControlTurns > 0) --airbaseControlTurns;
        if (reconIntelTurns > 0)     --reconIntelTurns;

        int n = std::clamp(clearedCount, 0, 24);
        int dst = 0;
        for (int i = 0; i < n; ++i) {
            if (cleared[i].turnsLeft > 1) {
                cleared[i].turnsLeft--;
                cleared[dst++] = cleared[i];
            }
        }
        clearedCount = dst;
    }
};

struct TheaterStateStore {
    static constexpr uint32_t kMagic   = 0x32544D31u; // "1MT2"
    static constexpr uint32_t kVersion = 3u;
    static constexpr int      kMaxSlots = 8;

    uint32_t magic   = kMagic;
    uint32_t version = kVersion;
    TheaterSlot slots[kMaxSlots]{};

    static inline constexpr const char* kFileName = "m1tp2_theater_state.bin";

    bool Load(const char* path = kFileName) {
        FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        TheaterStateStore tmp{};
        // Older saves have no aviation inventory or profile key. Read their
        // original stride and initialize the appended fields from defaults.
        static_assert(offsetof(TheaterSlot,lastDefenseBattle)==404 && offsetof(TheaterStateStore,slots)==8);
        static_assert(offsetof(TheaterSlot,campaignKey)==408);
        bool ok = std::fread(&tmp,8,1,f)==1 && tmp.magic==kMagic && tmp.version>=1 && tmp.version<=kVersion;
        const size_t bytes = tmp.version==1 ? offsetof(TheaterSlot,lastDefenseBattle)
                           : tmp.version==2 ? offsetof(TheaterSlot,campaignKey) : sizeof(TheaterSlot);
        for (auto& slot : tmp.slots) {
            ok = ok && std::fread(&slot,bytes,1,f)==1 && slot.wing.helicopters <= AirWing::maxHelos &&
                 slot.wing.jets <= AirWing::maxJets && slot.wing.refit < 3;
        }
        ok = ok && std::fgetc(f)==EOF;
        std::fclose(f);
        if (!ok) return false;
        tmp.version=kVersion;
        *this = tmp;
        return true;
    }

    bool Save(const char* path = kFileName) const {
        char tmpPath[260];
        std::snprintf(tmpPath, sizeof tmpPath, "%s.tmp", path);
        FILE* f = std::fopen(tmpPath, "wb");
        if (!f) return false;
        bool ok = (std::fwrite(this, sizeof *this, 1, f) == 1);
        if (std::fclose(f) != 0 || !ok || !MoveFileExA(tmpPath, path, MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileA(tmpPath);
            return false;
        }
        return true;
    }

    TheaterSlot& SyncForCampaign(const CampaignSnapshot& snap) {
        int tid  = snap.valid ? snap.theaterId : 0;
        int diff = snap.valid ? std::clamp(snap.difficulty, 0, 2) : 1;
        int wins = snap.valid ? snap.wins : 0;
        int loss = snap.valid ? snap.losses : 0;
        int hrs  = snap.valid ? snap.elapsedHours : 0;

        int matchIdx = -1;
        int freeIdx = -1, legacyIdx = -1;
        for (int i = 0; i < kMaxSlots; ++i) {
            const auto& slot = slots[i];
            if (!slot.valid) {
                if (freeIdx < 0) freeIdx = i;
                continue;
            }
            if (slot.theaterId != tid || slot.difficulty != diff) continue;
            if (slot.campaignKey == snap.repairKey) { matchIdx = i; break; }
            if (!slot.campaignKey && slot.lastWins == wins && slot.lastLosses == loss && slot.lastHours == hrs)
                legacyIdx = i;
        }
        if (matchIdx < 0) matchIdx = legacyIdx;
        if (matchIdx < 0) {
            matchIdx = (freeIdx >= 0) ? freeIdx : 0;
            slots[matchIdx].ResetForCampaign(tid, diff, wins, loss, hrs);
            slots[matchIdx].campaignKey = snap.repairKey;
            return slots[matchIdx];
        }

        TheaterSlot& s = slots[matchIdx];
        // Detect brand new campaign or rewound save
        bool newCampaign = (wins == 0 && loss == 0 && hrs == 0 && (s.lastWins > 0 || s.lastLosses > 0 || s.lastHours > 0));
        bool rewound     = (wins < s.lastWins || loss < s.lastLosses || hrs < s.lastHours);
        if (newCampaign || rewound) {
            s.ResetForCampaign(tid, diff, wins, loss, hrs);
        } else {
            s.lastWins   = wins;
            s.lastLosses = loss;
            s.lastHours  = hrs;
        }
        s.campaignKey = snap.repairKey;
        return s;
    }
};

} // namespace m1
