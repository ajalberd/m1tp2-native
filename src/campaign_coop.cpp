#include "campaign_coop.h"
#include "coop_field.h"
#include "campaign_hud.h"
#include "campaign_director.h"
#include "campaign_worker.h"
#include "campaign_ui.h"
#include "crew.h"
#include "dynamic_campaign.h"
#include "deployment.h"
#include "net_lan.h"
#include "net_lan_proto.h"
#include "overlay_ui.h"
#include "realistic_sight.h"
#include "video_sdl.h"
#include "common.h"
#include "patch.h"
#include "vfs_mod.h"
#include "vehicle_damage.h"
#include <imgui.h>
#include <windows.h>
#include <algorithm>

namespace m1::coop {
namespace {
using StartFn = int(__cdecl*)(void*,void*);
using GenerateFn = void(__cdecl*)(void*,void*,int);
constexpr auto generateVA=0x439830u, distributeVA=0x40b7e0u, finishVA=0x4293b0u;
bool installed=false, generated=false, wingman=false;
uint8_t* owner=nullptr;
uint8_t savedFronts[0x508-0x460]{};
bool rollback=false, scored=false, inScoreWait=false;
bool g_allowDamaged=false;
uint32_t peers[5]{}, localResult=0, lastClaimedId=0;
unsigned pendingReclaim=0;
int myTank=0;
DWORD g_lastAdvertTick=0;
int g_autoJoinTankPending=0;
bool g_autoJoinSeatSent=false;
bool g_autoHostActive=false;
bool g_autoJoinActive=false;
int g_autoHostStep=0;
int g_autoJoinStep=0;
int g_autoJoinRefreshCount=0;
uint32_t g_lastBattlePlayers=0;

// A compatibility checksum, not an authentication mechanism. Compare resolved
// theater data and effective unit values (the first word is a process pointer).
uint32_t contentId(const char* world) {
    uint32_t h=2166136261u;
    auto append=[&](const void* p,size_t n) {
        auto bytes=static_cast<const uint8_t*>(p);
        while (n--) h=(h^*bytes++)*16777619u;
    };
    uint8_t settings[]={uint8_t(g_cfg.terrainRelief),g_cfg.expandedTowns,g_cfg.smartRoads,g_cfg.treelineSpotting,
                        g_cfg.realisticCombatAI,g_cfg.betterDriving,g_cfg.enhancedDamage,g_cfg.individualCrew};
    append(settings,sizeof settings);
    for (int i=0;i<addr::kUnitTypeCount;++i)
        append(reinterpret_cast<const void*>(addr::g_UnitTypeTable+i*addr::kUnitTypeStride+4),addr::kUnitTypeStride-4);
    for (auto file:{"terrain.dat","height.dat","treerun.dat","objects.txt","fieldworks.txt","landmarks.txt"}) {
        const auto rel=std::string("World\\")+world+"\\"+file;
        std::string path;
        if (!VfsResolvePath(rel,path)) path=damage::gameFile(rel.c_str());
        append(file,std::strlen(file)+1);
        FILE* f=std::fopen(path.c_str(),"rb");
        if (!f) {
            if (!std::strcmp(file,"fieldworks.txt") || !std::strcmp(file,"landmarks.txt")) continue;
            LogPrintf("[COOP] Missing %s\n",path.c_str());
            return 0;
        }
        uint8_t buf[8192];
        while (auto n=std::fread(buf,1,sizeof buf,f)) append(buf,n);
        bool ok=std::feof(f)!=0;
        std::fclose(f);
        if (!ok) return 0;
    }
    return h;
}

void reset() {
    if (owner) {
        if (rollback) std::memcpy(owner+0x460,savedFronts,sizeof savedFronts);
        owner=nullptr;
        rollback=false;
        CampaignEndLanHost();
    }
    if (wingman) {
        CampaignDirectorReset();
        objectives::planned={};
        objectives::now={};
    }
    fieldReset();
    wingman=generated=scored=inScoreWait=false;
    std::memset(peers,0,sizeof peers);
    pendingReclaim=0;
    lastClaimedId=0;
    localResult=myTank=0;
}

int seat(uint32_t id) {
    return reinterpret_cast<int(__cdecl*)(uint32_t)>(0x40b760)(id);
}

static void unseatDpid(uint32_t dpid) {
    int idx = reinterpret_cast<int(__cdecl*)(uint32_t, uint32_t)>(0x40b550)(dpid, 0x88d1b0);
    if (idx >= 0) mem<uint32_t>(0x88d1b4 + uint32_t(idx) * 8u) = 0;
}

static netproto::CampaignAdvert buildAdvert() {
    netproto::CampaignAdvert adv{};
    adv.campaignMode = static_cast<uint8_t>(std::clamp(g_cfg.campaignMode, 0, 2));
    adv.allowDamaged = g_allowDamaged ? 1 : 0;
    NetLanStatus st{};
    NetLanGetStatus(st);
    adv.inBattle = st.locked ? 1 : 0;

    dynamic::DynamicCampaignSlot slot{};
    const bool hasDyn = (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) && dynamic::current(slot) && slot.worldInitialized;
    if (hasDyn) {
        adv.hasCampaign = 1;
        adv.theater = static_cast<uint8_t>(std::clamp(int(slot.theaterId), 0, 255));
        adv.day = static_cast<uint16_t>(std::clamp(slot.clock.day(), 1, 65535));
        adv.hour = static_cast<uint8_t>(std::clamp(slot.clock.hourOfDay(), 0, 23));
        adv.wins = static_cast<uint16_t>(std::clamp(int(slot.lastWins), 0, 65535));
        adv.losses = static_cast<uint16_t>(std::clamp(int(slot.lastLosses), 0, 65535));
        DirectorBoardState b{};
        CampaignDirectorGetBoard(b);
        std::snprintf(adv.world, sizeof(adv.world), "%s", b.world);
        std::snprintf(adv.platoon, sizeof(adv.platoon), "%.19s", st.sessionName);
    } else if (st.active) {
        std::snprintf(adv.platoon, sizeof(adv.platoon), "%.19s", st.sessionName);
    }

    damage::Repairs rep{};
    const bool hasRep = hasDyn && damage::campaignRepairs(rep);
    if (hasRep) dynamic::spending::advanceTo(rep, slot.clock.nativeHours);
    const uint8_t* roster = CampaignRoster();
    auto ownerOf = reinterpret_cast<uint32_t(__cdecl*)(int, uint32_t)>(0x40b580);

    for (int i = 0; i < 4; ++i) {
        auto& sa = adv.seats[i];
        sa.status = netproto::SEAT_OK;
        sa.crewAlive = 4;
        sa.repairHours = 0;
        sa.occupied = netproto::OCC_OPEN;

        if (hasRep) {
            const auto& w = rep.tank[i];
            int hrs = std::max(0, 12 * std::max({int(w.heat[0]), int(w.heat[1]), int(w.heat[2])}) - rep.rest[i]);
            int wear = damage::hullDamage(w);
            if (hrs > 0) {
                sa.status = netproto::SEAT_REPAIR;
                sa.repairHours = static_cast<uint8_t>(std::min(255, hrs));
            } else if (wear > 0) {
                sa.status = netproto::SEAT_DAMAGED;
            }
        }
        if (roster) {
            int alive = 0;
            bool ok = true;
            for (int r = 0; r < 4; ++r) {
                crew::Member m{};
                std::memcpy(&m, roster + crew::offset(i, r), sizeof(m));
                if (!m.valid(i, r)) { ok = false; break; }
                if (m.status != 1) ++alive;
            }
            if (ok) sa.crewAlive = static_cast<uint8_t>(alive);
        }
        uint32_t occ = st.active ? ownerOf(10 + i, 0x88d1b0) : 0;
        if (occ) {
            for (int p = 0; p < st.numPlayers; ++p) {
                if (st.players[p].dpid == occ) {
                    sa.occupied = st.players[p].isHost ? netproto::OCC_HOST : netproto::OCC_GUEST;
                    std::snprintf(sa.occupant, sizeof(sa.occupant), "%.15s", st.players[p].name);
                    break;
                }
            }
        }
    }
    return adv;
}

static bool assignSeatInternal(uint32_t dpid, int tank) {
    if (!NetLanIsHost()) return false;
    if (tank == 0) {
        unseatDpid(dpid);
    } else if (tank >= 1 && tank <= 4) {
        reinterpret_cast<void(__cdecl*)(uint32_t, int)>(0x40b6f0)(dpid, 9 + tank);
    } else {
        return false;
    }
    mem<int>(0x46e588) = 1;
    reinterpret_cast<void(__cdecl*)()>(0x40b1f0)();
    NetLanSetAdvert(buildAdvert());
    NetLanBroadcastAdvert();
    return true;
}

static uint32_t onSeatRequest(uint32_t dpid, uint32_t tank) {
    if (!NetLanIsHost()) return netproto::DENY_INVALID;
    NetLanStatus st{};
    NetLanGetStatus(st);
    if (st.locked) return netproto::DENY_LOCKED;
    if (tank == 0) {
        assignSeatInternal(dpid, 0);
        LogPrintf("[COOP] Seat cleared for dpid %08X\n", dpid);
        return 0;
    }
    if (tank < 2 || tank > 4) return netproto::DENY_INVALID;

    auto ownerOf = reinterpret_cast<uint32_t(__cdecl*)(int, uint32_t)>(0x40b580);
    if (ownerOf(9 + int(tank), 0x88d1b0) == dpid) return 0; // already seated here

    auto adv = buildAdvert();
    const auto& sa = adv.seats[tank - 1];
    if (sa.occupied != netproto::OCC_OPEN) return netproto::DENY_OCCUPIED;
    if (!netproto::SeatSelectable(sa, g_allowDamaged)) {
        return (sa.status == netproto::SEAT_DAMAGED) ? netproto::DENY_DAMAGED : netproto::DENY_UNAVAIL;
    }
    assignSeatInternal(dpid, int(tank));
    LogPrintf("[COOP] Seat request approved: dpid %08X -> Tank %u\n", dpid, tank);
    return 0;
}

static void onSeatDenied(uint32_t tank, uint32_t reason) {
    const char* why = reason == netproto::DENY_OCCUPIED ? "occupied" :
                      reason == netproto::DENY_DAMAGED  ? "damaged (host requires healthy)" :
                      reason == netproto::DENY_UNAVAIL  ? "under repair / unavailable" :
                      reason == netproto::DENY_LOCKED   ? "battle already started" : "unavailable";
    char msg[128];
    std::snprintf(msg, sizeof(msg), "Tank %u could not be selected (%s)", tank, why);
    OverlayShowToast(msg, 5000);
    LogPrintf("[COOP] %s\n", msg);
}

static int __cdecl autoMenuDialog(void* arg) {
    const uint32_t site = uint32_t(reinterpret_cast<uintptr_t>(__builtin_return_address(0))) - 5;
    if (g_autoHostActive) {
        if (site == 0x4571a0 && g_autoHostStep == 0) { g_autoHostStep = 1; return 1; }
        if (site == 0x414eb4 && g_autoHostStep == 1) { g_autoHostStep = 2; return 2; }
        if (site == 0x414eb4 && g_autoHostStep == 2) {
            g_autoHostStep = 3;
            g_autoHostActive = false;
            LogPrintf("[COOP] Auto-host entering Platoon Records\n");
            return 5;
        }
    }
    if (g_autoJoinActive) {
        if (site == 0x4571a0 && g_autoJoinStep == 0) { g_autoJoinStep = 1; return 1; }
        if (site == 0x414eb4 && g_autoJoinStep == 1) { g_autoJoinStep = 2; return 2; }
        if (site == 0x414eb4 && g_autoJoinStep == 2) { g_autoJoinStep = 3; return 6; }
        if (site == 0x4154d8 && g_autoJoinStep == 3) {
            int idx = NetLanAutoJoinOfferIndex();
            if (idx >= 0) {
                g_autoJoinStep = 4;
                g_autoJoinActive = false;
                LogPrintf("[COOP] Auto-join selecting host offer %d\n", idx);
                return 10 + idx;
            }
            if (++g_autoJoinRefreshCount <= 6) {
                if (!NetLanSawOtherBuild()) OverlayShowToast("Looking for host session...", 2500);
                return 3; // refresh
            }
            g_autoJoinActive = false;
            if (!NetLanSawOtherBuild()) OverlayShowToast("Could not find host (offline or battle in progress).", 6000);
            LogPrintf("[COOP] Auto-join did not find target host after %d scans\n", g_autoJoinRefreshCount);
        }
    }
    return reinterpret_cast<int(__cdecl*)(void*)>(0x418430)(arg);
}

bool receive(const void* data,uint32_t len) {
    if (len!=sizeof(Mission) || NetLanIsHost() || !installed) return false;
    Mission m{};
    std::memcpy(&m,data,len);
    if (!m.valid() || m.machine!=seat(mem<uint32_t>(0x51a794))) {
        LogPrintf("[COOP] Invalid mission or Tank %d does not match lobby\n",m.machine);
        return false;
    }
    uint32_t local=contentId(m.world);
    if (!local || local!=m.content) {
        LogPrintf("[COOP] Theater/mods mismatch %08X vs host %08X\n",local,m.content);
        OverlayShowToast("Your maps or mods differ from the host's. Use the same version and mods on both PCs.",7000);
        return false;
    }
    if (!accept(m)) return false;
    fieldReset();
    wingman=true;
    myTank=m.machine;
    LogPrintf("[COOP] Wingman %d ready on %s %d %d, content %08X\n",m.machine,m.world,m.x,m.z,local);
    return true;
}

int cancel(const char* why) {
    LogPrintf("[COOP] %s\n",why);
    OverlayShowToast(why,6000);
    NetLanCancelMission();
    NetLanUnlock();
    reset();
    return 0; // back to the Waiting Room
}

void __cdecl generate(void* camp,void* data,int variant) {
    generated=false;
    reinterpret_cast<GenerateFn>(generateVA)(camp,data,variant);
    generated=true; // the standalone scenario path uses a different generator
}

bool planSelected() {
    dynamic::ActiveMission op{};
    if (!dynamic::commitSelectedMission(&op)) return false;
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    dynamic::DynamicCampaignSlot slot{};
    if (!dynamic::current(slot) || op.missionIdx>=dynamic::kMaxMissions) return false;
    int idx=campaign_ui::matchDirectorOffer(board,slot.missions[op.missionIdx]);
    if (idx>=0) CampaignDirectorSelectOffer(idx);
    CampaignSetPlayerFront(op.front);
    CampaignSyncNativeFronts();
    return CampaignDirectorRebuildForSelectedMission();
}
bool autoplan() {
    // The field check wants an attack with numbered objectives.
    for (int i=campaign_worker::attack(0); i>=0; i=campaign_worker::attack(i+1)) {
        dynamic::selectMission(i);
        if (!planSelected()) return false;
        if (objectives::planned.count) return true;
    }
    return planSelected();
}

static bool isReadable(uint32_t ptr, size_t bytes) {
    if (ptr < 0x10000u || ptr >= 0x80000000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(ptr)), &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return static_cast<uintptr_t>(ptr) + bytes <= end;
}

static bool inMpSim() {
    return g_stats.inGlide3D && mem<int32_t>(0x4891D0) != 0 && mem<int32_t>(0x4810C0) != 0;
}

// Reclaim Tank k (2..4) back to the host (machine 1) so the AI drives it instead of freezing,
// and broadcast ownership transfer (0x51) + full state (0x41) to remaining clients.
static void reclaimTank(int k, const char* name) {
    if (k < 2 || k > 4 || !NetLanIsHost() || !inMpSim()) return;
    const uint32_t localMach = mem<uint32_t>(addr::g_LocalMachineId) & 0xFFu;
    const uint32_t side = mem<uint32_t>(addr::g_PlayerSide) & 0xC000u;
    if (localMach != 1u || (side != 0x8000u && side != 0x4000u)) return;
    const int count = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    uint32_t obj = 0;
    for (int i = 0; i < count; ++i) {
        const uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4u * i);
        if (!isReadable(p, 0x290)) continue;
        if (mem<int32_t>(p + 0x38) != 1) continue;
        const uint32_t td = mem<uint32_t>(p + 0x288);
        if (!isReadable(td, 0xEC)) continue;
        if ((mem<uint32_t>(td + 0x30) & 0xC000u) == side && mem<int32_t>(td + 0xE8) == k) {
            obj = p;
            break;
        }
    }
    const char* who = (name && name[0]) ? name : "Wingman";
    if (!obj) {
        LogPrintf("[COOP] %s left, but Tank %d object was not found (count=%d side=%04X)\n", who, k, count, side);
        for (int i = 0; i < count; ++i) {
            const uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4u * i);
            if (!isReadable(p, 0x290) || mem<int32_t>(p + 0x38) != 1) continue;
            const uint32_t td = mem<uint32_t>(p + 0x288);
            if (!isReadable(td, 0xEC) || (mem<uint32_t>(td + 0x30) & 0xC000u) != side) continue;
            const int slot = mem<int32_t>(td + 0xE8);
            if (slot >= 1 && slot <= 4)
                LogPrintf("[COOP]   present: Tank %d id=%08X\n", slot, mem<uint32_t>(p));
        }
        return;
    }
    const uint32_t oldId = mem<uint32_t>(obj);
    const uint32_t oldOwner = oldId >> 24;
    if (oldOwner == localMach) {
        LogPrintf("[COOP] %s left - Tank %d is already under host AI (%08X)\n", who, k, oldId);
        return;
    }
    if (oldOwner != static_cast<uint32_t>(k)) {
        LogPrintf("[COOP] %s left - Tank %d owner mismatch (%08X), skipping reclaim\n", who, k, oldId);
        return;
    }
    const uint32_t newId = reinterpret_cast<uint32_t(__cdecl*)()>(0x42B5D0)();
    mem<uint32_t>(obj) = newId;
    // Remap platoon links & blacklist oldId so stale packets are ignored.
    reinterpret_cast<void(__cdecl*)(uint32_t, uint32_t)>(0x40FD90)(oldId, newId);
    // Notify remaining clients to delete oldId and remap links.
    reinterpret_cast<void(__cdecl*)(uint32_t, uint32_t)>(0x4589B0)(oldId, newId);
    // Clear XOR baseline timestamp so 0x458150 emits a full 0x41 spawn packet instead of a 0x48 delta.
    mem<int32_t>(obj + 0x150) = 0;
    mem<int32_t>(obj + 0x14C) = 0;
    reinterpret_cast<void(__cdecl*)(void*)>(0x458150)(reinterpret_cast<void*>(static_cast<uintptr_t>(obj)));

