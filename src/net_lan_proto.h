#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Shared wire definitions for M1TP2 native LAN transport (m1tp2_recomp.dll)
// and the pre-launch LAN browser / IP probe inside m1tp2_native.exe.

namespace m1::netproto {

constexpr char     kMagic[8]      = { 'M','1','T','P','L','A','N','1' };
constexpr uint32_t kProtoVersion  = 5;
constexpr int      kMaxPlayers    = 5; // host + 3 wingmen (Tanks 2-4) + optional OPFOR
constexpr int      kNameLen       = 32;
constexpr int      kBuildLen      = 24; // build ID, e.g. "1613462" or "1613462-dirty"
constexpr uint16_t kDefaultPort   = 47710;

enum UdpKind : uint8_t {
    UDP_DISCOVER = 1,
    UDP_OFFER    = 2,
};

enum SeatStatus : uint8_t {
    SEAT_OK      = 0,
    SEAT_DAMAGED = 1,
    SEAT_REPAIR  = 2,
    SEAT_DOWN    = 3,
    SEAT_RESERVE = 4,
};

enum SeatOcc : uint8_t {
    OCC_OPEN  = 0,
    OCC_HOST  = 1,
    OCC_GUEST = 2,
};

enum SeatDenyReason : uint32_t {
    DENY_OCCUPIED = 1,
    DENY_DAMAGED  = 2,
    DENY_UNAVAIL  = 3, // repair / down / reserve
    DENY_LOCKED   = 4,
    DENY_INVALID  = 5,
};

#pragma pack(push, 1)
struct SeatAdvert {
    uint8_t status;      // SeatStatus
    uint8_t crewAlive;   // 0..4
    uint8_t occupied;    // SeatOcc
    uint8_t repairHours; // 0..255
    char    occupant[16];
};

constexpr uint8_t PRACTICE = 3;
struct CampaignAdvert {
    uint8_t    campaignMode; // 0=Classic, 2=Dynamic, 3=practice range next
    uint8_t    theater;      // 0=unknown, 1=Poland, ...
    uint8_t    allowDamaged; // 0=healthy only, 1=damaged allowed
    uint8_t    inBattle;     // 0=lobby/menu, 1=in battle, 2=in battle and a player can take over a tank
    uint16_t   day;
    uint8_t    hour;
    uint8_t    hasCampaign;  // 1 once a campaign is loaded
    uint16_t   wins;
    uint16_t   losses;
    char       world[16];
    char       platoon[20];
    SeatAdvert seats[4];
};

struct UdpHeader {
    char     magic[8];
    uint32_t proto;
    uint8_t  kind;
    uint8_t  pad[3];
    uint32_t nonce;
};

struct UdpOffer {
    UdpHeader      h;
    uint32_t       sessionId;
    uint16_t       tcpPort;
    uint8_t        players;
    uint8_t        maxPlayers;
    uint8_t        locked;
    uint8_t        pad[3];
    char           name[kNameLen];
    CampaignAdvert advert;
    char           build[kBuildLen]; // v4. Append only: ParseOffer reads the first 64 bytes of any version.
};
#pragma pack(pop)

static_assert(sizeof(SeatAdvert) == 20);
static_assert(sizeof(CampaignAdvert) == 128);
static_assert(sizeof(UdpHeader) == 20);
static_assert(sizeof(UdpOffer) == 216);
static_assert(offsetof(UdpOffer, advert) == 64);

inline bool SeatSelectable(const SeatAdvert& s, bool allowDamaged) {
    if (s.occupied != OCC_OPEN) return false;
    if (s.status == SEAT_OK) return true;
    return allowDamaged && s.status == SEAT_DAMAGED;
}

// A battle is under way and the AI drives a tank that a player can take over.
inline bool CanJoinBattle(const CampaignAdvert& a) {
    for (int i = 1; a.inBattle == 2 && i < 4; ++i) if (SeatSelectable(a.seats[i], true)) return true;
    return false;
}

inline const char* SeatStatusLabel(uint8_t st) {
    switch (st) {
        case SEAT_OK:      return "OK";
        case SEAT_DAMAGED: return "DAMAGED";
        case SEAT_REPAIR:  return "REPAIR";
        case SEAT_DOWN:    return "DOWN";
        case SEAT_RESERVE: return "RESERVE";
        default:           return "?";
    }
}

// Theater IDs come from the stock campaign record.
inline const char* TheaterLabel(const CampaignAdvert& a) {
    return a.theater == 1 ? "Poland" : a.theater == 4 ? "Iraq" : a.world[0] ? a.world : "Theater";
}

// Reads a discovery reply. A host on another protocol version still answers, so its name and
// address can be shown; its campaign and seats can't be read and are left empty.
inline bool ParseOffer(const uint8_t* buf, int n, uint32_t nonce, UdpOffer& o) {
    constexpr int prefix = offsetof(UdpOffer, advert);
    o = UdpOffer{};
    if (n < prefix) return false;
    std::memcpy(&o, buf, prefix);
    if (std::memcmp(o.h.magic, kMagic, sizeof(kMagic)) != 0 || o.h.kind != UDP_OFFER || o.h.nonce != nonce)
        return false;
    if (o.h.proto == kProtoVersion) {
        if (n != static_cast<int>(sizeof(o))) return false;
        std::memcpy(&o, buf, sizeof(o));
    } else {
        std::strcpy(o.build, o.h.proto < kProtoVersion ? "older" : "newer");
    }
    o.name[kNameLen - 1] = '\0';
    o.build[kBuildLen - 1] = '\0';
    o.advert.world[sizeof(o.advert.world) - 1] = '\0';
    o.advert.platoon[sizeof(o.advert.platoon) - 1] = '\0';
    for (auto& s : o.advert.seats) s.occupant[sizeof(s.occupant) - 1] = '\0';
    return true;
}

// Co-op simulates the same battle on every PC, so only identical builds may play together.
inline bool SameBuild(const UdpOffer& o, const char* build) {
    return o.h.proto == kProtoVersion && std::strncmp(o.build, build, kBuildLen - 1) == 0;
}

} // namespace m1::netproto

