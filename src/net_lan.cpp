// Native Winsock2 LAN transport replacing M1TP2's DirectPlay 3A layer.
// See net_lan.h for the overview and docs/LAN_COOP_CAMPAIGN.md for the protocol.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>

#include "net_lan.h"
#include "net_lan_proto.h"
#include "campaign_worker.h"
#ifndef NETLAN_TEST
#include "campaign_coop.h"
#endif
#include "common.h"
#include "patch.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace m1 {

namespace {

// ---------------------------------------------------------------------------------------------
// M1TP2.exe addresses (DirectPlay wrapper layer 0x419B00..0x41ABC0)
// ---------------------------------------------------------------------------------------------
namespace naddr {
    constexpr uint32_t DP_Init             = 0x419B00; // int  DP_Init(void)                 CoCreateInstance(IDirectPlay3A)
    constexpr uint32_t DP_Close            = 0x419B50; // void DP_Close(void)
    constexpr uint32_t DP_AppMsgDispatch   = 0x419B80; // void (msg*, len, idFrom, idTo) -> switch on msg[0] (0..10)
    constexpr uint32_t DP_SysMsgDispatch   = 0x419C90; // void (msg*, len, idFrom, idTo) -> DPSYS_* (3 join, 5 leave, 0x101 host)
    constexpr uint32_t DP_StartRecvThread  = 0x419F10; // bool (void)  stock: Receive() thread on a DP event
    constexpr uint32_t DP_EnumConnections  = 0x419FC0; // int  (int* count, char*** names)
    constexpr uint32_t DP_InitConnection   = 0x41A200; // int  (uint idx)  0=IPX 1=TCP 2=Modem 3=Serial (menu index!)
    constexpr uint32_t DP_GetCaps          = 0x41A250; // int  (void)
    constexpr uint32_t DP_EnumSessions     = 0x41A340; // int  (int* count, char*** names)
    constexpr uint32_t DP_GetPlayerName    = 0x41A5E0; // char* (DPID)
    constexpr uint32_t DP_GetPlayerIndex   = 0x41A620; // int  (DPID) -> index or -1
    constexpr uint32_t DP_EnumPlayers      = 0x41A660; // int  (int sessIdx(-1), int* count, char*** names)
    constexpr uint32_t DP_LeaveSession     = 0x41A8D0; // void (void)
    constexpr uint32_t DP_HostSession      = 0x41A900; // int  (char* sessionName, char* playerName)
    constexpr uint32_t DP_JoinSession      = 0x41A9E0; // int  (uint sessIdx, char* playerName) 0 = ok
    constexpr uint32_t DP_LockSession      = 0x41AA50; // int  (void)
    constexpr uint32_t DP_UnlockSession    = 0x41AAC0; // int  (void)
    constexpr uint32_t DP_Send             = 0x41AB30; // int  (int playerIdx(-1=all), flags, void* data, int len)
    constexpr uint32_t DP_Shutdown         = 0x41ABA0; // void (void)
    constexpr uint32_t DP_StopRecvThread   = 0x41ABC0; // int  (void)

    constexpr uint32_t g_PlayerDpidPtrs    = 0x51A778; // DPID** (one malloc'd DPID per player, snapshot of last EnumPlayers)
    constexpr uint32_t g_PlayerCount       = 0x51A77C; // int
    constexpr uint32_t g_PlayerNames       = 0x51A790; // char**
    constexpr uint32_t g_LocalDpid         = 0x51A794; // DPID of our local player
    constexpr uint32_t g_SessionLostFlag   = 0x47950C; // set by DPSYS_HOST (0x101) -> lobby shows HOST DISCONNECTED

    constexpr uint32_t CallDrainNetRx      = 0x41E485; // call 0x457890 inside the 3D sim frame (0x41E1A0)
    constexpr uint32_t DrainNetRx          = 0x457890; // drains the 128-slot sim ring buffer for g_LocalMachineId
    constexpr uint32_t g_SimRingRead       = 0x4F2DE8;
    constexpr uint32_t g_SimRingWrite      = 0x4F2DEC;
}

struct HookSite { uint32_t addr; uint8_t expect[5]; void* fn; const char* name; };

// ---------------------------------------------------------------------------------------------
// Protocol
// ---------------------------------------------------------------------------------------------
constexpr char     kMagic[8]      = { 'M','1','T','P','L','A','N','1' };
constexpr uint32_t kProtoVersion  = netproto::kProtoVersion;
constexpr uint32_t kMaxMission    = 64u << 10;
constexpr uint32_t kMaxBattle     = 8u << 10;
constexpr int      kMaxPlayers    = netproto::kMaxPlayers;      // host + 3 wingmen (tanks 2-4) + optional OPFOR, same as stock dwMaxPlayers
constexpr int      kNameLen       = netproto::kNameLen;
constexpr uint32_t kDpidBase      = 0x4D540000u;
constexpr uint32_t kMaxFrame      = 1u << 20;
constexpr size_t   kMaxOutBuffer  = 16u << 20;
constexpr DWORD    kPingIntervalMs   = 2000;
constexpr DWORD    kLivePingMs       = 1000;
constexpr DWORD    kTimeoutMs        = 60000;  // menus and mission loading, where a PC may not pump
constexpr DWORD    kClientSilentMs   = 12000;  // wingman gone quiet in battle: the AI takes the tank
constexpr DWORD    kHostSilentMs     = 20000;  // host gone quiet in battle: ends the session, so wait longer
constexpr DWORD    kDiscoverWindowMs = 1200;

using netproto::UDP_DISCOVER;
using netproto::UDP_OFFER;
using netproto::UdpHeader;
using netproto::UdpOffer;

#pragma pack(push, 1)
struct FrameHeader { uint32_t len; uint32_t kind; };
#pragma pack(pop)

enum TcpKind : uint32_t {
    T_HELLO = 1,       // C->H  u32 proto, char name[32], char build[24]
    T_WELCOME = 2,     // H->C  u32 yourDpid, u32 hostDpid, u32 n, n x {u32 dpid, char name[32]}
    T_REJECT = 3,      // H->C  u32 reason, char build[24]
    T_PLAYER_ADD = 4,  // H->C  u32 dpid, char name[32]
    T_PLAYER_DEL = 5,  // H->C  u32 dpid
    T_APP = 6,         // both  u32 from, u32 to, payload (stock DirectPlay message, msg[0] = type 0..10)
    T_PING = 7,        // both  u32 tick, u32 live (1 = sender is running the 3D battle)
    T_PONG = 8,        // both  echo of the ping
    T_BYE = 9,
    T_MISSION = 10,        // H->C  u32 transaction, opaque per-player payload
    T_MISSION_REPLY = 11,  // C->H  u32 transaction, u32 accepted
    T_FINAL_TANK = 13,     // C->H  u32 transaction, u32 status | (crew mask << 2)
    T_MISSION_CANCEL = 12, // H->C  u32 transaction
    T_SEAT_REQ = 14,       // C->H  u32 requestedTank (0=unseat, 2..4=tank)
    T_SEAT_STATE = 15,     // H->C  netproto::CampaignAdvert
    T_SEAT_DENY = 16,      // H->C  u32 requestedTank, u32 SeatDenyReason
    T_BATTLE = 17,         // both  u32 transaction, opaque battle note
};
enum RejectReason : uint32_t { REJ_FULL = 1, REJ_LOCKED = 2, REJ_VERSION = 3 };

// ---------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------
enum class Role { None, Host, Client };

struct Conn {
    SOCKET   s = INVALID_SOCKET;
    std::vector<uint8_t> in;
    std::vector<uint8_t> out;
    sockaddr_in addr{};
    uint32_t dpid = 0;
    char     name[kNameLen] = {};
    uint32_t mission = 0;
    bool     accepted = false;
    uint32_t finalTank = 0;
    bool     helloDone = false;
    bool     closing = false;   // flush then drop (after REJECT)
    bool     dead = false;
    DWORD    lastRecv = 0;
    DWORD    lastPing = 0;
    int      pingMs = -1;
    bool     live = false;      // peer says it is running the 3D battle
};

struct RosterEntry { uint32_t dpid; char name[kNameLen]; };

struct Event {
    enum Type { App, SysJoin, SysLeave, SysHostLost, Mission, MissionCancel, SeatReq, SeatDeny, Battle } type;
    uint32_t from = 0, to = 0, dpid = 0, transaction = 0;
    char name[kNameLen] = {};
    std::vector<uint8_t> data;
};

struct SessionOffer {
    sockaddr_in addr{};
    uint32_t sessionId = 0;
    int players = 0, maxPlayers = 0;
    bool locked = false;
    char name[kNameLen] = {};
    netproto::CampaignAdvert advert{};
};

bool        g_wsaUp = false;
Role        g_role = Role::None;
bool        g_locked = false;
bool      (*g_receiveMission)(const void*, uint32_t) = nullptr;
void      (*g_resetCampaign)() = nullptr;
void      (*g_receiveBattle)(uint32_t, const void*, uint32_t) = nullptr;
void      (*g_clientLeft)(uint32_t, const char*) = nullptr;
uint32_t  (*g_seatReq)(uint32_t, uint32_t) = nullptr;
void      (*g_seatDeny)(uint32_t, uint32_t) = nullptr;
netproto::CampaignAdvert g_advert{};
bool        g_autoJoinSet = false;
char        g_autoJoinAddr[128]{};
uint16_t    g_autoJoinPort = 0;
int         g_autoJoinTank = 0;
char        g_build[netproto::kBuildLen] = "";
void      (*g_notice)(const char*) = nullptr;
bool        g_sawOtherBuild = false;
uint32_t    g_nextMission = 0;
uint32_t    g_activeMission = 0;
bool        g_missionFailed = false;
bool        g_battleActive = false;
uint32_t    g_sessionId = 0;
char        g_sessionName[kNameLen] = {};
uint32_t    g_localDpid = 0;
uint32_t    g_hostDpid = 0;
uint32_t    g_nextDpid = 0;
SOCKET      g_listen = INVALID_SOCKET;
SOCKET      g_udp = INVALID_SOCKET;
Conn        g_hostConn;                 // client role: link to host
std::vector<Conn> g_clients;            // host role
std::vector<RosterEntry> g_netRoster;   // authoritative, updated on network events
std::vector<RosterEntry> g_gameRoster;  // what the game has been told (updated when SYS events dispatch)
std::deque<Event> g_events;
std::vector<SessionOffer> g_offers;
bool        g_inPump = false;
DWORD       g_lastDrainTick = 0;

uint64_t g_bytesSent = 0, g_bytesRecv = 0;
uint32_t g_msgsSent = 0, g_msgsRecv = 0;

// Snapshot published to game memory by DP_EnumPlayers (the stock wrapper semantics).
constexpr int kMaxSnap = 8;
uint32_t  g_snapDpid[kMaxSnap];
uint32_t* g_snapDpidPtr[kMaxSnap];
char      g_snapName[kMaxSnap][kNameLen];
char*     g_snapNamePtr[kMaxSnap];
int       g_snapCount = 0;

// Session list published by DP_EnumSessions.
char      g_sessName[16][48];
char*     g_sessNamePtr[16];

// Connection list published by DP_EnumConnections.
char      g_connNames[4][16] = { "LAN", "LAN", "LAN", "LAN" };
char*     g_connNamePtr[4] = { g_connNames[0], g_connNames[1], g_connNames[2], g_connNames[3] };

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------
void CopyName(char* dst, const char* src) {
    std::memset(dst, 0, kNameLen);
    if (src) std::strncpy(dst, src, kNameLen - 1);
}

// Names end up in fixed 1998 lobby buffers (e.g. 48 bytes at 0x46E558, "%s has joined" into 50):
// keep them to the length the stock name entry allows and printable.
constexpr size_t kGameNameMax = 15;
void SanitizeName(char* name) {
    name[kGameNameMax] = '\0';
    for (char* c = name; *c; ++c) {
        if (static_cast<unsigned char>(*c) < 0x20 || static_cast<unsigned char>(*c) > 0x7E) *c = '_';
    }
    if (!name[0]) std::strcpy(name, "PLAYER");
}

const char* AddrStr(const sockaddr_in& a) {
    static char buf[4][64];
    static int idx = 0;
    char* b = buf[idx++ & 3];
    const uint8_t* ip = reinterpret_cast<const uint8_t*>(&a.sin_addr.s_addr);
    std::snprintf(b, 64, "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], ntohs(a.sin_port));
    return b;
}

uint16_t NetPort() {
    int p = g_cfg.netPort;
    if (p < 1024 || p > 65535) p = 47710;
    return static_cast<uint16_t>(p);
}

bool EnsureWsa() {
    if (g_wsaUp) return true;
    WSADATA wd{};
    int rc = WSAStartup(MAKEWORD(2, 2), &wd);
    if (rc != 0) {
        LogPrintf("[NET] WSAStartup failed (%d)\n", rc);
        return false;
    }
    g_wsaUp = true;
    return true;
}

void SetNonBlocking(SOCKET s) {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
}

void SetTcpOpts(SOCKET s) {
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&one), sizeof(one));
    int buf = 512 * 1024;
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buf), sizeof(buf));
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buf), sizeof(buf));
}

