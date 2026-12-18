#pragma once
#include <cstdint>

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
