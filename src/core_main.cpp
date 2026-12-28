#include "campaign_worker.h"
#include "action_cam.h"
#include "tc_gun.h"
#include "proving_grounds.h"
#include "common.h"
#include "campaign_styles.h"
#include "loadout.h"
#include "settings.h"
#include "campaign_tactics.h"
#include "patch.h"
#include "heap_guard.h"
#include "vfs_mod.h"
#include "campaign_hud.h"
#include "campaign_director.h"
#include "objectives.h"
#include "gunnery.h"
#include "map_outline.h"
#include "combat_ai.h"
#include "helicopter.h"
#include "audio_mixer.h"
#include "spatial_audio.h"
#include "joystick_sdl.h"
#include "video_sdl.h"
#include "glide_gl.h"
#include "vehicle_driving.h"
#include "forest_cover.h"
#include "world_dynamic.h"
#include "diagnostics.h"
#include "radio_chatter.h"
#include "hit_feedback.h"
#include "realistic_sight.h"
#include "net_lan.h"
#include "campaign_coop.h"
#include "build_info.h"
#include <windows.h>
#include <algorithm>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace m1 {

Config     g_cfg;
FrameStats g_stats;

namespace {
FILE* g_logFile = nullptr;
CRITICAL_SECTION g_logLock;
bool g_logInit = false;

static bool FormatAddressModule(uintptr_t addr, char* out, size_t cap) {
    HMODULE hMod = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &hMod) && hMod) {
        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(hMod, path, MAX_PATH) > 0) {
            const char* base = std::strrchr(path, '\\');
            base = base ? (base + 1) : path;
            uintptr_t rva = addr - reinterpret_cast<uintptr_t>(hMod);
            std::snprintf(out, cap, "%s+0x%08lX", base, static_cast<unsigned long>(rva));
            return true;
        }
    }
    std::snprintf(out, cap, "0x%08lX", static_cast<unsigned long>(addr));
    return false;
}

static bool IsReadableRange(uintptr_t addr, size_t len) {
    if (addr < 0x10000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFFu;
    if (p == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD)) return false;
    uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + len <= end);
}

static void WriteCrashReport(FILE* out, EXCEPTION_POINTERS* ep) {
    if (!out || !ep || !ep->ExceptionRecord || !ep->ContextRecord) return;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    const auto* ctx = ep->ContextRecord;
    char eipLoc[160];
    FormatAddressModule(ctx->Eip, eipLoc, sizeof(eipLoc));

    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(out, "\n!!! EXCEPTION 0x%08lX at %04u-%02u-%02u %02u:%02u:%02u EIP=0x%08lX (%s) !!!\n",
                 code, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                 ctx->Eip, eipLoc);
    std::fprintf(out, "  EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX\n",
                 ctx->Eax, ctx->Ebx, ctx->Ecx, ctx->Edx);
    std::fprintf(out, "  ESI=0x%08lX EDI=0x%08lX EBP=0x%08lX ESP=0x%08lX\n",
                 ctx->Esi, ctx->Edi, ctx->Ebp, ctx->Esp);
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        std::fprintf(out, "  AccessViolation: %s address 0x%08lX\n",
                     ep->ExceptionRecord->ExceptionInformation[0] ? "WRITE" : "READ",
                     static_cast<unsigned long>(ep->ExceptionRecord->ExceptionInformation[1]));
    }
    std::fprintf(out, "  State: inGlide3D=%d view=%d render=%dx%d msaa=%dx tris=%d cachedTex=%d\n",
                 g_stats.inGlide3D ? 1 : 0, g_stats.currentView,
                 g_stats.renderW, g_stats.renderH, g_stats.activeMsaa,
                 g_stats.triangles, g_stats.cachedTex);

    std::fprintf(out, "  Stack Trace (EBP chain):\n");
    uintptr_t frame = ctx->Ebp;
    for (int i = 0; i < 16 && IsReadableRange(frame, 8); ++i) {
        uintptr_t nextFrame = *reinterpret_cast<const uint32_t*>(frame);
        uintptr_t retAddr   = *reinterpret_cast<const uint32_t*>(frame + 4);
        if (retAddr < 0x10000u) break;
        char loc[160];
        FormatAddressModule(retAddr, loc, sizeof(loc));
        std::fprintf(out, "    #%02d 0x%08lX (%s)\n", i, static_cast<unsigned long>(retAddr), loc);
        if (nextFrame <= frame || nextFrame - frame > 0x100000u) break;
        frame = nextFrame;
    }

    std::fprintf(out, "  Stack Code Pointers (ESP scan):\n");
    int found = 0;
    for (int i = 0; i < 400 && found < 40; ++i) {
        uintptr_t slot = static_cast<uintptr_t>(ctx->Esp) + static_cast<uintptr_t>(i) * 4u;
        if (!IsReadableRange(slot, 4)) break;
        uintptr_t val = *reinterpret_cast<const uint32_t*>(slot);
        if (val < 0x400000u) continue;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(val), &mbi, sizeof(mbi)) &&
            mbi.State == MEM_COMMIT &&
            (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
            char loc[160];
            FormatAddressModule(val, loc, sizeof(loc));
            std::fprintf(out, "    [ESP+0x%02X] 0x%08lX (%s)\n", i * 4, static_cast<unsigned long>(val), loc);
            found++;
        }
    }
    std::fflush(out);
}