#ifdef NET_LAN_ENABLE_PROBE
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace m1::netproto {

struct ProbeResult {
    char           hostIp[64]{};
    uint16_t       port = 0;
    int            pingMs = -1;
    uint32_t       sessionId = 0;
    uint8_t        players = 0;
    uint8_t        maxPlayers = 0;
    uint8_t        locked = 0;
    char           name[kNameLen]{};
    char           build[kBuildLen]{};
    bool           sameBuild = false;
    CampaignAdvert advert{};
};

inline bool ParseHostPort(const std::string& raw, std::string& outHost, uint16_t& outPort, uint16_t defPort) {
    std::string s = raw;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    if (s.empty()) return false;
    outPort = defPort;
    auto colon = s.rfind(':');
    if (colon != std::string::npos) {
        int p = std::atoi(s.c_str() + colon + 1);
        if (p >= 1024 && p <= 65535) outPort = static_cast<uint16_t>(p);
        s.resize(colon);
    }
    if (s.empty()) return false;
    outHost = s;
    return true;
}

inline void AddProbeTarget(std::vector<sockaddr_in>& out, uint32_t ipNetOrder, uint16_t port) {
    for (const auto& a : out)
        if (a.sin_addr.s_addr == ipNetOrder && ntohs(a.sin_port) == port) return;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = ipNetOrder;
    out.push_back(a);
}

inline std::vector<ProbeResult> ProbeLan(const std::vector<std::string>& directHosts,
                                         uint16_t defaultPort,
                                         bool broadcastLan,
                                         const char* build,
                                         DWORD windowMs = 450) {
    std::vector<ProbeResult> results;
    WSADATA wd{};
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return results;

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return results;
    }
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    sockaddr_in any{};
    any.sin_family = AF_INET;
    any.sin_addr.s_addr = htonl(INADDR_ANY);
    bind(s, reinterpret_cast<sockaddr*>(&any), sizeof(any));

    std::vector<sockaddr_in> targets;
    if (broadcastLan) {
        AddProbeTarget(targets, htonl(INADDR_LOOPBACK), defaultPort);
        AddProbeTarget(targets, htonl(INADDR_BROADCAST), defaultPort);
        ULONG sz = 0;
        if (GetAdaptersInfo(nullptr, &sz) == ERROR_BUFFER_OVERFLOW && sz > 0) {
            std::vector<uint8_t> mem(sz);
            auto* info = reinterpret_cast<IP_ADAPTER_INFO*>(mem.data());
            if (GetAdaptersInfo(info, &sz) == NO_ERROR) {
                for (; info; info = info->Next) {
                    uint32_t ip = inet_addr(info->IpAddressList.IpAddress.String);
                    uint32_t mask = inet_addr(info->IpAddressList.IpMask.String);
                    if (ip != INADDR_NONE && ip != 0 && mask != INADDR_NONE && mask != 0)
                        AddProbeTarget(targets, ip | ~mask, defaultPort);
                }
            }
        }
    }
    for (const auto& entry : directHosts) {
        std::string host;
        uint16_t port = defaultPort;
        if (!ParseHostPort(entry, host, port, defaultPort)) continue;
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &res) == 0 && res) {
            auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
            AddProbeTarget(targets, sin->sin_addr.s_addr, port);
            freeaddrinfo(res);
        }
    }

    DWORD nonce = GetTickCount() ^ 0x5A3C19F7u;
    if (!nonce) nonce = 1;
    UdpHeader req{};
    std::memcpy(req.magic, kMagic, sizeof(kMagic));
    req.proto = kProtoVersion;
    req.kind = UDP_DISCOVER;
    req.nonce = nonce;

    DWORD sentAt = GetTickCount();
    for (const auto& t : targets) {
        sendto(s, reinterpret_cast<const char*>(&req), sizeof(req), 0,
               reinterpret_cast<const sockaddr*>(&t), sizeof(t));
    }

    DWORD end = sentAt + windowMs;
    while (static_cast<int32_t>(end - GetTickCount()) > 0) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(s, &rs);
        timeval tv{ 0, 50000 };
        if (select(0, &rs, nullptr, nullptr, &tv) > 0) {
            for (;;) {
                uint8_t buf[512];
                sockaddr_in from{};
                int fromLen = sizeof(from);
                int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                 reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n < 0) break;
                UdpOffer o;
                if (!ParseOffer(buf, n, nonce, o)) continue;

                bool dup = false;
                for (auto& existing : results) {
                    if (existing.sessionId == o.sessionId && existing.port == o.tcpPort) {
                        dup = true;
                        break;
                    }
                }
                if (dup) continue;
                ProbeResult pr{};
                const uint8_t* ip = reinterpret_cast<const uint8_t*>(&from.sin_addr.s_addr);
                std::snprintf(pr.hostIp, sizeof(pr.hostIp), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
                pr.port = o.tcpPort;
                pr.pingMs = static_cast<int>(GetTickCount() - sentAt);
                pr.sessionId = o.sessionId;
                pr.players = o.players;
                pr.maxPlayers = o.maxPlayers;
                pr.locked = o.locked;
                std::memcpy(pr.name, o.name, kNameLen);
                std::memcpy(pr.build, o.build, kBuildLen);
                pr.sameBuild = SameBuild(o, build);
                pr.advert = o.advert;
                results.push_back(pr);
            }
        }
    }

    closesocket(s);
    WSACleanup();
    return results;
}

} // namespace m1::netproto
#endif