    char toast[128];
    std::snprintf(toast, sizeof toast, "%s disconnected - AI took over Tank %d", who, k);
    OverlayShowToast(toast, 5500);
    LogPrintf("[COOP] %s left - AI took over Tank %d (%08X -> %08X)\n", who, k, oldId, newId);
}

static void onClientLeft(uint32_t dpid, const char* name) {
    if (!NetLanIsHost()) return;
    int k = 0;
    for (int i = 2; i <= 4; ++i) {
        if (peers[i] == dpid) { k = i; break; }
    }
    if (!k) k = seat(dpid); // covers classic non-Dynamic MP too
    if (k < 2 || k > 4) return;
    // From leaving the 3D battle until the result is saved, losses are already counted.
    const bool duringScore = peers[k] == dpid && (inScoreWait || (!inMpSim() && dynamic::hasBattleResult()));
    if (duringScore) {
        // captureBattleLosses() already ran and skipped this tank; preserve its last known loss.
        auto* slots = reinterpret_cast<deploy::SlotResult*>(0x87aa14);
        if (slots[k - 1].status == 3) dynamic::recordRemoteTankLoss();
        LogPrintf("[COOP] %s left during debrief - keeping host's last Tank %d state (status=%d)\n",
                  (name && name[0]) ? name : "Wingman", k, slots[k - 1].status);
    }
    peers[k] = 0;
    if (duringScore) return;
    if (inMpSim()) {
        reclaimTank(k, name);
    } else if (owner) {
        // Dropped during briefing/load: wait until the 3D sim starts in case it was already claimed.
        pendingReclaim |= (1u << k);
        LogPrintf("[COOP] %s left before 3D sim - Tank %d queued for AI check\n",
                  (name && name[0]) ? name : "Wingman", k);
    }
}

