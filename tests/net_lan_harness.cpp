// Out-of-game harness for src/net_lan.cpp.
//
// Maps the handful of M1TP2.exe addresses the LAN transport touches (player arrays, host-lost flag,
// sim ring indices, the two stock message dispatchers) into a normal process, then drives the real
// DirectPlay wrapper replacements the way the MP lobby does. Run several instances (see
// tests/run_net_lan_test.py): one host and up to four clients on loopback.
//
// Build (32-bit, image base moved off 0x400000 so the game addresses are free):
//   zig c++ -target x86-windows-gnu -O1 -std=c++20 -DNETLAN_TEST -Isrc -Wl,--image-base=0x30000000
//       tests/net_lan_harness.cpp src/net_lan.cpp -lws2_32 -liphlpapi -o build/net_lan_harness.exe

#include <winsock2.h>
#include <windows.h>

#include "common.h"
#include "net_lan.h"
#include "patch.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace m1 {
Config     g_cfg;
FrameStats g_stats;
static char g_role[16] = "?";
void LogPrintf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::printf("[%s] ", g_role);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::fflush(stdout);
}
bool WriteBytes(uint32_t, const void*, size_t) { return true; }
bool InstallJump(uint32_t, void*) { return true; }
bool InstallCallVerified(uint32_t, uint32_t, void*) { return true; }
} // namespace m1

using namespace m1;

namespace {

NetLanTestApi api;
uint32_t g_localDpid = 0;
int g_fail = 0;

// Counters the scenarios check.
int  g_joins = 0, g_leaves = 0, g_hostLost = 0;
int  g_battleOk = 0, g_battleBad = 0, g_acks = 0, g_sim = 0, g_chat = 0, g_self = 0;
uint32_t g_hostDpid = 0;

#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; LogPrintf("FAIL: " __VA_ARGS__); LogPrintf("\n"); } } while (0)

struct GamePage { uint32_t addr, size; DWORD prot; };
const GamePage kPages[] = {
    { 0x419000, 0x2000, PAGE_EXECUTE_READWRITE },  // DP dispatchers 0x419B80 / 0x419C90
    { 0x457000, 0x1000, PAGE_EXECUTE_READWRITE },  // DrainNetRx 0x457890
    { 0x479000, 0x1000, PAGE_READWRITE },          // host-lost flag 0x47950C
    { 0x4F2000, 0x1000, PAGE_READWRITE },          // sim ring indices
    { 0x51A000, 0x1000, PAGE_READWRITE },          // player arrays / local DPID
};

bool PageCommitted(uint32_t addr) {
    MEMORY_BASIC_INFORMATION mbi{};
    VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(addr)), &mbi, sizeof(mbi));
    return mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE;
}

// The process heap can reserve the 0x400000 range before main() runs, so the parent creates the
// child suspended (before the loader builds any heap) and commits the game pages into it.
int SpawnWithGamePages() {
    char cmd[2048];
    SetEnvironmentVariableA("NETLAN_HARNESS_CHILD", "1");
    for (int attempt = 0; attempt < 20; ++attempt) {
        std::snprintf(cmd, sizeof(cmd), "%s", GetCommandLineA());
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
            std::printf("CreateProcess failed (%lu)\n", GetLastError());
            return 3;
        }
        bool ok = true;
        for (const auto& pg : kPages) {
            ok = ok && VirtualAllocEx(pi.hProcess, reinterpret_cast<void*>(static_cast<uintptr_t>(pg.addr)), pg.size,
                                      MEM_RESERVE | MEM_COMMIT, pg.prot) != nullptr;
        }
        if (!ok) {  // something (ASLR'd system mapping) already sits there - retry with a fresh process
            TerminateProcess(pi.hProcess, 3);
            WaitForSingleObject(pi.hProcess, INFINITE);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            continue;
        }
        ResumeThread(pi.hThread);
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 3;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return static_cast<int>(code);
    }
    std::printf("could not map the game pages after 20 attempts\n");
    return 3;
}

void WriteJmp(uint32_t at, void* to) {
    auto* p = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(at));
    p[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(to) - (at + 5));
    std::memcpy(p + 1, &rel, 4);
}

void DumpPlayers(const char* why) {
    int n = 0;
    char** names = nullptr;
    api.EnumPlayers(-1, &n, &names);
    std::string s;
    for (int i = 0; i < n; ++i) { s += names[i]; s += i + 1 < n ? ", " : ""; }
    LogPrintf("%s: %d player(s) [%s]\n", why, n, s.c_str());
}