void CloseSock(SOCKET& s) {
    if (s != INVALID_SOCKET) {
        closesocket(s);
        s = INVALID_SOCKET;
    }
}

uint32_t RandomU32() {
    LARGE_INTEGER q{};
    QueryPerformanceCounter(&q);
    uint32_t x = static_cast<uint32_t>(q.QuadPart) ^ (GetCurrentProcessId() << 16) ^ GetTickCount();
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x ? x : 0x1234567u;
}

void FlushOut(Conn& c) {
    while (!c.out.empty() && c.s != INVALID_SOCKET && !c.dead) {
        int n = send(c.s, reinterpret_cast<const char*>(c.out.data()), static_cast<int>(c.out.size()), 0);
        if (n > 0) {
            g_bytesSent += static_cast<uint64_t>(n);
            c.out.erase(c.out.begin(), c.out.begin() + n);
            continue;
        }
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK) break;
        LogPrintf("[NET] send to %s failed (%d)\n", AddrStr(c.addr), err);
        c.dead = true;
        break;
    }
}

void QueueFrame(Conn& c, uint32_t kind, const void* a, size_t alen, const void* b = nullptr, size_t blen = 0) {
    if (c.s == INVALID_SOCKET || c.dead) return;
    FrameHeader h{ static_cast<uint32_t>(alen + blen), kind };
    const uint8_t* hp = reinterpret_cast<const uint8_t*>(&h);
    c.out.insert(c.out.end(), hp, hp + sizeof(h));
    if (alen) c.out.insert(c.out.end(), static_cast<const uint8_t*>(a), static_cast<const uint8_t*>(a) + alen);
    if (blen) c.out.insert(c.out.end(), static_cast<const uint8_t*>(b), static_cast<const uint8_t*>(b) + blen);
    if (c.out.size() > kMaxOutBuffer) {
        LogPrintf("[NET] outbound backlog to %s exceeded %u MB - dropping link\n",
                  AddrStr(c.addr), static_cast<unsigned>(kMaxOutBuffer >> 20));
        c.dead = true;
        return;
    }
    FlushOut(c);
}

void Notice(const char* fmt, ...) {
    char text[200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    LogPrintf("[NET] %s\n", text);
    if (g_notice) g_notice(text);
}

bool SimLive() {
    return g_lastDrainTick && GetTickCount() - g_lastDrainTick < 1000;
}

// Keepalive. Entering or leaving the battle is reported at once, since it changes how long the
// other side waits before giving up on us.
void Ping(Conn& c, bool stateChanged) {
    const DWORD now = GetTickCount();
    const bool live = SimLive();
    if (!stateChanged && now - c.lastPing < (live ? kLivePingMs : kPingIntervalMs)) return;
    c.lastPing = now;
    const uint32_t msg[2] = { now, live ? 1u : 0u };
    QueueFrame(c, T_PING, msg, sizeof(msg));
}

bool LiveChanged() {
    static bool last = false;
    const bool live = SimLive(), changed = live != last;
    last = live;
    return changed;
}

void OnPing(Conn& c, const uint8_t* p, uint32_t len) {
    if (len < 8) return;
    uint32_t live = 0;
    std::memcpy(&live, p + 4, 4);
    c.live = live != 0;
    QueueFrame(c, T_PONG, p, len);
}

// Call after RecvInto, so anything that arrived while we were busy counts.
bool Silent(const Conn& c, DWORD battleMs) {
    return static_cast<int32_t>(GetTickCount() - c.lastRecv) > static_cast<int32_t>(c.live ? battleMs : kTimeoutMs);
}

void SendApp(Conn& c, uint32_t from, uint32_t to, const void* data, size_t len) {
    uint32_t hdr[2] = { from, to };
    QueueFrame(c, T_APP, hdr, sizeof(hdr), data, len);
    g_msgsSent++;
}

void PushLocalApp(uint32_t from, uint32_t to, const void* data, size_t len) {
    Event e;
    e.type = Event::App;
    e.from = from;
    e.to = to;
    e.data.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + len);
    g_events.push_back(std::move(e));
}

void PushSys(Event::Type t, uint32_t dpid, const char* name) {
    Event e;
    e.type = t;
    e.dpid = dpid;
    CopyName(e.name, name);
    g_events.push_back(std::move(e));
}

RosterEntry* FindRoster(std::vector<RosterEntry>& r, uint32_t dpid) {
    for (auto& e : r) if (e.dpid == dpid) return &e;
    return nullptr;
}

void RemoveRoster(std::vector<RosterEntry>& r, uint32_t dpid) {
    for (size_t i = 0; i < r.size(); ++i) {
        if (r[i].dpid == dpid) { r.erase(r.begin() + static_cast<long>(i)); return; }
    }
}

void PublishSnapshotPointers() {
    mem<uint32_t**>(naddr::g_PlayerDpidPtrs) = g_snapDpidPtr;
    mem<int>(naddr::g_PlayerCount)           = g_snapCount;
    mem<char**>(naddr::g_PlayerNames)        = g_snapNamePtr;
}

void TakeSnapshot() {
    g_snapCount = 0;
    for (const auto& r : g_gameRoster) {
        if (g_snapCount >= kMaxSnap) break;
        g_snapDpid[g_snapCount] = r.dpid;
        g_snapDpidPtr[g_snapCount] = &g_snapDpid[g_snapCount];
        std::memcpy(g_snapName[g_snapCount], r.name, kNameLen);
        g_snapNamePtr[g_snapCount] = g_snapName[g_snapCount];
        g_snapCount++;
    }
    PublishSnapshotPointers();
}

void ClearSnapshot() {
    g_snapCount = 0;
    PublishSnapshotPointers();
}

// ---------------------------------------------------------------------------------------------
// Session teardown
// ---------------------------------------------------------------------------------------------
void CloseConn(Conn& c, bool sayBye) {
    if (c.s != INVALID_SOCKET) {
        if (sayBye && !c.dead) {
            QueueFrame(c, T_BYE, nullptr, 0);
            FlushOut(c);
        }
        shutdown(c.s, SD_SEND);
        CloseSock(c.s);
    }
    c = Conn{};
}