LONG WINAPI CrashHandler(EXCEPTION_POINTERS* ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code == 0x406D1388 || code == 0xE06D7363 || code == DBG_PRINTEXCEPTION_C) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (g_logInit && g_logFile) {
        EnterCriticalSection(&g_logLock);
        WriteCrashReport(g_logFile, ep);
        LeaveCriticalSection(&g_logLock);
    }
    if (FILE* cf = std::fopen("m1tp2_crash.log", "a")) {
        WriteCrashReport(cf, ep);
        std::fclose(cf);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// abort() ends the process without an exception that the handler above could see.
void AbortHandler(int) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    RtlCaptureContext(&ctx);
    EXCEPTION_RECORD rec{};
    rec.ExceptionCode = 0xC0000409;
    EXCEPTION_POINTERS ep{&rec, &ctx};
    CrashHandler(&ep);
}
// Without a handler the C library ends the process on a bad argument, with no report.
// With one that returns, the call fails with an error code and the game goes on.
void InvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
    static volatile LONG seen = 0;
    if (InterlockedIncrement(&seen) > 3) return;
    m1::LogPrintf("[CRT] Bad argument to a C library function, carrying on\n");
    AbortHandler(0);
}

} // namespace

void LogInit() {
    InitializeCriticalSection(&g_logLock);
    g_logInit = true;
    CopyFileA("m1tp2_recomp.log", "m1tp2_recomp.prev.log", FALSE);
    g_logFile = std::fopen("m1tp2_recomp.log", "w");
    LogPrintf("=== M1TP2 Native Recomp Core (SDL3 + OpenGL 3.3) ===\n");
}

void LogShutdown() {
    if (g_logInit) {
        LogPrintf("=== M1TP2 Native Recomp Shutdown ===\n");
        if (g_logFile) {
            std::fclose(g_logFile);
            g_logFile = nullptr;
        }
        DeleteCriticalSection(&g_logLock);
        g_logInit = false;
    }
}

void LogPrintf(const char* fmt, ...) {
    if (!g_logInit) return;
    EnterCriticalSection(&g_logLock);
    if (g_logFile) {
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_logFile, fmt, ap);
        va_end(ap);
        std::fflush(g_logFile);
    }
    LeaveCriticalSection(&g_logLock);
}

