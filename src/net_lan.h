#pragma once
#include <cstdint>
#include "net_lan_proto.h"

// Native Winsock2 LAN transport that replaces M1TP2's DirectPlay 3A layer.
//
// M1TP2.exe funnels every DirectPlay call through 16 small wrappers (0x419B00..0x41ABC0).
// We jump-hook all of them and implement the same contract on top of:
//   - UDP discovery (broadcast + directed subnet broadcast + loopback + optional direct IPs)
//   - a TCP star: the host accepts up to 4 clients and relays every message.
// All socket I/O and all message dispatch into the game run on the main thread
// (from the SDL message pump and the 3D sim's DrainNetRx), which removes the stock
// background-receive-thread race on the 128-slot sim ring buffer.

namespace m1 {

void NetLanInstallHooks();

// Main-thread pump: socket I/O, discovery replies, keepalives and dispatch into the game.
void NetLanPump();

// True while hosting or joined to a LAN session (MP lobby, briefing, 3D battle, debrief).
bool NetLanSessionActive();

// Build ID compared when joining: only identical builds may play together. Set before any session.
void NetLanSetBuild(const char* build);
// Short player-facing messages (version mismatch, session full). Main thread.
void NetLanSetNoticeCallback(void (*notice)(const char*));
bool NetLanSawOtherBuild(); // last scan found a host on another version

// Main-thread campaign control. receive validates a borrowed payload during NetLanPump.
// reset runs on client cancellation, host loss and session teardown.
void NetLanSetCampaignCallbacks(bool (*receive)(const void*, uint32_t), void (*reset)());
// Host callback run on the main thread when a client leaves/disconnects, before the stock
// lobby removes that player's seat assignment (0x88D1B0).
void NetLanSetClientLeftCallback(void (*onLeft)(uint32_t dpid, const char* name));
// Host seat-selection callback (main thread): returns 0 if assigned, or netproto::SeatDenyReason.
void NetLanSetSeatRequestCallback(uint32_t (*onReq)(uint32_t dpid, uint32_t tank));
// Client callback (main thread) when host denies a requested tank seat.
void NetLanSetSeatDeniedCallback(void (*onDeny)(uint32_t tank, uint32_t reason));
// Live campaign & 4-tank seat advertisement (included in UDP discovery offers and T_SEAT_STATE).
void NetLanSetAdvert(const netproto::CampaignAdvert& adv);
netproto::CampaignAdvert NetLanGetAdvert();
void NetLanBroadcastAdvert();
bool NetLanRequestSeat(int tank); // client: 2..4 to claim, 0 to unseat
uint32_t NetLanLocalDpid();
// Direct TCP join (bypasses UDP broadcast scan, used by launcher auto-join).
int NetLanJoinDirect(const char* hostAddr, uint16_t port, const char* playerName);
// Process-local auto-join target set by launcher (M1TP2_LAN_JOIN / M1TP2_LAN_TANK).
void NetLanSetAutoJoin(const char* hostAddr, uint16_t port, int tank);
bool NetLanHasAutoJoin(char* addrOut, size_t addrCap, uint16_t* portOut, int* tankOut);
void NetLanClearAutoJoin();
int  NetLanAutoJoinOfferIndex(); // -1 if not found in last EnumSessions scan
bool NetLanIsHost();
void NetLanUnlock(); // Does not end a campaign transaction.
// Mark active battle state: pre-battle drops abort mission launch back to the Waiting Room;
// in-battle drops let the host reclaim the tank to AI and continue the battle.
void NetLanSetBattleActive(bool active);
// Joining a battle that is under way. State of a player's mission: 0 none or refused, 1 no answer yet, 2 accepted.
int NetLanMissionState(uint32_t dpid);
void NetLanReleaseMission(uint32_t dpid);                       // the player has left the battle, not the session
bool NetLanSendApp(uint32_t dpid, const void* data, uint32_t size); // a stock message to one player

// Host: send once per remote DPID (1..65536 bytes), then pump until ready or timeout.
// 1 = all accepted, 0 = pending or inactive, -1 = rejection or loss until cancel.
// Cancel before the next round. Cancellation leaves host campaign state to the caller.
bool NetLanSendMission(uint32_t dpid, const void* bytes, uint32_t size);
int NetLanMissionReady();
void NetLanCancelMission();
// Opaque battle notes inside an accepted mission, at most 8 KB. A client sends to the host only.
// The host sends to every accepted client but one. The callback runs during NetLanPump.
void NetLanSendBattle(const void* bytes, uint32_t size, uint32_t except = 0);
void NetLanSendAll(const void* bytes, uint32_t size); // host: a battle note for the whole session
void NetLanSetBattleCallback(void (*receive)(uint32_t from, const void* bytes, uint32_t size));
// One final tank status and four crew flags per accepted client, scoped to this mission.
void NetLanSubmitTank(uint32_t result);
uint32_t NetLanFinalTank(uint32_t dpid); // zero while outstanding

struct NetLanPlayerInfo {
    uint32_t dpid;
    char     name[32];
    int      pingMs;  // -1 = unknown / local
    bool     isHost;
    bool     isLocal;
};

struct NetLanStatus {
    bool active    = false;
    bool isHost    = false;
    bool locked    = false;
    int  port      = 0;
    char sessionName[32] = {};
    char hostAddr[64]    = {};
    int  numPlayers = 0;
    NetLanPlayerInfo players[8] = {};
    uint64_t bytesSent = 0;
    uint64_t bytesRecv = 0;
    uint32_t msgsSent  = 0;
    uint32_t msgsRecv  = 0;
};

void NetLanGetStatus(NetLanStatus& out);

#ifdef NETLAN_TEST
// Out-of-game harness access (tests/net_lan_harness.cpp) to the DirectPlay wrapper replacements.
struct NetLanTestApi {
    int   (__cdecl* Init)();
    int   (__cdecl* EnumSessions)(int*, char***);
    int   (__cdecl* HostSession)(const char*, const char*);
    int   (__cdecl* JoinSession)(uint32_t, const char*);
    int   (__cdecl* EnumPlayers)(int, int*, char***);
    char* (__cdecl* GetPlayerName)(uint32_t);
    int   (__cdecl* GetPlayerIndex)(uint32_t);
    int   (__cdecl* Send)(int, uint32_t, const void*, int);
    int   (__cdecl* Lock)();
    int   (__cdecl* Unlock)();
    void  (__cdecl* Leave)();
    void  (__cdecl* Shutdown)();
    void  (__cdecl* DrainHook)();
};
NetLanTestApi NetLanGetTestApi();
#endif

} // namespace m1