void EndSession(const char* why) {
    // A disconnected client already reset at host loss, before the lobby calls Leave.
    bool reset = g_role == Role::Host || (g_role == Role::Client && g_hostConn.s != INVALID_SOCKET);
    if (g_role != Role::None) {
        LogPrintf("[NET] Session closed (%s), sent %llu B / %u msgs, received %llu B / %u msgs\n", why,
                  static_cast<unsigned long long>(g_bytesSent), g_msgsSent,
                  static_cast<unsigned long long>(g_bytesRecv), g_msgsRecv);
    }
    for (auto& c : g_clients) CloseConn(c, true);
    g_clients.clear();
    CloseConn(g_hostConn, true);
    CloseSock(g_listen);
    CloseSock(g_udp);
    g_role = Role::None;
    g_locked = false;
    g_netRoster.clear();
    g_gameRoster.clear();
    g_events.clear();
    g_localDpid = g_hostDpid = 0;
    ClearSnapshot();
    g_activeMission = g_nextMission = 0;
    g_missionFailed = false;
    g_battleActive = false;
    g_advert = {};
    if (reset && g_resetCampaign) g_resetCampaign();
}

// ---------------------------------------------------------------------------------------------
// Host routing
// ---------------------------------------------------------------------------------------------
Conn* FindClient(uint32_t dpid) {
    for (auto& c : g_clients) if (c.helloDone && !c.dead && c.dpid == dpid) return &c;
    return nullptr;
}

// DirectPlay semantics: idTo 0 (DPID_ALLPLAYERS) reaches everyone except the sender;
// a message addressed to the sender itself is delivered back to it.
void HostRoute(uint32_t from, uint32_t to, const uint8_t* data, size_t len) {
    if (to == 0) {
        uint32_t type = 0;
        if (len >= 4) std::memcpy(&type, data, 4);
        for (auto& c : g_clients) {
            if (type == 3 && g_battleActive && !c.accepted) continue; // in the lobby while we fight
            if (c.helloDone && !c.dead && c.dpid != from) SendApp(c, from, to, data, len);
        }
        if (from != g_hostDpid) PushLocalApp(from, to, data, len);
        return;
    }
    if (to == g_hostDpid) {
        PushLocalApp(from, to, data, len);
        return;
    }
    if (Conn* c = FindClient(to)) {
        SendApp(*c, from, to, data, len);
    }
}

void HostDropClient(Conn& c, const char* why) {
    if (c.helloDone) {
        if (g_activeMission && !g_battleActive) g_missionFailed = true;
        LogPrintf("[NET] Player \"%s\" (dpid %08X, %s) left: %s\n", c.name, c.dpid, AddrStr(c.addr), why);
        uint32_t dpid = c.dpid;
        char name[kNameLen];
        CopyName(name, c.name);
        RemoveRoster(g_netRoster, dpid);
        for (auto& o : g_clients) {
            if (&o != &c && o.helloDone && !o.dead) QueueFrame(o, T_PLAYER_DEL, &dpid, sizeof(dpid));
        }
        PushSys(Event::SysLeave, dpid, name);
    } else {
        LogPrintf("[NET] Connection from %s closed before joining: %s\n", AddrStr(c.addr), why);
    }
    CloseConn(c, false);
}

void QueueBattle(uint32_t from, const uint8_t* p, uint32_t len) {
    if (len <= 4 || len > 4 + kMaxBattle) return;
    Event e;
    e.type = Event::Battle;
    e.from = from;
    std::memcpy(&e.transaction, p, 4);
    e.data.assign(p + 4, p + len);
    g_events.push_back(std::move(e));
}

void HostHandleFrame(Conn& c, uint32_t kind, const uint8_t* p, uint32_t len) {
    switch (kind) {
        case T_BATTLE:
            if (c.accepted) QueueBattle(c.dpid, p, len);
            return;
        case T_FINAL_TANK: {
            uint32_t report[2];
            if (!c.accepted || !c.mission || c.finalTank || len!=sizeof report) return;
            std::memcpy(report,p,sizeof report);
            if (report[0]==c.mission && report[1]<64 && (report[1]&3)) c.finalTank=report[1];
            return;
        }
        case T_MISSION_REPLY: {
            uint32_t reply[2];
            if (!c.mission || c.accepted || len != sizeof(reply)) return;
            std::memcpy(reply, p, sizeof(reply));
            if (reply[0] != c.mission) return; // Late reply from a cancelled round.
            if (reply[1] == 1) c.accepted = true;
            else if (g_battleActive) c.mission = 0; // could not join, the battle goes on
            else g_missionFailed = true;
            return;
        }
        case T_HELLO: {
            if (c.helloDone || len < 4 + kNameLen) return;
            uint32_t proto = 0;
            std::memcpy(&proto, p, 4);
            char build[netproto::kBuildLen] = {};
            if (proto == kProtoVersion && len >= 4 + kNameLen + sizeof(build))
                std::memcpy(build, p + 4 + kNameLen, sizeof(build) - 1);
            char name[kNameLen];
            CopyName(name, reinterpret_cast<const char*>(p + 4));
            SanitizeName(name);
            uint32_t reason = 0;
            if (proto != kProtoVersion || std::strcmp(build, g_build) != 0) reason = REJ_VERSION;
            else if (g_locked && !(g_battleActive && netproto::CanJoinBattle(g_advert))) reason = REJ_LOCKED;
            else if (static_cast<int>(g_netRoster.size()) >= kMaxPlayers) reason = REJ_FULL;
            if (reason) {
                LogPrintf("[NET] Rejecting \"%s\" from %s (reason %u, proto %u, build %s)\n", name, AddrStr(c.addr),
                          reason, proto, build[0] ? build : "unknown");
                if (reason == REJ_VERSION)
                    Notice("%s tried to join with a different version (%s). You have %s.", name,
                           build[0] ? build : "unknown", g_build);
                QueueFrame(c, T_REJECT, &reason, sizeof(reason), g_build, sizeof(g_build));
                c.closing = true;
                return;
            }
            c.dpid = g_nextDpid++;
            CopyName(c.name, name);
            c.helloDone = true;

            RosterEntry re{};
            re.dpid = c.dpid;
            CopyName(re.name, name);
            g_netRoster.push_back(re);

            std::vector<uint8_t> w;
            uint32_t head[3] = { c.dpid, g_hostDpid, static_cast<uint32_t>(g_netRoster.size()) };
            w.insert(w.end(), reinterpret_cast<uint8_t*>(head), reinterpret_cast<uint8_t*>(head) + sizeof(head));
            for (const auto& r : g_netRoster) {
                w.insert(w.end(), reinterpret_cast<const uint8_t*>(&r.dpid), reinterpret_cast<const uint8_t*>(&r.dpid) + 4);
                w.insert(w.end(), reinterpret_cast<const uint8_t*>(r.name), reinterpret_cast<const uint8_t*>(r.name) + kNameLen);
            }
            QueueFrame(c, T_WELCOME, w.data(), w.size());
            QueueFrame(c, T_SEAT_STATE, &g_advert, sizeof(g_advert));

            uint8_t add[4 + kNameLen];
            std::memcpy(add, &re.dpid, 4);
            std::memcpy(add + 4, re.name, kNameLen);
            for (auto& o : g_clients) {
                if (&o != &c && o.helloDone && !o.dead) QueueFrame(o, T_PLAYER_ADD, add, sizeof(add));
            }
            PushSys(Event::SysJoin, c.dpid, name);
            LogPrintf("[NET] Player \"%s\" joined from %s as dpid %08X (%d/%d)\n",
                      name, AddrStr(c.addr), c.dpid, static_cast<int>(g_netRoster.size()), kMaxPlayers);
            return;
        }
        case T_APP: {
            if (!c.helloDone || len < 8) return;
            uint32_t to = 0;
            std::memcpy(&to, p + 4, 4);
            g_msgsRecv++;
            HostRoute(c.dpid, to, p + 8, len - 8);
            return;
        }
        case T_PING:
            OnPing(c, p, len);
            return;
        case T_PONG:
            if (len >= 4) {
                uint32_t t = 0;
                std::memcpy(&t, p, 4);
                c.pingMs = static_cast<int>(GetTickCount() - t);
            }
            return;
        case T_SEAT_REQ: {
            if (!c.helloDone || len != 4) return;
            uint32_t tank = 0;
            std::memcpy(&tank, p, 4);
            Event e;
            e.type = Event::SeatReq;
            e.dpid = c.dpid;
            e.transaction = tank;
            g_events.push_back(std::move(e));
            return;
        }
        case T_BYE:
            c.dead = true;
            return;
        default:
            return;
    }
}