// Fixed settings, read only for tests (M1TP2_DEV=1).
static void ReadFixedSetting(const char* key, const char* val) {
    Config& c = g_cfg;
    if (_stricmp(key, "Unlock100Fps") == 0) c.unlock100Fps = (std::atoi(val) != 0);
    if (_stricmp(key, "MenuAspectMode") == 0) c.menuAspectMode = std::atoi(val);
    if (_stricmp(key, "AspectMode") == 0) c.aspectMode = std::atoi(val);
    if (_stricmp(key, "Anisotropy") == 0) c.anisotropy = std::atoi(val);
    if (_stricmp(key, "TexFilter3D") == 0) c.texFilter3D = std::atoi(val);
    if (_stricmp(key, "LinearFilterLfb") == 0) c.linearFilterLfb = (std::atoi(val) != 0);
    if (_stricmp(key, "Foliage3D") == 0) c.foliageMode = std::clamp(std::atoi(val), 0, 2);
    if (_stricmp(key, "FoliageDensity") == 0) c.foliageDensity = std::clamp(std::atoi(val), 0, 2);
    if (_stricmp(key, "FoliageStyle") == 0) c.foliageStyle = std::clamp(std::atoi(val), 0, 2);
    if (_stricmp(key, "FoliageWind") == 0) c.foliageWind = std::atoi(val) != 0;
    if (_stricmp(key, "EffectLighting") == 0) c.effectLighting = std::atoi(val) != 0;
    if (_stricmp(key, "DaylightShadows") == 0) c.daylightShadows = std::atoi(val) != 0;
    if (_stricmp(key, "AmbientOcclusion") == 0) c.ambientOcclusion = std::atoi(val) != 0;
    if (_stricmp(key, "WreckLighting") == 0) c.wreckLighting = std::atoi(val) != 0;
    if (_stricmp(key, "WeatherLighting") == 0) c.weatherLighting = std::atoi(val) != 0;
    if (_stricmp(key, "AtmosphericHaze") == 0) c.atmosphericHaze = std::atoi(val) != 0;
    if (_stricmp(key, "VehicleDust") == 0) c.vehicleDust = std::atoi(val) != 0;
    if (_stricmp(key, "RealisticThermal") == 0) c.realisticThermal = std::atoi(val) != 0;
    if (_stricmp(key, "RealisticSight") == 0) c.realisticSight = std::atoi(val) != 0;
    if (_stricmp(key, "EnhancedDamage") == 0) c.enhancedDamage = std::atoi(val) != 0;
    if (_stricmp(key, "IndividualCrew") == 0) c.individualCrew = std::atoi(val) != 0;
    if (_stricmp(key, "RealisticCombatAI") == 0) c.realisticCombatAI = std::atoi(val) != 0;
    if (_stricmp(key, "TerrainRelief") == 0) c.terrainRelief = std::clamp(std::atoi(val), 0, 2);
    if (_stricmp(key, "TerrainDetail") == 0) c.terrainDetail = std::atoi(val) != 0;
    if (_stricmp(key, "WorldPowerlines") == 0) c.worldPowerlines = std::atoi(val) != 0;
    if (_stricmp(key, "SmartRoads") == 0) c.smartRoads = std::atoi(val) != 0;
    if (_stricmp(key, "BetterDriving") == 0) c.betterDriving = std::atoi(val) != 0;
    if (_stricmp(key, "DrawDistance") == 0) c.drawDistMode = std::atoi(val);
    if (_stricmp(key, "FogMode") == 0) c.fogMode = std::atoi(val);
    if (_stricmp(key, "StarSize") == 0) c.starSize = static_cast<float>(std::atof(val));
    if (_stricmp(key, "ForceGlideOnD3D") == 0) c.forceGlideOnD3D = (std::atoi(val) != 0);
    if (_stricmp(key, "FixCampaignFrontBug") == 0) c.fixCampaignFrontBug = (std::atoi(val) != 0);
    if (_stricmp(key, "CampaignIntelHud") == 0) c.campaignIntelHud = (std::atoi(val) != 0);
    if (_stricmp(key, "InteractiveOpsBoard") == 0) c.interactiveOpsBoard = (std::atoi(val) != 0);
    if (_stricmp(key, "TreelineSpotting") == 0) c.treelineSpotting = (std::atoi(val) != 0);
    if (_stricmp(key, "ShowMapLakes") == 0) c.showMapLakes = (std::atoi(val) != 0);
    if (_stricmp(key, "ExpandedTowns") == 0) c.expandedTowns = (std::atoi(val) != 0);
    if (_stricmp(key, "BallisticLeadMode") == 0) c.ballisticLeadMode = std::atoi(val);
    if (_stricmp(key, "KeepAmmoAfterAiGunner") == 0) c.keepAmmoAfterAiFire = (std::atoi(val) != 0);
    if (_stricmp(key, "ReservePoolForShells") == 0) c.reservePoolForShells = (std::atoi(val) != 0);
    if (_stricmp(key, "RadioChatter") == 0) c.radioChatter = (std::atoi(val) != 0);
    if (_stricmp(key, "SpatialAudio3D") == 0) c.spatialAudio3D = (std::atoi(val) != 0);
    if (_stricmp(key, "LanMultiplayer") == 0) c.lanMultiplayer = (std::atoi(val) != 0);
    if (_stricmp(key, "NetSyncInterval") == 0) c.netSyncInterval = std::atoi(val);
}