// Stand-in for 0x419B80 (stock app-message switch).
void __cdecl StubApp(const uint32_t* msg, uint32_t len, uint32_t from, uint32_t to) {
    switch (msg[0]) {
        case 1: {
            g_chat++;
            LogPrintf("chat from %08X: %s\n", from, reinterpret_cast<const char*>(msg + 3));
            break;
        }
        case 3:
            g_sim++;
            break;
        case 5: {
            // BattleData: 0x2104 bytes = type + 0x2100 payload; payload is a byte pattern keyed by our dpid.
            bool ok = len == 0x2104;
            const auto* b = reinterpret_cast<const uint8_t*>(msg + 1);
            for (uint32_t i = 0; ok && i < 0x2100; ++i) ok = b[i] == static_cast<uint8_t>((i * 7 + g_localDpid) & 0xFF);
            (ok ? g_battleOk : g_battleBad)++;
            LogPrintf("battle data from %08X (%u bytes) %s\n", from, len, ok ? "intact" : "CORRUPT");
            uint32_t ack[2] = { 10, g_localDpid };   // like 0x40B2A0: broadcast ack
            api.Send(-1, 0, ack, sizeof(ack));
            break;
        }
        case 9:
            g_self++;
            LogPrintf("self-addressed message delivered (from %08X to %08X)\n", from, to);
            break;
        case 10:
            g_acks++;
            LogPrintf("ack from %08X\n", msg[1]);
            break;
        default:
            LogPrintf("app msg type %u len %u from %08X\n", msg[0], len, from);
    }
}

// Stand-in for 0x419C90 (stock DPSYS switch -> lobby join/leave callbacks).
void __cdecl StubSys(const uint32_t* msg, uint32_t, uint32_t, uint32_t) {
    if (msg[0] == 3) {
        g_joins++;
        DumpPlayers("join");
        LogPrintf("  joined: %s\n", api.GetPlayerName(msg[2]) ? api.GetPlayerName(msg[2]) : "(null)");
    } else if (msg[0] == 5) {
        g_leaves++;
        LogPrintf("  leaving: %s\n", api.GetPlayerName(msg[2]) ? api.GetPlayerName(msg[2]) : "(null)");
        DumpPlayers("leave");
    } else if (msg[0] == 0x101) {
        g_hostLost++;
        *reinterpret_cast<volatile uint32_t*>(0x47950C) = 1;
        LogPrintf("DPSYS_HOST -> host disconnected\n");
    }
}

void __cdecl StubDrain() {}

void PumpFor(DWORD ms) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
        NetLanPump();
        Sleep(5);
    }
}

template <typename F>
bool PumpUntil(DWORD timeoutMs, F done) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < timeoutMs) {
        NetLanPump();
        if (done()) return true;
        Sleep(5);
    }
    return false;
}

void SendBattleTo(int idx, uint32_t dpid) {
    static uint8_t buf[0x2104];
    uint32_t type = 5;
    std::memcpy(buf, &type, 4);
    for (uint32_t i = 0; i < 0x2100; ++i) buf[4 + i] = static_cast<uint8_t>((i * 7 + dpid) & 0xFF);
    int rc = api.Send(idx, 0, buf, sizeof(buf));
    CHECK(rc == 0, "Send battle to idx %d rc=%08X", idx, rc);
}