void ClientHandleFrame(uint32_t kind, const uint8_t* p, uint32_t len) {
    switch (kind) {
        case T_BATTLE:
            QueueBattle(g_hostDpid, p, len);
            return;
        case T_MISSION:
        case T_MISSION_CANCEL: {
            if (kind == T_MISSION ? (len <= 4 || len > 4 + kMaxMission) : len != 4) return;
            Event e;
            e.type = kind == T_MISSION ? Event::Mission : Event::MissionCancel;
            std::memcpy(&e.transaction, p, 4);
            if (!e.transaction) return;
            e.data.assign(p + 4, p + len);
            g_events.push_back(std::move(e));
            return;
        }
        case T_PLAYER_ADD: {
            if (len < 4 + kNameLen) return;
            RosterEntry re{};
            std::memcpy(&re.dpid, p, 4);
            CopyName(re.name, reinterpret_cast<const char*>(p + 4));
            SanitizeName(re.name);
            if (!FindRoster(g_netRoster, re.dpid)) g_netRoster.push_back(re);
            PushSys(Event::SysJoin, re.dpid, re.name);
            LogPrintf("[NET] Player \"%s\" (dpid %08X) joined the session\n", re.name, re.dpid);
            return;
        }
        case T_PLAYER_DEL: {
            if (len < 4) return;
            uint32_t dpid = 0;
            std::memcpy(&dpid, p, 4);
            char name[kNameLen] = {};
            if (RosterEntry* r = FindRoster(g_netRoster, dpid)) CopyName(name, r->name);
            RemoveRoster(g_netRoster, dpid);
            PushSys(Event::SysLeave, dpid, name);
            LogPrintf("[NET] Player \"%s\" (dpid %08X) left the session\n", name, dpid);
            return;
        }
        case T_APP: {
            if (len < 8) return;
            uint32_t from = 0, to = 0;
            std::memcpy(&from, p, 4);
            std::memcpy(&to, p + 4, 4);
            g_msgsRecv++;
            PushLocalApp(from, to, p + 8, len - 8);
            return;
        }
        case T_PING:
            OnPing(g_hostConn, p, len);
            return;
        case T_PONG:
            if (len >= 4) {
                uint32_t t = 0;
                std::memcpy(&t, p, 4);
                g_hostConn.pingMs = static_cast<int>(GetTickCount() - t);
            }
            return;
        case T_SEAT_STATE:
            if (len == sizeof(g_advert)) std::memcpy(&g_advert, p, sizeof(g_advert));
            return;
        case T_SEAT_DENY: {
            if (len != 8) return;
            Event e;
            e.type = Event::SeatDeny;
            std::memcpy(&e.dpid, p, 4);        // requested tank
            std::memcpy(&e.transaction, p + 4, 4); // deny reason
            g_events.push_back(std::move(e));
            return;
        }
        case T_BYE:
            g_hostConn.dead = true;
            return;
        default:
            return;
    }
}

// Reads whatever is available. Returns false if the link died.
bool RecvInto(Conn& c) {
    if (c.s == INVALID_SOCKET || c.dead) return false;
    uint8_t buf[16384];
    for (;;) {
        int n = recv(c.s, reinterpret_cast<char*>(buf), sizeof(buf), 0);
        if (n > 0) {
            c.in.insert(c.in.end(), buf, buf + n);
            g_bytesRecv += static_cast<uint64_t>(n);
            c.lastRecv = GetTickCount();
            continue;
        }
        if (n == 0) { c.dead = true; return false; }
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK) return true;
        c.dead = true;
        return false;
    }
}

// Pops one complete frame from c.in. Returns false when no complete frame is buffered.
bool PopFrame(Conn& c, uint32_t& kind, std::vector<uint8_t>& payload) {
    if (c.in.size() < sizeof(FrameHeader)) return false;
    FrameHeader h;
    std::memcpy(&h, c.in.data(), sizeof(h));
    if (h.len > kMaxFrame) {
        LogPrintf("[NET] Oversized frame (%u bytes) from %s - dropping link\n", h.len, AddrStr(c.addr));
        c.dead = true;
        return false;
    }
    if (c.in.size() < sizeof(FrameHeader) + h.len) return false;
    kind = h.kind;
    payload.assign(c.in.begin() + sizeof(FrameHeader), c.in.begin() + sizeof(FrameHeader) + h.len);
    c.in.erase(c.in.begin(), c.in.begin() + sizeof(FrameHeader) + h.len);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Discovery
// ---------------------------------------------------------------------------------------------
void HostAnswerDiscovery() {
    if (g_udp == INVALID_SOCKET) return;
    for (;;) {
        uint8_t buf[512];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(g_udp, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                         reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n < 0) break;
        if (n < static_cast<int>(sizeof(UdpHeader))) continue;
        UdpHeader h;
        std::memcpy(&h, buf, sizeof(h));
        if (std::memcmp(h.magic, kMagic, sizeof(kMagic)) != 0 || h.kind != UDP_DISCOVER) continue;

        UdpOffer o{};
        std::memcpy(o.h.magic, kMagic, sizeof(kMagic));
        o.h.proto = kProtoVersion;
        o.h.kind = UDP_OFFER;
        o.h.nonce = h.nonce;
        o.sessionId = g_sessionId;
        o.tcpPort = NetPort();
        o.players = static_cast<uint8_t>(g_netRoster.size());
        o.maxPlayers = kMaxPlayers;
        o.locked = g_locked ? 1 : 0;
        CopyName(o.name, g_sessionName);
        o.advert = g_advert;
        std::memcpy(o.build, g_build, sizeof(o.build));
        sendto(g_udp, reinterpret_cast<const char*>(&o), sizeof(o), 0,
               reinterpret_cast<const sockaddr*>(&from), sizeof(from));
    }
}

void AddTarget(std::vector<sockaddr_in>& v, uint32_t ipNetOrder, uint16_t port) {
    for (const auto& a : v) if (a.sin_addr.s_addr == ipNetOrder) return;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = ipNetOrder;
    v.push_back(a);
}

bool loopbackOnly() {
#ifdef NETLAN_TEST
    return true;
#else
    return campaign_worker::active();
#endif
}

std::vector<sockaddr_in> DiscoveryTargets() {
    std::vector<sockaddr_in> t;
    uint16_t port = NetPort();
    AddTarget(t, htonl(INADDR_LOOPBACK), port);
    if (loopbackOnly()) return t;
    AddTarget(t, htonl(INADDR_BROADCAST), port);

    // Directed subnet broadcasts for every IPv4 adapter (limited broadcast only leaves via one NIC).
    ULONG size = 0;
    if (GetAdaptersInfo(nullptr, &size) == ERROR_BUFFER_OVERFLOW && size > 0) {
        std::vector<uint8_t> mem(size);
        auto* info = reinterpret_cast<IP_ADAPTER_INFO*>(mem.data());
        if (GetAdaptersInfo(info, &size) == NO_ERROR) {
            for (auto* a = info; a; a = a->Next) {
                for (IP_ADDR_STRING* ip = &a->IpAddressList; ip; ip = ip->Next) {
                    uint32_t addrv = inet_addr(ip->IpAddress.String);
                    uint32_t mask = inet_addr(ip->IpMask.String);
                    if (addrv == 0 || addrv == INADDR_NONE || mask == 0) continue;
                    AddTarget(t, (addrv & mask) | ~mask, port);
                }
            }
        }
    }

    // Optional auto-join target set by launcher (always probed first, even over VPNs/subnets)
    if (g_autoJoinSet && g_autoJoinAddr[0]) {
        uint16_t p = g_autoJoinPort ? g_autoJoinPort : port;
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(g_autoJoinAddr, nullptr, &hints, &res) == 0 && res) {
            auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
            AddTarget(t, sin->sin_addr.s_addr, p);
            freeaddrinfo(res);
        }
    }
    // Optional direct addresses (VPN / routed subnets): NetJoinAddress = host1, host2:port, ...
    std::string list = g_cfg.netJoinAddress;
    size_t pos = 0;
    while (pos < list.size()) {
        size_t end = list.find_first_of(",; ", pos);
        if (end == std::string::npos) end = list.size();
        std::string item = list.substr(pos, end - pos);
        pos = end + 1;
        if (item.empty()) continue;
        uint16_t p = port;
        size_t colon = item.find(':');
        if (colon != std::string::npos) {
            int v = std::atoi(item.c_str() + colon + 1);
            if (v > 0 && v < 65536) p = static_cast<uint16_t>(v);
            item.resize(colon);
        }
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (getaddrinfo(item.c_str(), nullptr, &hints, &res) == 0 && res) {
            auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(p);
            a.sin_addr = sin->sin_addr;
            t.push_back(a);
            freeaddrinfo(res);
        } else {
            LogPrintf("[NET] NetJoinAddress entry \"%s\" did not resolve\n", item.c_str());
        }
    }
    return t;
}

int Discover() {
    g_offers.clear();
    g_sawOtherBuild = false;
    std::vector<uint32_t> otherBuilds;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        LogPrintf("[NET] discovery socket failed (%d)\n", WSAGetLastError());
        return 0;
    }
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof(one));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(loopbackOnly() ? INADDR_LOOPBACK : INADDR_ANY);
    local.sin_port = 0;
    bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local));
    SetNonBlocking(s);

    UdpHeader req{};
    std::memcpy(req.magic, kMagic, sizeof(kMagic));
    req.proto = kProtoVersion;
    req.kind = UDP_DISCOVER;
    req.nonce = RandomU32();

    std::vector<sockaddr_in> targets = DiscoveryTargets();
    DWORD start = GetTickCount();
    DWORD lastSend = 0;
    int sends = 0;
    while (GetTickCount() - start < kDiscoverWindowMs) {
        if (sends < 3 && (sends == 0 || GetTickCount() - lastSend >= 350)) {
            for (const auto& t : targets) {
                sendto(s, reinterpret_cast<const char*>(&req), sizeof(req), 0,
                       reinterpret_cast<const sockaddr*>(&t), sizeof(t));
            }
            lastSend = GetTickCount();
            sends++;
        }
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s, &rs);
        timeval tv{ 0, 50000 };
        if (select(0, &rs, nullptr, nullptr, &tv) <= 0) continue;
        for (;;) {
            uint8_t buf[512];
            sockaddr_in from{};
            int fl = sizeof(from);
            int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n < 0) break;
            UdpOffer o;
            if (!netproto::ParseOffer(buf, n, req.nonce, o)) continue;
            bool dup = false;
            for (const auto& e : g_offers) if (e.sessionId == o.sessionId) dup = true;
            if (dup) continue;
            SessionOffer so;
            so.addr = from;
            so.addr.sin_port = htons(o.tcpPort);
            so.sessionId = o.sessionId;
            so.players = o.players;
            so.maxPlayers = o.maxPlayers;
            so.locked = o.locked != 0;
            CopyName(so.name, o.name);
            SanitizeName(so.name);
            so.advert = o.advert;
            if (!netproto::SameBuild(o, g_build)) {
                bool told = false;
                for (uint32_t id : otherBuilds) told |= id == o.sessionId;
                if (told) continue;
                otherBuilds.push_back(o.sessionId);
                g_sawOtherBuild = true;
                Notice("%s at %s runs a different version (%s). You have %s. Install the same one on both PCs.",
                       so.name, AddrStr(so.addr), o.build, g_build);
                continue;
            }
            LogPrintf("[NET] Found session \"%s\" at %s (%d/%d players%s)\n", so.name, AddrStr(so.addr),
                      so.players, so.maxPlayers, so.locked ? ", in battle" : "");
            g_offers.push_back(so);
        }
    }
    closesocket(s);

    // Stock EnumSessions used DPENUMSESSIONS_AVAILABLE: only joinable sessions are listed.
    std::vector<SessionOffer> avail;
    for (const auto& o : g_offers) {
        if ((!o.locked || netproto::CanJoinBattle(o.advert)) && o.players < o.maxPlayers) avail.push_back(o);
    }
    g_offers.swap(avail);
    if (g_offers.size() > 16) g_offers.resize(16);
    return static_cast<int>(g_offers.size());
}