int __cdecl start(void* camp,void* data) {
    auto distribute=reinterpret_cast<StartFn>(distributeVA);
    bool campaign=generated;
    generated=false;
    if (!NetLanIsHost() || !campaign || !camp || static_cast<int*>(camp)[8]!=2) return distribute(camp,data);
    if (g_cfg.campaignMode!=CAMPAIGN_DYNAMIC)
        return cancel("Co-op plays the Dynamic campaign. Set Campaign to Dynamic in Settings (Insert).");
    NetLanCancelMission();
    reset();
    if (!installed)
        return cancel("Dynamic co-op could not start on this game version.");
    NetLanStatus players{};
    NetLanGetStatus(players);
    if (players.numPlayers<1 || players.numPlayers>4)
        return cancel("Dynamic co-op supports one to four players.");
    g_lastBattlePlayers = static_cast<uint32_t>(players.numPlayers);
    if (players.numPlayers == 1 && seat(players.players[0].dpid) != 1) {
        assignSeatInternal(players.players[0].dpid, 1);
    }
    int mask=0;
    for (int i=0;i<players.numPlayers;i++) {
        const auto& p=players.players[i];
        int k=seat(p.dpid);
        if (k<1 || k>4 || (k==1)!=p.isLocal || (mask & (1<<k)))
            return cancel("Assign the host to Tank 1 and wingmen to Tanks 2-4. Leave OPFOR empty.");
        mask|=1<<k;
    }
    owner=static_cast<uint8_t*>(camp);
    std::memcpy(savedFronts,owner+0x460,sizeof savedFronts);
    rollback=true;
    deploy::request(15);
    CampaignBeginLanHost(camp);
    dynamic::DynamicCampaignSlot slot{};
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    if (!board.ready || !dynamic::current(slot)) return cancel("Unable to prepare the Dynamic campaign.");
    bool ok=campaign_worker::active() ? autoplan() : OverlayRunMissionSelectModal();
    if (!ok || !hosting()) return cancel("Operation cancelled. Back to the Waiting Room.");

    Mission m{};
    m.machine=2;
    if (!freeze(m) || !(m.content=contentId(m.world)))
        return cancel("Could not prepare the co-op battlefield. Check the host log.");
    if (players.numPlayers >= 2) {
        for (int i=0;i<players.numPlayers;i++) {
            const auto& p=players.players[i];
            if (p.isLocal) continue;
            m.machine=seat(p.dpid);
            if (m.valid()) peers[m.machine]=p.dpid;
            if (!m.valid() || !NetLanSendMission(p.dpid,&m,sizeof m))
                return cancel("Wingman left during planning. Check tank assignments and retry.");
        }
        const DWORD begin=GetTickCount();
        while (NetLanMissionReady()==0 && GetTickCount()-begin<10000) {
            NetLanPump();
            SDL_PumpEvents();
            SDL_Delay(2);
        }
        if (NetLanMissionReady()!=1)
            return cancel("A wingman is not ready. Use the same version and mods on every PC, then start again.");
    }
    LogPrintf("[COOP] Host launching %s %d %d, seats=%X content=%08X (%d player(s))\n",
              m.world,m.x,m.z,mask,m.content,players.numPlayers);
    if (!distribute(camp,data)) return cancel("Campaign distribution failed.");
    NetLanSetBattleActive(true);
    publishAdvertNow();
    return 1;
}