int RunHost(int expectClients) {
    CHECK(api.Init() == 0, "Init");
    CHECK(api.HostSession("TESTOP", "ALPHA") == 0, "HostSession");
    g_localDpid = *reinterpret_cast<uint32_t*>(0x51A794);
    DumpPlayers("hosting");

    bool joined = PumpUntil(30000, [&] { return g_joins >= expectClients; });
    CHECK(joined, "only %d/%d clients joined", g_joins, expectClients);

    // Self-addressed send (stock DirectPlay delivers it locally).
    int selfIdx = api.GetPlayerIndex(g_localDpid);
    uint32_t selfMsg[2] = { 9, 0 };
    CHECK(api.Send(selfIdx, 0, selfMsg, sizeof(selfMsg)) == 0, "self send");

    // Battle start: per-client BattleData like 0x40B000, then lock like 0x40A173.
    int n = 0;
    char** names = nullptr;
    api.EnumPlayers(-1, &n, &names);
    uint32_t** dp = *reinterpret_cast<uint32_t***>(0x51A778);
    for (int i = 0; i < n; ++i) {
        uint32_t d = *dp[i];
        if (d != g_localDpid) SendBattleTo(i, d);
    }
    api.Lock();
    bool acked = PumpUntil(15000, [&] { return g_acks >= expectClients; });
    CHECK(acked, "acks %d/%d", g_acks, expectClients);
    CHECK(g_self == 1, "self-addressed delivered %d times", g_self);

    // 3D sim traffic: 2000 broadcast sim packets of mixed size, drained through the sim hook.
    for (int i = 0; i < 2000; ++i) {
        uint8_t pkt[264] = {};
        uint32_t t = 3;
        std::memcpy(pkt, &t, 4);
        api.Send(-1, 0, pkt, 64 + (i % 200));
        if ((i & 63) == 0) api.DrainHook();
    }
    // Clients each send 500 sim packets to everyone; we should see them all.
    bool simOk = PumpUntil(20000, [&] { return g_sim >= 500 * expectClients; });
    CHECK(simOk, "host got %d/%d client sim packets", g_sim, 500 * expectClients);

    // Wait for the first client to leave (session stays locked meanwhile, so a late joiner can't see
    // it), then unlock and close the session (remaining clients should see host lost).
    bool left = PumpUntil(30000, [&] { return g_leaves >= 1; });
    CHECK(left, "no client left");
    api.Unlock();
    PumpFor(1500);
    api.Leave();
    api.Shutdown();
    LogPrintf("RESULT joins=%d leaves=%d acks=%d sim=%d chat=%d self=%d -> %s\n",
              g_joins, g_leaves, g_acks, g_sim, g_chat, g_self, g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}

int RunClient(const char* name, int expectPeers, bool leaveFirst) {
    CHECK(api.Init() == 0, "Init");
    int ns = 0;
    char** sess = nullptr;
    for (int tries = 0; tries < 10 && ns == 0; ++tries) api.EnumSessions(&ns, &sess);
    CHECK(ns >= 1, "no sessions found");
    if (ns < 1) return 1;
    LogPrintf("session list[0] = \"%s\"\n", sess[0]);
    int rc = api.JoinSession(0, name);
    CHECK(rc == 0, "JoinSession rc=%08X", rc);
    if (rc != 0) return 1;
    g_localDpid = *reinterpret_cast<uint32_t*>(0x51A794);
    DumpPlayers("joined");

    bool got = PumpUntil(30000, [&] { return g_battleOk + g_battleBad >= 1; });
    CHECK(got && g_battleOk == 1, "battle data ok=%d bad=%d", g_battleOk, g_battleBad);

    // Chat broadcast (relayed by host to the other clients).
    uint32_t chat[28] = { 1, 1, 1 };
    std::snprintf(reinterpret_cast<char*>(chat + 3), 64, "hello from %s", name);
    api.Send(-1, 0, chat, sizeof(chat));

    for (int i = 0; i < 500; ++i) {
        uint8_t pkt[48] = {};
        uint32_t t = 3;
        std::memcpy(pkt, &t, 4);
        api.Send(-1, 0, pkt, sizeof(pkt));
        if ((i & 31) == 0) NetLanPump();
    }
    // Host 2000 + 500 from every other client.
    int wantSim = 2000 + 500 * expectPeers;
    bool simOk = PumpUntil(20000, [&] { return g_sim >= wantSim && g_chat >= expectPeers; });
    CHECK(simOk, "client got sim %d/%d chat %d/%d", g_sim, wantSim, g_chat, expectPeers);

    if (leaveFirst) {
        PumpFor(1000);
        api.Leave();
    } else {
        bool sawLeave = PumpUntil(30000, [&] { return g_leaves >= 1; });
        CHECK(sawLeave || expectPeers == 0, "did not see the other client leave");
        bool lost = PumpUntil(30000, [&] { return g_hostLost >= 1; });
        CHECK(lost, "host-lost not signalled");
        CHECK(*reinterpret_cast<uint32_t*>(0x47950C) == 1, "0x47950C not set");
        api.Leave();
    }
    api.Shutdown();
    LogPrintf("RESULT battle=%d acks=%d sim=%d chat=%d joins=%d leaves=%d hostLost=%d -> %s\n",
              g_battleOk, g_acks, g_sim, g_chat, g_joins, g_leaves, g_hostLost, g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}

int RunLate(const char* name) {
    // Started while the session is locked (battle in progress): must not be listed / joinable.
    CHECK(api.Init() == 0, "Init");
    int ns = 0;
    char** sess = nullptr;
    api.EnumSessions(&ns, &sess);
    CHECK(ns == 0, "locked session was listed (%d)", ns);
    api.Shutdown();
    LogPrintf("RESULT late-join %s -> %s\n", name, g_fail ? "FAIL" : "PASS");
    return g_fail ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: net_lan_harness host <clients> | client <name> <peers> <leaveFirst> | late <name> [port]\n");
        return 2;
    }
    if (!GetEnvironmentVariableA("NETLAN_HARNESS_CHILD", nullptr, 0)) return SpawnWithGamePages();
    for (const auto& pg : kPages) {
        if (!PageCommitted(pg.addr)) {
            std::printf("game page 0x%08X not mapped\n", pg.addr);
            return 3;
        }
    }
    WriteJmp(0x419B80, reinterpret_cast<void*>(&StubApp));
    WriteJmp(0x419C90, reinterpret_cast<void*>(&StubSys));
    WriteJmp(0x457890, reinterpret_cast<void*>(&StubDrain));

    g_cfg.lanMultiplayer = true;
    g_cfg.netPort = 47790;
    api = NetLanGetTestApi();

    std::string mode = argv[1];
    if (mode == "host") {
        std::snprintf(g_role, sizeof(g_role), "HOST");
        return RunHost(argc > 2 ? std::atoi(argv[2]) : 1);
    }
    if (mode == "client" && argc > 4) {
        std::snprintf(g_role, sizeof(g_role), "%s", argv[2]);
        return RunClient(argv[2], std::atoi(argv[3]), std::atoi(argv[4]) != 0);
    }
    if (mode == "late" && argc > 2) {
        std::snprintf(g_role, sizeof(g_role), "%s", argv[2]);
        return RunLate(argv[2]);
    }
    return 2;
}