// ---------------------------------------------------------------------------------------------
// Pump
// ---------------------------------------------------------------------------------------------
void HostIo() {
    // New connections
    if (g_listen != INVALID_SOCKET) {
        for (;;) {
            sockaddr_in a{};
            int al = sizeof(a);
            SOCKET s = accept(g_listen, reinterpret_cast<sockaddr*>(&a), &al);
            if (s == INVALID_SOCKET) break;
            SetNonBlocking(s);
            SetTcpOpts(s);
            Conn c;
            c.s = s;
            c.addr = a;
            c.lastRecv = c.lastPing = GetTickCount();
            g_clients.push_back(std::move(c));
            LogPrintf("[NET] Incoming connection from %s\n", AddrStr(a));
        }
    }
    HostAnswerDiscovery();

    const bool liveChanged = LiveChanged();
    std::vector<uint8_t> payload;
    for (size_t i = 0; i < g_clients.size(); ++i) {
        Conn& c = g_clients[i];
        RecvInto(c);
        uint32_t kind = 0;
        while (!c.dead && !c.closing && PopFrame(c, kind, payload)) {
            HostHandleFrame(g_clients[i], kind, payload.data(), static_cast<uint32_t>(payload.size()));
        }
        Conn& cc = g_clients[i];
        if (!cc.dead && cc.helloDone) Ping(cc, liveChanged);
        FlushOut(cc);
        if (!cc.dead && Silent(cc, kClientSilentMs)) {
            LogPrintf("[NET] %s timed out after %lu ms%s\n", AddrStr(cc.addr), GetTickCount() - cc.lastRecv,
                      cc.live ? " in battle" : "");
            cc.dead = true;
        }
    }
    for (size_t i = 0; i < g_clients.size();) {
        Conn& c = g_clients[i];
        if (c.dead || (c.closing && c.out.empty())) {
            HostDropClient(c, c.dead ? "connection lost" : "rejected");
            g_clients.erase(g_clients.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
}

void ClientIo() {
    Conn& c = g_hostConn;
    if (c.s == INVALID_SOCKET) return;
    RecvInto(c);
    uint32_t kind = 0;
    std::vector<uint8_t> payload;
    while (!c.dead && PopFrame(c, kind, payload)) {
        ClientHandleFrame(kind, payload.data(), static_cast<uint32_t>(payload.size()));
    }
    const bool liveChanged = LiveChanged();
    if (!c.dead) Ping(c, liveChanged);
    FlushOut(c);
    if (!c.dead && Silent(c, kHostSilentMs)) {
        LogPrintf("[NET] Host timed out\n");
        c.dead = true;
    }
    if (c.dead) {
        LogPrintf("[NET] Lost connection to host %s\n", AddrStr(c.addr));
        CloseConn(c, false);
        // Stock behaviour: DirectPlay migrated the host and sent DPSYS_HOST, which the lobby
        // treats as "HOST DISCONNECTED, SESSION ABORTED".
        PushSys(Event::SysHostLost, g_hostDpid, "");
        if (g_resetCampaign) g_resetCampaign();
    }
}

bool SimRingFull() {
    uint32_t r = mem<uint32_t>(naddr::g_SimRingRead);
    uint32_t w = mem<uint32_t>(naddr::g_SimRingWrite);
    return ((w + 1) & 0x7F) == r;
}

using DispatchFn = void(__cdecl*)(const void* msg, uint32_t len, uint32_t from, uint32_t to);

void DispatchEvents() {
    // While the 3D sim is draining, hold sim packets (type 3) rather than letting the stock
    // ring buffer overwrite unprocessed slots; they are delivered on the next frame.
    bool simActive = (GetTickCount() - g_lastDrainTick) < 1000;
    auto app = reinterpret_cast<DispatchFn>(naddr::DP_AppMsgDispatch);
    auto sys = reinterpret_cast<DispatchFn>(naddr::DP_SysMsgDispatch);

    int budget = 4096;
    while (!g_events.empty() && budget-- > 0) {
        Event& front = g_events.front();
        if (front.type == Event::App && simActive && front.data.size() >= 4) {
            uint32_t t = 0;
            std::memcpy(&t, front.data.data(), 4);
            if (t == 3 && SimRingFull()) break;
        }
        Event e = std::move(front);
        g_events.pop_front();

        switch (e.type) {
            case Event::Mission: {
                if (g_hostConn.s == INVALID_SOCKET || g_hostConn.mission) break;
                g_hostConn.mission = e.transaction;
                bool ok = g_receiveMission && g_receiveMission(e.data.data(), static_cast<uint32_t>(e.data.size()));
                // The callback can leave the session.
                if (g_hostConn.mission == e.transaction) {
                    uint32_t reply[] = { e.transaction, ok ? 1u : 0u };
                    QueueFrame(g_hostConn, T_MISSION_REPLY, reply, sizeof(reply));
                }
                break;
            }
            case Event::Battle: // a note from an earlier mission is stale
                // 0 is from the host to everyone in the session, in a battle or not.
                if (g_receiveBattle && (e.transaction ? e.transaction == (g_role == Role::Host ? g_activeMission : g_hostConn.mission)
                                                      : g_role == Role::Client))
                    g_receiveBattle(e.from, e.data.data(), static_cast<uint32_t>(e.data.size()));
                break;
            case Event::MissionCancel:
                if (g_hostConn.mission == e.transaction) {
                    g_hostConn.mission = 0;
                    if (g_resetCampaign) g_resetCampaign();
                }
                break;
            case Event::App:
                if (e.data.size() >= 4) {
                    app(e.data.data(), static_cast<uint32_t>(e.data.size()), e.from, e.to);
                }
                break;
            case Event::SysJoin: {
                if (!FindRoster(g_gameRoster, e.dpid)) {
                    RosterEntry re{};
                    re.dpid = e.dpid;
                    CopyName(re.name, e.name);
                    g_gameRoster.push_back(re);
                }
                // DPMSG_CREATEPLAYERORGROUP: type, playerType, dpId, currentPlayers, lpData, dwDataSize,
                // DPNAME{dwSize, dwFlags, lpszShortNameA, lpszLongNameA}, ...
                uint32_t msg[16] = {};
                msg[0] = 3;
                msg[1] = 1;
                msg[2] = e.dpid;
                msg[3] = static_cast<uint32_t>(g_gameRoster.size());
                msg[6] = 0x10;
                msg[8] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(e.name));
                msg[9] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(e.name));
                sys(msg, sizeof(msg), 0, g_localDpid);
                break;
            }
            case Event::SysLeave: {
                if (g_role == Role::Host && g_clientLeft) g_clientLeft(e.dpid, e.name);
                RemoveRoster(g_gameRoster, e.dpid);
                uint32_t msg[16] = {};
                msg[0] = 5;
                msg[1] = 1;
                msg[2] = e.dpid;
                sys(msg, sizeof(msg), 0, g_localDpid);
                break;
            }
            case Event::SysHostLost: {
                uint32_t msg[4] = { 0x101, 0, 0, 0 };
                sys(msg, sizeof(msg), 0, g_localDpid);
                break;
            }
            case Event::SeatReq: {
                if (g_role != Role::Host) break;
                uint32_t reason = g_seatReq ? g_seatReq(e.dpid, e.transaction) : netproto::DENY_UNAVAIL;
                if (reason != 0) {
                    if (Conn* c = FindClient(e.dpid)) {
                        uint32_t deny[2] = { e.transaction, reason };
                        QueueFrame(*c, T_SEAT_DENY, deny, sizeof(deny));
                        FlushOut(*c);
                    }
                }
                break;
            }
            case Event::SeatDeny:
                if (g_role == Role::Client && g_seatDeny) g_seatDeny(e.dpid, e.transaction);
                break;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// DirectPlay wrapper replacements (all __cdecl, same contracts as the stock wrappers)
// ---------------------------------------------------------------------------------------------
int __cdecl Net_Init() {
    return EnsureWsa() ? 0 : static_cast<int>(0x80004005);
}

void __cdecl Net_Close() {}

int __cdecl Net_StartRecvThread() { return 1; }
int __cdecl Net_StopRecvThread() { return 0; }

int __cdecl Net_EnumConnections(int* count, char*** names) {
    if (count) *count = 4;
    if (names) *names = g_connNamePtr;
    return 0;
}

// The stock game passes its menu index (0=IPX, 1=TCP/IP, 2=Modem, 3=Serial) straight to
// EnumConnections order, which broke on modern Windows. Every choice now selects the LAN transport.
int __cdecl Net_InitConnection(uint32_t idx) {
    LogPrintf("[NET] Connection type %u selected -> native LAN (TCP/UDP port %u)\n", idx, NetPort());
    return 0;
}

int __cdecl Net_GetCaps() { return 0; }

int __cdecl Net_EnumSessions(int* count, char*** names) {
    if (!EnsureWsa()) {
        if (count) *count = 0;
        return static_cast<int>(0x80004005);
    }
    int n = Discover();
    for (int i = 0; i < n; ++i) {
        // The join screen copies each entry into a ~48-byte buffer (0x479108) and upper-cases it.
        std::snprintf(g_sessName[i], sizeof(g_sessName[i]), "%.20s (%d/%d)%s",
                      g_offers[static_cast<size_t>(i)].name,
                      g_offers[static_cast<size_t>(i)].players,
                      g_offers[static_cast<size_t>(i)].maxPlayers,
                      g_offers[static_cast<size_t>(i)].locked ? " IN BATTLE" : "");
        g_sessNamePtr[i] = g_sessName[i];
    }
    if (count) *count = n;
    if (names) *names = g_sessNamePtr;
    LogPrintf("[NET] EnumSessions: %d joinable session(s)\n", n);
    return 0;
}

char* __cdecl Net_GetPlayerName(uint32_t dpid) {
    for (int i = 0; i < g_snapCount; ++i) {
        if (g_snapDpid[i] == dpid) return g_snapName[i];
    }
    return nullptr;
}

int __cdecl Net_GetPlayerIndex(uint32_t dpid) {
    for (int i = 0; i < g_snapCount; ++i) {
        if (g_snapDpid[i] == dpid) return i;
    }
    return -1;
}

int __cdecl Net_EnumPlayers(int /*sessIdx*/, int* count, char*** names) {
    TakeSnapshot();
    if (count) *count = g_snapCount;
    if (names) *names = g_snapNamePtr;
    return 0;
}

void __cdecl Net_LeaveSession() {
    EndSession("left session");
}

int __cdecl Net_HostSession(const char* sessionName, const char* playerName) {
    if (!EnsureWsa()) return static_cast<int>(0x80004005);
    EndSession("re-host");

    uint16_t port = NetPort();
    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    g_udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_listen == INVALID_SOCKET || g_udp == INVALID_SOCKET) {
        LogPrintf("[NET] Host: socket() failed (%d)\n", WSAGetLastError());
        EndSession("socket failure");
        return static_cast<int>(0x80004005);
    }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(loopbackOnly() ? INADDR_LOOPBACK : INADDR_ANY);
    a.sin_port = htons(port);
    int excl = 1;
    setsockopt(g_listen, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&excl), sizeof(excl));
    if (bind(g_listen, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || listen(g_listen, 8) != 0) {
        LogPrintf("[NET] Host: cannot listen on TCP %u (%d) - is another host running on this PC?\n",
                  port, WSAGetLastError());
        CloseSock(g_listen);
        CloseSock(g_udp);
        return static_cast<int>(0x80004005);
    }
    if (bind(g_udp, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        LogPrintf("[NET] Host: UDP discovery port %u unavailable (%d) - clients will not find this session\n",
                  port, WSAGetLastError());
        CloseSock(g_udp);
    }
    SetNonBlocking(g_listen);
    if (g_udp != INVALID_SOCKET) SetNonBlocking(g_udp);

    g_role = Role::Host;
    g_locked = false;
    g_sessionId = RandomU32();
    CopyName(g_sessionName, (sessionName && sessionName[0]) ? sessionName : "M1TP2");
    g_bytesSent = g_bytesRecv = 0;
    g_msgsSent = g_msgsRecv = 0;
    g_nextDpid = kDpidBase + 1;
    g_hostDpid = g_localDpid = g_nextDpid++;
    RosterEntry self{};
    self.dpid = g_localDpid;
    const char* effName = (g_cfg.netPlayerName[0] && !loopbackOnly()) ? g_cfg.netPlayerName
                        : (playerName && playerName[0] ? playerName : "HOST");
    CopyName(self.name, effName);
    SanitizeName(self.name);
    g_netRoster.push_back(self);
    g_gameRoster.push_back(self);
    ClearSnapshot();
    mem<uint32_t>(naddr::g_LocalDpid) = g_localDpid;

    LogPrintf("[NET] Hosting \"%s\" as \"%s\" (dpid %08X) on TCP/UDP port %u, session %08X\n",
              g_sessionName, self.name, g_localDpid, port, g_sessionId);
    return 0;
}

static int JoinOfferImpl(const SessionOffer& offer, const char* playerName) {
    EndSession("re-join");

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return static_cast<int>(0x80004005);
    SetNonBlocking(s);
    SetTcpOpts(s);
    connect(s, reinterpret_cast<const sockaddr*>(&offer.addr), sizeof(offer.addr));
    fd_set ws, es;
    FD_ZERO(&ws); FD_SET(s, &ws);
    FD_ZERO(&es); FD_SET(s, &es);
    timeval tv{ 4, 0 };
    if (select(0, nullptr, &ws, &es, &tv) <= 0 || FD_ISSET(s, &es)) {
        LogPrintf("[NET] Join: could not connect to %s\n", AddrStr(offer.addr));
        closesocket(s);
        return static_cast<int>(0x80004005);
    }

    g_hostConn = Conn{};
    g_hostConn.s = s;
    g_hostConn.addr = offer.addr;
    g_hostConn.lastRecv = g_hostConn.lastPing = GetTickCount();

    uint8_t hello[4 + kNameLen + netproto::kBuildLen] = {};
    uint32_t proto = kProtoVersion;
    std::memcpy(hello, &proto, 4);
    const char* effName = (g_cfg.netPlayerName[0] && !loopbackOnly()) ? g_cfg.netPlayerName
                        : (playerName && playerName[0] ? playerName : "PLAYER");
    CopyName(reinterpret_cast<char*>(hello + 4), effName);
    std::memcpy(hello + 4 + kNameLen, g_build, sizeof(g_build));
    QueueFrame(g_hostConn, T_HELLO, hello, sizeof(hello));

    DWORD start = GetTickCount();
    std::vector<uint8_t> payload;
    while (GetTickCount() - start < 6000) {
        FlushOut(g_hostConn);
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s, &rs);
        timeval t2{ 0, 100000 };
        select(0, &rs, nullptr, nullptr, &t2);
        // A refusal and the close that follows it can arrive together: read the frame first.
        RecvInto(g_hostConn);
        uint32_t kind = 0;
        if (!PopFrame(g_hostConn, kind, payload)) {
            if (g_hostConn.dead) break;
            continue;
        }
        if (kind == T_REJECT) {
            uint32_t reason = 0;
            if (payload.size() >= 4) std::memcpy(&reason, payload.data(), 4);
            LogPrintf("[NET] Join: host %s rejected us (reason %u: %s)\n", AddrStr(offer.addr), reason,
                      reason == REJ_FULL ? "session full" : reason == REJ_LOCKED ? "battle in progress" :
                      reason == REJ_VERSION ? "version mismatch" : "unknown");
            if (reason == REJ_VERSION) {
                char build[netproto::kBuildLen] = {};
                if (payload.size() >= 4 + sizeof(build)) std::memcpy(build, payload.data() + 4, sizeof(build) - 1);
                Notice("The host runs a different version (%s). You have %s. Install the same one on both PCs.",
                       build[0] ? build : "unknown", g_build);
            } else if (reason == REJ_FULL) {
                Notice("That session is full.");
            } else if (reason == REJ_LOCKED) {
                Notice("The host is in battle and no tank is free. Try again in a moment, or after the debrief.");
            }
            CloseConn(g_hostConn, false);
            return static_cast<int>(0x80004005);
        }
        if (kind == T_SEAT_STATE && payload.size() == sizeof(g_advert)) {
            std::memcpy(&g_advert, payload.data(), sizeof(g_advert));
            continue;
        }
        if (kind != T_WELCOME || payload.size() < 12) continue;

        uint32_t head[3];
        std::memcpy(head, payload.data(), sizeof(head));
        g_role = Role::Client;
        g_localDpid = head[0];
        g_hostDpid = head[1];
        CopyName(g_sessionName, offer.name);
        g_sessionId = offer.sessionId;
        g_advert = offer.advert;
        g_bytesSent = g_bytesRecv = 0;
        g_msgsSent = g_msgsRecv = 0;
        size_t off = 12;
        for (uint32_t i = 0; i < head[2] && off + 4 + kNameLen <= payload.size(); ++i) {
            RosterEntry re{};
            std::memcpy(&re.dpid, payload.data() + off, 4);
            CopyName(re.name, reinterpret_cast<const char*>(payload.data() + off + 4));
            SanitizeName(re.name);
            g_netRoster.push_back(re);
            off += 4 + kNameLen;
        }
        g_gameRoster = g_netRoster;
        ClearSnapshot();
        mem<uint32_t>(naddr::g_LocalDpid) = g_localDpid;
        LogPrintf("[NET] Joined \"%s\" at %s as dpid %08X (%u players)\n",
                  g_sessionName, AddrStr(offer.addr), g_localDpid, head[2]);
        return 0;
    }
    LogPrintf("[NET] Join: no answer from %s\n", AddrStr(offer.addr));
    CloseConn(g_hostConn, false);
    return static_cast<int>(0x80004005);
}

int __cdecl Net_JoinSession(uint32_t idx, const char* playerName) {
    if (!EnsureWsa()) return static_cast<int>(0x80004005);
    if (idx >= g_offers.size()) return static_cast<int>(0x80070057);
    return JoinOfferImpl(g_offers[idx], playerName);
}

int __cdecl Net_LockSession() {
    if (g_role == Role::Host && !g_locked) LogPrintf("[NET] Session locked (battle starting)\n");
    if (g_role == Role::Host) g_locked = true;
    return 0;
}

int __cdecl Net_UnlockSession() {
    if (g_role == Role::Host && g_locked) LogPrintf("[NET] Session unlocked (back in lobby)\n");
    if (g_role == Role::Host) g_locked = false;
    return 0;
}

int __cdecl Net_Send(int idx, uint32_t /*flags*/, const void* data, int len) {
    if (g_role == Role::None) return static_cast<int>(0x80004005);
    if (idx != -1 && (idx < 0 || idx >= g_snapCount)) return static_cast<int>(0x80070057);
    if (!data || len <= 0) return static_cast<int>(0x80070057);
    uint32_t to = (idx == -1) ? 0u : g_snapDpid[idx];
    const auto* p = static_cast<const uint8_t*>(data);
    size_t n = static_cast<size_t>(len);

    if (to != 0 && to == g_localDpid) {
        PushLocalApp(g_localDpid, to, p, n);
        return 0;
    }
    if (g_role == Role::Host) {
        HostRoute(g_localDpid, to, p, n);
    } else {
        if (g_hostConn.s == INVALID_SOCKET) return static_cast<int>(0x80004005);
        SendApp(g_hostConn, g_localDpid, to, p, n);
    }
    return 0;
}

void __cdecl Net_Shutdown() {
    EndSession("game shutdown");
    if (g_wsaUp) {
        WSACleanup();
        g_wsaUp = false;
    }
}

// Periodic MP state resync: each simulated object schedules its next full/delta broadcast at
// obj+0x14C = now + 800 + rand(800) ticks (8-16 s, sized for 28.8k modems). Control/fire events
// already force an immediate resync; this only tightens the background correction for LAN.
void ApplySyncIntervalPatch() {
    int secs = g_cfg.netSyncInterval;
    if (secs <= 0) return;
    if (secs > 8) secs = 8;
    const uint32_t base = static_cast<uint32_t>(secs) * 75;  // 0.75 s * N
    const uint32_t rnd  = static_cast<uint32_t>(secs) * 50;  // + rand(0.5 s * N)
    struct Site { uint32_t push, add; };
    const Site sites[] = {
        { 0x421D17, 0x421D2C },  // 0x4214B0
        { 0x42C650, 0x42C665 },  // 0x42C0F0
        { 0x42D3AA, 0x42D3BF },  // 0x42CC20
        { 0x451061, 0x451076 },  // 0x451040 (vehicles with TankData)
    };
    int ok = 0;
    for (const auto& st : sites) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(st.push));
        const uint8_t* a = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(st.add));
        uint32_t pi = 0, ai = 0;
        std::memcpy(&pi, p + 1, 4);
        std::memcpy(&ai, a + 2, 4);
        if (p[0] != 0x68 || a[0] != 0x81 || a[1] != 0xC1 || pi != 0x320 || ai != 0x320) continue;
        uint8_t pushIns[5] = { 0x68 };
        std::memcpy(pushIns + 1, &rnd, 4);
        uint8_t addIns[6] = { 0x81, 0xC1 };
        std::memcpy(addIns + 2, &base, 4);
        if (WriteBytes(st.push, pushIns, sizeof(pushIns)) && WriteBytes(st.add, addIns, sizeof(addIns))) ok++;
    }
    LogPrintf("[NET] MP vehicle resync interval: %.2f-%.2f s (stock 8-16 s), %d/4 sites patched\n",
              base / 100.0, (base + rnd) / 100.0, ok);
}