// Both sides reach this call after leaving the simulation, before the
// debrief computes crew KIA and tank losses. Bind reports by DPID from
// launch, never by a client-supplied index or by the current roster order.
void __cdecl score() {
    if (wingman) {
        LogPrintf("[COOP] Tank %d final status=%u crew mask=%X\n",myTank,localResult&3,localResult>>2);
        if (campaign_worker::active() && GetEnvironmentVariableA("M1TP2_LAN_MUTE",nullptr,0))
            LogPrintf("[AUTOPILOT] Final report withheld\n");
        else NetLanSubmitTank(localResult);
    }
    if (hosting()) {
        inScoreWait = true;
        DWORD begin=GetTickCount();
        auto ready=[] {
            for (int i=2;i<=4;++i) if (peers[i] && !NetLanFinalTank(peers[i])) return false;
            return true;
        };
        while (!ready() && GetTickCount()-begin<15000 && NetLanMissionReady()==1) {
            NetLanPump();
            SDL_PumpEvents();
            SDL_Delay(2);
        }
        inScoreWait = false;
        // A late or silent wingman never costs the platoon its battle: use what
        // the host last saw of that tank.
        scored=true;
        auto slots=reinterpret_cast<deploy::SlotResult*>(0x87aa14);
        for (int i=2;i<=4;++i) if (peers[i]) {
            uint32_t mask=NetLanFinalTank(peers[i]);
            auto& slot=slots[i-1];
            if (!mask) {
                LogPrintf("[COOP] No report from Tank %d - keeping host's last state (status=%d)\n",i,slot.status);
                if (slot.status==3) dynamic::recordRemoteTankLoss();
                continue;
            }
            LogPrintf("[COOP] Confirmed Tank %d status=%u crew mask=%X\n",i,mask&3,mask>>2);
            slot.unit=0;
            slot.status=mask&3;
            for (int r=0;r<4;++r) slot.dead[r]=(mask>>(r+2))&1;
            if (slot.status==3) dynamic::recordRemoteTankLoss();
        }
    }
    reinterpret_cast<void(__cdecl*)()>(0x43e140)();
}