void ApplyLightGraphics() {
    g_cfg.daylightShadows = g_cfg.ambientOcclusion = !g_cfg.lightGraphics;
}

void LoadConfig() {
    settings::fixGameCfg("game.cfg");
    FILE* f = std::fopen("m1tp2_recomp.ini", "r");
    if (!f) {
        SaveConfig();
        return;
    }
    char dev[4] = {};
    const bool fixed = GetEnvironmentVariableA("M1TP2_DEV", dev, sizeof dev) && dev[0] == '1';
    if (!fixed && !settings::current(f)) {
        std::fclose(f);
        SaveConfig();
        LogPrintf("[CFG] Settings from an older version replaced with the defaults\n");
        return;
    }
    char line[256], key[128], val[128];
    while (std::fgets(line, sizeof(line), f)) {
        if (!settings::split(line, key, val)) continue;
        settings::read(g_cfg, key, val);
    }
    ApplyLightGraphics();
    if (fixed) {
        std::rewind(f);
        while (std::fgets(line, sizeof(line), f))
            if (settings::split(line, key, val) && val[0]) ReadFixedSetting(key, val);
    }
    std::fclose(f);
    LogPrintf("[CFG] Loaded m1tp2_recomp.ini (%dx%d fs=%d msaa=%dx light=%d campaign=%d skipIntro=%d%s)\n",
              g_cfg.windowWidth, g_cfg.windowHeight, g_cfg.fullscreen, g_cfg.msaaSamples,
              g_cfg.lightGraphics, g_cfg.campaignMode, g_cfg.skipIntro, fixed ? ", dev" : "");
}

void SaveConfig() {
    FILE* f = std::fopen("m1tp2_recomp.ini", "w");
    if (!f) return;
    settings::write(f, g_cfg);
    std::fclose(f);
}

} // namespace m1

extern "C" __declspec(dllexport) void __cdecl M1TP2_RecompInit() {
    m1::LogInit();
    m1::LogPrintf("[BUILD] m1tp2-native %s %s\n", M1TP2_BUILD_TAG, M1TP2_TEST_LABEL);
    m1::LoadConfig();
    AddVectoredExceptionHandler(1, m1::CrashHandler);
    std::signal(SIGABRT, m1::AbortHandler);
    if (!_get_invalid_parameter_handler()) _set_invalid_parameter_handler(m1::InvalidParameter);
    m1::HeapGuardInit();
    m1::VfsModInit();
    m1::CampaignInstallHooks();
    m1::CampaignDirectorInstallHooks();
    m1::objectives::installHooks();
    m1::map_outline::install();
    m1::GunneryInstallHooks();
    m1::CombatAIInstallHooks();
    m1::HelicopterInstallHooks();
    m1::InstallForestCoverHooks();
    m1::WorldDynamicInstallHooks();
    m1::InstallMapLakesHook();
    m1::Install3dzAnglesGuardHook();
    m1::AudioMixerInstallHooks();
    m1::SpatialAudioInstallHooks();
    m1::JoystickSDLInstallHooks();
    m1::VideoSDLInstallHooks();
    m1::GlideGLInstallHooks();
    m1::VehicleDrivingInstallHooks();
    m1::tactics::install();
    m1::DiagnosticsInstallHooks();
    if (m1::RadioInstallHooks()) m1::range::install();
    m1::campaign_worker::install();
    m1::tc_gun::install();
    m1::action_cam::install();
    m1::HitFeedbackInstallHooks();
    m1::RealisticSightInstallHooks();
    m1::NetLanSetBuild(M1TP2_BUILD_GIT_SHA);
    m1::NetLanInstallHooks();
    m1::coop::install();
    m1::LogPrintf("[CORE] All native replacement hooks installed successfully.\n");
}

BOOL WINAPI DllMain(HINSTANCE /*hInst*/, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_DETACH) {
        m1::SpatialAudioShutdown();
        m1::GlideGLShutdown();
        m1::JoystickSDLShutdown();
        m1::VfsModShutdown();
        m1::HeapGuardShutdown();
        m1::LogShutdown();
    }
    return TRUE;
}