using DrainFn = void(__cdecl*)();
void __cdecl Hook_DrainNetRx() {
    g_lastDrainTick = GetTickCount();
    NetLanPump();
#ifndef NETLAN_TEST
    coop::tick();
#endif
    reinterpret_cast<DrainFn>(naddr::DrainNetRx)();
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------------------------
void NetLanPump() {
    if (g_role == Role::None && g_events.empty()) return;
    if (g_inPump) return;
    g_inPump = true;
    if (g_role == Role::Host) HostIo();
    else if (g_role == Role::Client) ClientIo();
    DispatchEvents();
    g_inPump = false;
}

bool NetLanSessionActive() {
    return g_role != Role::None;
}

void NetLanSetBuild(const char* build) {
    std::memset(g_build, 0, sizeof(g_build));
    if (build) std::strncpy(g_build, build, sizeof(g_build) - 1);
}

void NetLanSetNoticeCallback(void (*notice)(const char*)) {
    g_notice = notice;
}

int NetLanJoinDirect(const char* hostAddr, uint16_t port, const char* playerName) {
    if (!EnsureWsa() || !hostAddr || !hostAddr[0]) return static_cast<int>(0x80004005);
    if (port < 1024) port = NetPort();
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(hostAddr, nullptr, &hints, &res) != 0 || !res) {
        LogPrintf("[NET] Direct join: could not resolve \"%s\"\n", hostAddr);
        return static_cast<int>(0x80004005);
    }
    SessionOffer offer{};
    offer.addr = *reinterpret_cast<sockaddr_in*>(res->ai_addr);
    offer.addr.sin_port = htons(port);
    freeaddrinfo(res);
    CopyName(offer.name, hostAddr);
    return JoinOfferImpl(offer, playerName);
}