int __cdecl finish(void* camp,void* data) {
    auto resolve=reinterpret_cast<StartFn>(finishVA);
    if (!owner) return resolve(camp,data);
    NetLanPump();
    if (!scored || owner!=camp || !dynamic::hasBattleResult()) {
        cancel("The battle did not finish. Campaign unchanged.");
        return 1;
    }
    rollback=false;
    // Stock has unlocked the lobby already. Keep authority until after its
    // campaign update and platoon save have both returned.
    int again=resolve(camp,data);
    if (dynamic::hasUnshownReport()) OverlayRunCampaignUpdateModal();
    LogPrintf("[COOP] Host finished operation, return to lobby=%d\n",again);
    NetLanCancelMission();
    reset();
    return again;
}
} // namespace

bool hosting() { return owner && NetLanIsHost(); }
bool allowDamaged() { return g_allowDamaged; }
void setAllowDamaged(bool allow) {
    g_allowDamaged = allow;
    publishAdvertNow();
}
void publishAdvertNow() {
    if (NetLanIsHost() && NetLanSessionActive()) NetLanSetAdvert(buildAdvert());
}
bool assignSeatHost(uint32_t dpid, int tank) {
    return assignSeatInternal(dpid, tank);
}

namespace {
struct PlayerTag { range::Anchor at; char text[40]; };
PlayerTag g_tags[4]{};
unsigned g_tagCount = 0;
} // namespace

