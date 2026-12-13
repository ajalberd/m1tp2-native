#pragma once
#include "campaign_hud.h"
#include <cstdio>
#include <cstdint>
#include <cstring>

namespace m1 {
// All fields are fixed-width. No game pointers or save data are serialized.
struct Report {
    int32_t wins, losses, hours, checkpoint, goal, limit, target, floor, player, fronts[4];
    int battles() const { return wins+losses; }
    int percent() const { return battles() ? wins*100/battles() : 0; }
    bool valid() const {
        if (wins<0 || wins>10000 || losses<0 || losses>10000 || hours<0 || hours>100000 ||
            checkpoint<1 || checkpoint>4 || goal<=0 || goal>100 || limit<=0 || limit>1000 ||
            target>100 || floor<0 || target<=floor || player<0 || player>3) return false;
        for (auto f:fronts) if (f < -1 || f>100) return false;
        return true;
    }
};

struct History {
    uint32_t magic=0x31435054; // TPC1
    int32_t theater=0, difficulty=0, count=0;
    Report rows[32]{};

    bool observe(const CampaignSnapshot& s) {
        if (!s.valid || !s.inCampaignUi) return false;
        Report r{s.wins,s.losses,s.elapsedHours,s.nextCpIdx+1,s.nextCpBattles,
                 s.nextCpHours,s.winThreshold,s.loseThreshold,s.playerFront,{}};
        for (int i=0;i<4;++i) {
            const auto& f=s.fronts[i];
            r.fronts[i]=f.active && f.maxNodes>1 ? f.progressPct : -1;
        }
        if (!r.valid()) return false;
        if (count) {
            const auto& prev=rows[count-1];
            if (theater!=s.theaterId || difficulty!=s.difficulty || r.wins<prev.wins ||
                r.losses<prev.losses || r.hours<prev.hours) *this=History{};
            else if (prev.battles()==r.battles()) {
                if (!std::memcmp(&prev,&r,sizeof r)) return false;
                rows[count-1]=r;
                return true;
            }
        }
        theater=s.theaterId;
        difficulty=s.difficulty;
        if (count==32) {
            std::memmove(rows,rows+1,31*sizeof r);
            --count;
        }
        rows[count++]=r;
        return true;
    }
    static History read(const char* path) {
        History h;
        FILE* f=std::fopen(path,"rb");
        if (!f) return {};
        bool ok=std::fread(&h,sizeof h,1,f)==1 && std::fgetc(f)==EOF;
        std::fclose(f);
        if (!ok || h.magic!=History{}.magic || h.count<1 || h.count>32 ||
            h.difficulty<0 || h.difficulty>2) return {};
        for (int i=0;i<h.count;++i) if (!h.rows[i].valid()) return {};
        return h;
    }
};
inline constexpr const char* reportName="m1tp2_campaign.bin";
} // namespace m1