bool NetLanSawOtherBuild() {
    return g_sawOtherBuild;
}

void NetLanSetCampaignCallbacks(bool (*receive)(const void*, uint32_t), void (*reset)()) {
    g_receiveMission = receive;
    g_resetCampaign = reset;
}

void NetLanSetClientLeftCallback(void (*onLeft)(uint32_t, const char*)) {
    g_clientLeft = onLeft;
}

void NetLanSetSeatRequestCallback(uint32_t (*onReq)(uint32_t, uint32_t)) {
    g_seatReq = onReq;
}

void NetLanSetSeatDeniedCallback(void (*onDeny)(uint32_t, uint32_t)) {
    g_seatDeny = onDeny;
}

void NetLanSetAdvert(const netproto::CampaignAdvert& adv) {
    bool changed = (std::memcmp(&g_advert, &adv, sizeof(adv)) != 0);
    g_advert = adv;
    if (changed && g_role == Role::Host) NetLanBroadcastAdvert();
}

netproto::CampaignAdvert NetLanGetAdvert() {
    return g_advert;
}

void NetLanBroadcastAdvert() {
    if (g_role != Role::Host) return;
    for (auto& c : g_clients) {
        if (c.helloDone && !c.dead && !c.closing) {
            QueueFrame(c, T_SEAT_STATE, &g_advert, sizeof(g_advert));
        }
    }
}

bool NetLanRequestSeat(int tank) {
    if (g_role != Role::Client || g_hostConn.s == INVALID_SOCKET || g_hostConn.dead) return false;
    if (tank != 0 && (tank < 2 || tank > 4)) return false;
    uint32_t req = static_cast<uint32_t>(tank);
    QueueFrame(g_hostConn, T_SEAT_REQ, &req, sizeof(req));
    FlushOut(g_hostConn);
    return true;
}

uint32_t NetLanLocalDpid() {
    return g_localDpid;
}

void NetLanSetAutoJoin(const char* hostAddr, uint16_t port, int tank) {
    g_autoJoinSet = (hostAddr && hostAddr[0]);
    if (g_autoJoinSet) {
        std::strncpy(g_autoJoinAddr, hostAddr, sizeof(g_autoJoinAddr) - 1);
        g_autoJoinAddr[sizeof(g_autoJoinAddr) - 1] = '\0';
        g_autoJoinPort = port ? port : NetPort();
        g_autoJoinTank = (tank >= 2 && tank <= 4) ? tank : 0;
    } else {
        g_autoJoinAddr[0] = '\0';
        g_autoJoinPort = 0;
        g_autoJoinTank = 0;
    }
}

bool NetLanHasAutoJoin(char* addrOut, size_t addrCap, uint16_t* portOut, int* tankOut) {
    if (!g_autoJoinSet) return false;
    if (addrOut && addrCap) {
        std::strncpy(addrOut, g_autoJoinAddr, addrCap - 1);
        addrOut[addrCap - 1] = '\0';
    }
    if (portOut) *portOut = g_autoJoinPort;
    if (tankOut) *tankOut = g_autoJoinTank;
    return true;
}

void NetLanClearAutoJoin() {
    g_autoJoinSet = false;
    g_autoJoinAddr[0] = '\0';
    g_autoJoinPort = 0;
    g_autoJoinTank = 0;
}

int NetLanAutoJoinOfferIndex() {
    if (!g_autoJoinSet || !g_autoJoinAddr[0]) return -1;
    uint32_t wantIp = inet_addr(g_autoJoinAddr);
    if (wantIp == INADDR_NONE) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(g_autoJoinAddr, nullptr, &hints, &res) == 0 && res) {
            wantIp = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
            freeaddrinfo(res);
        }
    }
    uint16_t wantPort = g_autoJoinPort ? g_autoJoinPort : NetPort();
    for (size_t i = 0; i < g_offers.size(); ++i) {
        const auto& o = g_offers[i];
        if ((!o.locked || netproto::CanJoinBattle(o.advert)) && o.addr.sin_addr.s_addr == wantIp && ntohs(o.addr.sin_port) == wantPort)
            return static_cast<int>(i);
    }
    return -1;
}

void NetLanSetBattleActive(bool active) {
    g_battleActive = active;
}

bool NetLanIsHost() {
    return g_role == Role::Host;
}

void NetLanUnlock() {
    Net_UnlockSession();
}

bool NetLanSendMission(uint32_t dpid, const void* bytes, uint32_t size) {
    if (!NetLanIsHost() || !bytes || !size || size > kMaxMission || g_missionFailed) return false;
    Conn* c = FindClient(dpid);
    if (!c || c->mission) return false;
    if (!g_activeMission) {
        if (++g_nextMission == 0) ++g_nextMission;
        g_activeMission = g_nextMission;
    }
    c->mission = g_activeMission;
    QueueFrame(*c, T_MISSION, &c->mission, sizeof(c->mission), bytes, size);
    if (c->dead && !g_battleActive) g_missionFailed = true;
    return !c->dead;
}