bool hasLabels() {
    return g_tagCount > 0 && g_cfg.lanPlayerTags && NetLanSessionActive() && g_stats.inGlide3D;
}

void collectLabels(range::Project project) {
    g_tagCount = 0;
    if (!g_cfg.lanPlayerTags || !NetLanSessionActive() || !g_stats.inGlide3D) return;
    const int view = mem<int>(addr::g_CurrentView);
    if (view == 2) return; // IVIS map
    const auto adv = NetLanGetAdvert();
    const uint32_t side = mem<uint32_t>(addr::g_PlayerSide) & 0xC000u;
    if (side != 0x8000u && side != 0x4000u) return;
    const uint32_t myObj = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(
        mem<uint32_t>(addr::g_PlayerVehicleId));
    const int count = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < count && g_tagCount < 4; ++i) {
        const uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4u * i);
        if (!isReadable(p, 0x290) || mem<int32_t>(p + 0x38) != 1) continue;
        if (view != 8 && p == myObj) continue;
        const uint32_t td = mem<uint32_t>(p + 0x288);
        if (!isReadable(td, 0xEC)) continue;
        if ((mem<uint32_t>(td + 0x30) & 0xC000u) != side || !mem<uint8_t>(td + 0x30)) continue;
        const int slot = mem<int32_t>(td + 0xE8);
        if (slot < 1 || slot > 4) continue;
        const auto& sa = adv.seats[slot - 1];
        if (sa.occupied == netproto::OCC_OPEN || !sa.occupant[0]) continue;
        auto& tag = g_tags[g_tagCount];
        if (!project(mem<int32_t>(p + 0x40) / 256.f,
                     mem<int32_t>(p + 0x44) / 256.f + 3.5f,
                     mem<int32_t>(p + 0x48) / 256.f, tag.at))
            continue;
        std::snprintf(tag.text, sizeof(tag.text), "T%d  %s", slot, sa.occupant);
        ++g_tagCount;
    }
}

