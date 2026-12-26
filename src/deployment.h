#pragma once
// Short-handed deployment: send only some of the four platoon tanks into a
// campaign battle while keeping every crew, casualty and repair record on the
// tank it belongs to. See docs/DYNAMIC_CAMPAIGN.md section 4.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace m1::deploy {
// v1.2 layout. Campaign tank records are 236 bytes from campaign+0x44 and
// hold a 20-byte header plus four 54-byte crew records (see crew.h).
inline constexpr int tankRecord(int tank) { return 0x44+236*tank; }
inline constexpr int tankBytes = 236;

// Stock platoon IDs for one, two and four M1A2. Spawn (0x41DA24) gives these,
// and only these, a debrief slot at TankData+0xE8 on the player's side.
// Three tanks borrow entry 79 with a third unit added while it spawns.
inline constexpr int platoonFor(int tanks) { return tanks>=4 ? 0 : tanks>=2 ? 79 : 104; }

// Crew 1 always deploys. The player commands it (selected by MACHINE number
// through 0x40FF70) and the campaign ends if its commander is killed.
// Masks select crews. Tanks (hulls) are assigned separately, see assignHulls.
inline bool validMask(unsigned mask) { return mask<=15 && (mask&1); }
// Real tank slots (0..3) in spawn order. Returns the count.
inline int order(unsigned mask,int out[4]) {
    int n=0;
    for (int s=0;s<4;s++) if (mask&(1u<<s)) out[n++]=s;
    return n;
}
inline int count(unsigned mask) { int o[4]; return order(mask,o); }
// No more crews than tanks. `missing` tanks are not there. First the crews without one of their own stay behind, then
// the last ones. The player's crew takes over another tank, see assignHulls.
inline unsigned limit(unsigned mask,unsigned missing) {
    for (int tanks=std::max(1,4-count(missing&15)); count(mask)>tanks;) {
        const unsigned others=mask&14, first=others&missing ? others&missing : others;
        mask&=~(first&8 ? 8u : first&4 ? 4u : 2u);
    }
    return mask;
}
// "124" -> tanks 1, 2 and 4. Rejects repeats, gaps outside 1..4 and empties.
inline unsigned parse(const char* text) {
    unsigned mask=0;
    if (!text || !*text) return 0;
    for (const char* c=text;*c;++c) {
        if (*c<'1' || *c>'4') return 0;
        unsigned bit=1u<<(*c-'1');
        if (mask&bit) return 0;
        mask|=bit;
    }
    return mask;
}

// Per-slot debrief result, 0x1C bytes at 0x87AA14 (results struct 0x87A590+0x484).
// 0x429C20 copies the four crew flags into crew status; 0x43E140 and
// 0x40F0D8 count status 3 as a lost tank.
struct SlotResult {
    int32_t unit, callsign, status, dead[4];
};
static_assert(sizeof(SlotResult)==0x1c);
// A tank that stayed behind: in one piece, nobody hurt.
inline SlotResult absent(int slot) { return {0,slot+1,1,{0,0,0,0}}; }

// Keeps every byte of the tanks that did not deploy across the native
// post-battle update, which otherwise rewrites crew status and adds practice
// for all four tanks.
struct Keep {
    unsigned mask=15;
    uint8_t saved[4][tankBytes]{};
    void save(const uint8_t* campaign,unsigned deployed) {
        mask=deployed;
        for (int s=0;s<4;s++) if (!(mask&(1u<<s)))
            std::memcpy(saved[s],campaign+tankRecord(s),tankBytes);
    }
    int restore(uint8_t* campaign) const {
        int n=0;
        for (int s=0;s<4;s++) if (!(mask&(1u<<s))) {
            std::memcpy(campaign+tankRecord(s),saved[s],tankBytes);
            ++n;
        }
        return n;
    }
};

// Crews in the order they get first pick of the tanks: the player's crew,
// then the other crews going out, then the crews staying behind.
inline int priority(unsigned deployed,int out[4]) {
    int n=0;
    out[n++]=0;
    for (int s=1;s<4;s++) if (deployed&(1u<<s)) out[n++]=s;
    for (int s=1;s<4;s++) if (!(deployed&(1u<<s))) out[n++]=s;
    return n;
}
// hull[c] = tank that crew c takes into battle (initially its own).
// Pairwise swaps only, and only for a strictly less damaged tank, so healthy
// platoons never shuffle. A crew takes from the lowest-priority crew first,
// so a crew staying behind gives up its tank before a crew that is going out.
inline int assignHulls(const int damage[4],unsigned deployed,int hull[4]) {
    int p[4];
    priority(deployed,p);
    for (int c=0;c<4;c++) hull[c]=c;
    int swaps=0;
    for (int i=0;i<4;i++) {
        int c=p[i],best=-1;
        for (int j=3;j>i;j--) {
            int o=p[j];
            if (damage[hull[o]]<damage[hull[c]] && (best<0 || damage[hull[o]]<damage[hull[best]])) best=o;
        }
        if (best>=0) { std::swap(hull[c],hull[best]); ++swaps; }
    }
    return swaps;
}

void install();
bool spawnHooked();
// Tanks to send next campaign battle, bit s = tank s+1. 15 = all.
void request(unsigned mask);
unsigned requested();
// Tanks that deployed in the current or last battle.
unsigned deployed();
// Tank each crew takes into the current battle, set when repairs load.
void hullsAssigned(const int hull[4]);
// Real slot (0..3) of the vehicle at spawn position `index`, or -1.
int slotOf(int index);
void reset(); // a new battle, what was asked for it stays
void leave(); // the campaign is over, and so is what was asked for the next battle
void beforePostBattle(uint8_t* campaign);
void afterPostBattle(uint8_t* campaign);
// Automated range fixture: checks the debrief table and the native
// post-battle code against copies of every saved campaign roster.
void fixture();
void draw();
} // namespace m1::deploy