void NetLanSetBattleCallback(void (*receive)(uint32_t, const void*, uint32_t)) { g_receiveBattle = receive; }

void NetLanSendBattle(const void* bytes, uint32_t size, uint32_t except) {
    if (!bytes || !size || size > kMaxBattle) return;
    if (g_role == Role::Client) {
        if (g_hostConn.mission) QueueFrame(g_hostConn, T_BATTLE, &g_hostConn.mission, 4, bytes, size);
        return;
    }
    if (g_role != Role::Host || !g_activeMission) return;
    for (auto& c : g_clients)
        if (c.accepted && !c.dead && c.mission == g_activeMission && c.dpid != except)
            QueueFrame(c, T_BATTLE, &c.mission, 4, bytes, size);
}

void NetLanSendAll(const void* bytes, uint32_t size) {
    const uint32_t none = 0;
    if (g_role != Role::Host || !bytes || !size || size > kMaxBattle) return;
    for (auto& c : g_clients)
        if (c.helloDone && !c.dead) QueueFrame(c, T_BATTLE, &none, 4, bytes, size);
}

int NetLanMissionReady() {
    if (!g_activeMission) return 0;
    if (g_missionFailed) return -1;
    if (g_battleActive) return 1;
    bool any = false, pending = false;
    for (const auto& c : g_clients) {
        if (!c.helloDone) continue;
        if (c.dead) return -1;
        any = true;
        if (!c.accepted) pending = true;
    }
    return any && !pending ? 1 : 0;
}

int NetLanMissionState(uint32_t dpid) {
    const Conn* c = FindClient(dpid);
    return !c || !c->mission || c->mission != g_activeMission ? 0 : c->accepted ? 2 : 1;
}
void NetLanReleaseMission(uint32_t dpid) {
    Conn* c = FindClient(dpid);
    if (!NetLanIsHost() || !c || !c->mission) return;
    QueueFrame(*c, T_MISSION_CANCEL, &c->mission, sizeof(c->mission));
    c->mission = c->finalTank = 0;
    c->accepted = false;
}
bool NetLanSendApp(uint32_t dpid, const void* data, uint32_t size) {
    Conn* c = FindClient(dpid);
    if (!NetLanIsHost() || !c) return false;
    SendApp(*c, g_hostDpid, dpid, data, size);
    return !c->dead;
}

void NetLanSubmitTank(uint32_t result) {
    if (g_role!=Role::Client || !g_hostConn.mission || !result) return;
    uint32_t report[]={g_hostConn.mission,result};
    QueueFrame(g_hostConn,T_FINAL_TANK,report,sizeof report);
    FlushOut(g_hostConn);
}

uint32_t NetLanFinalTank(uint32_t dpid) {
    auto* c=FindClient(dpid);
    return c && c->accepted && c->mission==g_activeMission ? c->finalTank : 0;
}

void NetLanCancelMission() {
    if (!NetLanIsHost()) return;
    for (auto& c : g_clients) {
        if (!c.mission) continue;
        QueueFrame(c, T_MISSION_CANCEL, &c.mission, sizeof(c.mission));
        c.mission = 0;
        c.accepted = false;
        c.finalTank = 0;
    }
    g_activeMission = 0;
    g_missionFailed = false;
    g_battleActive = false;
}

void NetLanGetStatus(NetLanStatus& out) {
    out = NetLanStatus{};
    out.active = g_role != Role::None;
    out.isHost = g_role == Role::Host;
    out.locked = g_locked;
    out.port = NetPort();
    CopyName(out.sessionName, g_sessionName);
    if (g_role == Role::Client) std::snprintf(out.hostAddr, sizeof(out.hostAddr), "%s", AddrStr(g_hostConn.addr));
    out.bytesSent = g_bytesSent;
    out.bytesRecv = g_bytesRecv;
    out.msgsSent = g_msgsSent;
    out.msgsRecv = g_msgsRecv;
    for (const auto& r : g_netRoster) {
        if (out.numPlayers >= 8) break;
        NetLanPlayerInfo& p = out.players[out.numPlayers++];
        p.dpid = r.dpid;
        CopyName(p.name, r.name);
        p.isHost = r.dpid == g_hostDpid;
        p.isLocal = r.dpid == g_localDpid;
        p.pingMs = -1;
        if (g_role == Role::Host) {
            for (const auto& c : g_clients) if (c.dpid == r.dpid) p.pingMs = c.pingMs;
        } else if (p.isHost) {
            p.pingMs = g_hostConn.pingMs;
        }
    }
}

#ifdef NETLAN_TEST
NetLanTestApi NetLanGetTestApi() {
    return { &Net_Init, &Net_EnumSessions, &Net_HostSession, &Net_JoinSession, &Net_EnumPlayers,
             &Net_GetPlayerName, &Net_GetPlayerIndex, &Net_Send, &Net_LockSession, &Net_UnlockSession,
             &Net_LeaveSession, &Net_Shutdown, &Hook_DrainNetRx };
}
#endif

void NetLanInstallHooks() {
    if (!g_cfg.lanMultiplayer) {
        LogPrintf("[NET] LanMultiplayer=0: stock DirectPlay multiplayer left in place\n");
        return;
    }
    const HookSite sites[] = {
        { naddr::DP_Init,            {0x56,0xA1,0x08,0x95,0x47}, reinterpret_cast<void*>(&Net_Init),            "Init" },
        { naddr::DP_Close,           {0x53,0xA1,0x08,0x95,0x47}, reinterpret_cast<void*>(&Net_Close),           "Close" },
        { naddr::DP_StartRecvThread, {0x56,0x6A,0x00,0x6A,0x00}, reinterpret_cast<void*>(&Net_StartRecvThread), "StartRecvThread" },
        { naddr::DP_EnumConnections, {0x53,0x56,0xE8,0x59,0x00}, reinterpret_cast<void*>(&Net_EnumConnections), "EnumConnections" },
        { naddr::DP_InitConnection,  {0x8B,0x44,0x24,0x04,0x56}, reinterpret_cast<void*>(&Net_InitConnection),  "InitConnection" },
        { naddr::DP_GetCaps,         {0x83,0xEC,0x28,0x33,0xC0}, reinterpret_cast<void*>(&Net_GetCaps),         "GetCaps" },
        { naddr::DP_EnumSessions,    {0x83,0xEC,0x50,0x53,0x56}, reinterpret_cast<void*>(&Net_EnumSessions),    "EnumSessions" },
        { naddr::DP_GetPlayerName,   {0x53,0xA1,0x7C,0xA7,0x51}, reinterpret_cast<void*>(&Net_GetPlayerName),   "GetPlayerName" },
        { naddr::DP_GetPlayerIndex,  {0x53,0x33,0xC0,0x56,0x8B}, reinterpret_cast<void*>(&Net_GetPlayerIndex),  "GetPlayerIndex" },
        { naddr::DP_EnumPlayers,     {0x53,0x56,0xE8,0x89,0x00}, reinterpret_cast<void*>(&Net_EnumPlayers),     "EnumPlayers" },
        { naddr::DP_LeaveSession,    {0x53,0xE8,0x1A,0xFE,0xFF}, reinterpret_cast<void*>(&Net_LeaveSession),    "LeaveSession" },
        { naddr::DP_HostSession,     {0x83,0xEC,0x50,0x33,0xC0}, reinterpret_cast<void*>(&Net_HostSession),     "HostSession" },
        { naddr::DP_JoinSession,     {0x8B,0x54,0x24,0x04,0x83}, reinterpret_cast<void*>(&Net_JoinSession),     "JoinSession" },
        { naddr::DP_LockSession,     {0x83,0xEC,0x04,0x8B,0x0D}, reinterpret_cast<void*>(&Net_LockSession),     "LockSession" },
        { naddr::DP_UnlockSession,   {0x83,0xEC,0x04,0x8B,0x0D}, reinterpret_cast<void*>(&Net_UnlockSession),   "UnlockSession" },
        { naddr::DP_Send,            {0x8B,0x4C,0x24,0x04,0x53}, reinterpret_cast<void*>(&Net_Send),            "Send" },
        { naddr::DP_Shutdown,        {0xE8,0x1B,0x00,0x00,0x00}, reinterpret_cast<void*>(&Net_Shutdown),        "Shutdown" },
        { naddr::DP_StopRecvThread,  {0x53,0xA1,0x40,0x95,0x47}, reinterpret_cast<void*>(&Net_StopRecvThread),  "StopRecvThread" },
    };
    // Verify every prologue first so a different M1TP2.exe build is never half-patched.
    for (const auto& h : sites) {
        if (std::memcmp(reinterpret_cast<const void*>(static_cast<uintptr_t>(h.addr)), h.expect, 5) != 0) {
            LogPrintf("[NET] DirectPlay wrapper %s at 0x%08X does not match - LAN transport NOT installed\n",
                      h.name, h.addr);
            return;
        }
    }
    int ok = 0;
    for (const auto& h : sites) ok += InstallJump(h.addr, h.fn) ? 1 : 0;
    bool drainOk = InstallCallVerified(naddr::CallDrainNetRx, naddr::DrainNetRx,
                                       reinterpret_cast<void*>(&Hook_DrainNetRx));
    ClearSnapshot();
    ApplySyncIntervalPatch();
    LogPrintf("[NET] Native LAN transport installed: %d/%d DirectPlay wrappers replaced, sim drain hook %s, port %u\n",
              ok, static_cast<int>(sizeof(sites) / sizeof(sites[0])), drainOk ? "OK" : "SKIP", NetPort());
}

} // namespace m1