void drawLabels(int height) {
    unsigned count = g_tagCount;
    g_tagCount = 0;
    if (!count || !g_cfg.lanPlayerTags || !NetLanSessionActive() || !g_stats.inGlide3D) return;
    if (mem<int>(addr::g_CurrentView) == 2) return;
    int vx, vy, w, h;
    VideoGetViewport(true, vx, vy, w, h);
    float sx = w / 640.f, sy = h / 480.f, top = float(height - vy - h);
    bool sight = RealisticSightActive();
    if (sight && RealisticSightBlankState()) return;
    auto geo = RealisticSightGetGeometry();
    auto* draw = ImGui::GetBackgroundDrawList();
    struct Box { float l, t, r, b; const char* text; };
    Box placed[4]{};
    int n = 0;
    const ImU32 color = IM_COL32(143, 213, 255, 255);
    for (unsigned i = 0; i < count; ++i) {
        const auto& tag = g_tags[i];
        float x = vx + sx * tag.at.x, y = top + sy * tag.at.y;
        auto size = ImGui::CalcTextSize(tag.text);
        float hw = size.x * .5f + 6.f, bottom = y - 10.f, line = size.y + 6.f;
        for (int j = 0; j < n; ++j) {
            const auto& a = placed[j];
            if (a.l < x + hw + 2.f && x - hw - 2.f < a.r && bottom > a.t - 2.f && bottom - line < a.b + 2.f) {
                bottom = a.t - 3.f;
                j = -1;
            }
        }
        Box box{ x - hw, bottom - line, x + hw, bottom, tag.text };
        if (box.l < vx || box.r > vx + w || box.t < top || y > top + h) continue;
        if (sight && std::hypot(std::abs(x - vx - geo.cx * sx) + hw,
                                std::max(std::abs(box.t - top - geo.cy * sy), std::abs(y - top - geo.cy * sy))) > kSightRadius * sy)
            continue;
        if (mem<int>(addr::g_CurrentView) == 7) {
            auto inLens = [&](float u, float v) {
                return std::hypot(std::abs(u - vx - w * .5f) - 140.f * sy, v - top - 195.f * sy) < 143.f * sy;
            };
            if (!inLens(x, y) || !inLens(box.l, box.t) || !inLens(box.r, box.t)) continue;
        }
        placed[n++] = box;
        draw->AddLine({ x, bottom }, { x, y }, color, 1.4f);
    }
    for (int i = 0; i < n; ++i) {
        const auto& box = placed[i];
        draw->AddRectFilled({ box.l, box.t }, { box.r, box.b }, IM_COL32(8, 13, 17, 204), 4.f);
        draw->AddText({ box.l + 6.f, box.t + 3.f }, color, box.text);
    }
}

void tick() {
    fieldTick();
    DWORD now = GetTickCount();
    if (NetLanIsHost() && NetLanSessionActive() && now - g_lastAdvertTick >= 500) {
        g_lastAdvertTick = now;
        NetLanSetAdvert(buildAdvert());
    }
    if (!NetLanIsHost() && NetLanSessionActive() && g_autoJoinTankPending >= 2 && !g_autoJoinSeatSent) {
        g_autoJoinSeatSent = true;
        int want = g_autoJoinTankPending;
        g_autoJoinTankPending = 0;
        NetLanRequestSeat(want);
        LogPrintf("[COOP] Auto-join requested Tank %d\n", want);
    }
    if (!pendingReclaim || !NetLanIsHost() || !inMpSim()) return;
    unsigned mask = pendingReclaim;
    pendingReclaim = 0;
    for (int k = 2; k <= 4; ++k) {
        if (mask & (1u << k)) reclaimTank(k, nullptr);
    }
}

int playerTank(uint32_t dpid) {
    for (int i=2;i<=4;++i) if (dpid && peers[i]==dpid) return i;
    return 0;
}

bool remoteTank(int machine) {
    return machine>=2 && machine<=4 && peers[machine]!=0;
}

void recordTank(int machine,int status,const int32_t dead[4]) {
    if (!wingman || machine!=myTank) return;
    localResult=status;
    for (int r=0;r<4;++r) if (dead[r]) localResult|=1u<<(r+2);
}

// Stock 0x40FE20 claims Tank k by minting newId and scheduling 0x51 for the NEXT frame,
// without resetting obj+0x150. That lets the host delete oldId on 0x51 and drop subsequent
// 0x48 deltas for up to 12 seconds until a full 0x41 happens. Send 0x51 + full 0x41 immediately.
void __cdecl claimTank() {
    const uint32_t prevId = mem<uint32_t>(addr::g_PlayerVehicleId);
    reinterpret_cast<void(__cdecl*)()>(0x40FE20)();
    if (NetLanIsHost() || !NetLanSessionActive() || mem<int32_t>(0x4891D0) == 0) return;
    const uint32_t newId = mem<uint32_t>(addr::g_PlayerVehicleId);
    const uint32_t localMach = mem<uint32_t>(addr::g_LocalMachineId) & 0xFFu;
    if (!newId || newId == prevId || newId == lastClaimedId || (newId >> 24) != localMach) return;
    lastClaimedId = newId;
    const uint32_t oldId = mem<uint32_t>(0x46EE04);
    if (mem<uint32_t>(0x46EE08) == newId && oldId != 0 && oldId != newId) {
        reinterpret_cast<void(__cdecl*)(uint32_t, uint32_t)>(0x4589B0)(oldId, newId);
        mem<int32_t>(0x46EE0C) = 0; // reliable TCP; skip redundant 10x retry loop
    }
    const uint32_t obj = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(newId);
    if (isReadable(obj, 0x290)) {
        mem<int32_t>(obj + 0x150) = 0;
        mem<int32_t>(obj + 0x14C) = 0;
        reinterpret_cast<void(__cdecl*)(void*)>(0x458150)(reinterpret_cast<void*>(static_cast<uintptr_t>(obj)));
    }
    LogPrintf("[COOP] Claimed Tank %u (%08X -> %08X), sent immediate 0x51 + full 0x41 state\n",
              localMach, oldId, newId);
}

void install() {
    if (!g_cfg.lanMultiplayer) return;
    NetLanSetCampaignCallbacks(receive,reset);
    NetLanSetClientLeftCallback(onClientLeft);
    NetLanSetBattleCallback(fieldNote);
    NetLanSetNoticeCallback([](const char* text) { OverlayShowToast(text,8000); });
    NetLanSetSeatRequestCallback(onSeatRequest);
    NetLanSetSeatDeniedCallback(onSeatDenied);
    if (!campaign_worker::active()) {
        char joinBuf[160]{};
        if (GetEnvironmentVariableA("M1TP2_LAN_JOIN", joinBuf, sizeof(joinBuf)) && joinBuf[0]) {
            std::string host = joinBuf;
            uint16_t port = static_cast<uint16_t>(std::clamp(g_cfg.netPort, 1024, 65535));
            auto colon = host.rfind(':');
            if (colon != std::string::npos) {
                int pv = std::atoi(host.c_str() + colon + 1);
                if (pv >= 1024 && pv <= 65535) port = static_cast<uint16_t>(pv);
                host.resize(colon);
            }
            if (!host.empty()) {
                char tankBuf[16]{};
                int wantTank = 0;
                if (GetEnvironmentVariableA("M1TP2_LAN_TANK", tankBuf, sizeof(tankBuf)))
                    wantTank = std::atoi(tankBuf);
                NetLanSetAutoJoin(host.c_str(), port, wantTank);
                g_autoJoinTankPending = (wantTank >= 2 && wantTank <= 4) ? wantTank : 0;
                g_autoJoinActive = true;
                g_autoJoinStep = 0;
                g_autoJoinRefreshCount = 0;
                LogPrintf("[COOP] Launcher auto-join configured: %s:%u tank=%d\n", host.c_str(), port, wantTank);
            }
        } else {
            char hostBuf[16]{};
            if (GetEnvironmentVariableA("M1TP2_LAN_HOST", hostBuf, sizeof(hostBuf)) && hostBuf[0] == '1') {
                g_autoHostActive = true;
                g_autoHostStep = 0;
                LogPrintf("[COOP] Launcher auto-host configured (skipping straight to Platoon Records)\n");
            }
        }
        if (g_autoHostActive || g_autoJoinActive) {
            for (uint32_t site : {0x4571a0u, 0x414eb4u, 0x4154d8u})
                InstallCallVerified(site, 0x418430, reinterpret_cast<void*>(&autoMenuDialog));
        }
    }
    bool claimOk = InstallCallVerified(0x41E49E, 0x40FE20, reinterpret_cast<void*>(&claimTank));
    installed=InstallCallVerified(0x40a198,generateVA,reinterpret_cast<void*>(&generate)) &&
              InstallCallVerified(0x40a2db,0x43e140,reinterpret_cast<void*>(&score)) &&
              InstallCallVerified(0x40a322,finishVA,reinterpret_cast<void*>(&finish)) &&
              InstallCallVerified(0x40a1bd,distributeVA,reinterpret_cast<void*>(&start));
    LogPrintf("[COOP] Dynamic campaign hooks %s (immediate claim sync %s)\n",
              installed?"ready":"unavailable", claimOk?"OK":"SKIP");
}
} // namespace m1::coop
