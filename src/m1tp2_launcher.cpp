// M1 Tank Platoon II — Native GUI Launcher (SDL3 + OpenGL 3.3 + Dear ImGui)
// Feature parity with falcon30-native Trilogy Launcher:
//   - Launch Cards: M1 Tank Platoon II (M1TP2_bin.exe Win11 EmulateHeap bypass) & War College (DSG)
//   - Direct Manuals & Docs Links: Official PDF Manual, v1.2 Patch Notes, Original ReadMe, Mods Folder
//   - Built-in Quickstart Keyboard Layout Image Viewer (docs\M1TP2_Quickstart_Keys.png)
//   - Live 2-way m1tp2_recomp.ini Quick Launch Settings (Graphics, Widescreen, Gunnery Mouse, FCS Lead, Campaign)
//   - CLI flags: --launcher | --no-launcher / --play | --war-college / -w

#define NET_LAN_ENABLE_PROBE
#include "net_lan_proto.h"
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <imgui.h>
#include "build_info.h"
#include "campaign_styles.h"
#include "loadout.h"
#include "settings.h"
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "launcher_desk.h"
#include "range_controls.h"

namespace {

constexpr const char* kLauncherVersion = "2.0.2";
constexpr const char* kGithubLatestUrl = "https://api.github.com/repos/ajalberd/m1tp2-native/releases/latest";

// Same fields and defaults as Config in common.h; settings.h reads and writes both.
struct LauncherCfg {
    int   windowWidth           = 0;
    int   windowHeight          = 0;
    bool  fullscreen            = true;
    bool  vsync                 = true;
    int   msaaSamples           = 4;
    bool  lightGraphics         = false;
    bool  linearFilter2D        = true;
    float gamma                 = 1.0f;
    bool  showStatsHud          = false;
    bool  skipIntro             = true;
    bool  showLauncherOnStartup = true;
    bool  checkForUpdates       = true;
    bool  enableMods            = true;
    int   campaignMode          = 2;    // 0=Original, 2=Dynamic
    int   campaignStyle         = 6; // Classic 98
    int   campaignZoom          = 100;
    int   ammoLoad[4]           = {20, 12, 4, 4};
    int   gunnerMouseMode       = 0;    // 0=smooth stick, 1=direct
    float gunnerMouseSens       = 1.0f;
    bool  lockMouse             = true;
    bool  commanderGun          = true;
    bool  commanderVoice        = true;
    int   muteCrewOutside       = 1;
    bool  radioSubtitles        = true;
    bool  disableJoystick       = true;
    std::string joyDeviceName   = "Auto";
    int   joyAxisX              = 0;
    int   joyAxisY              = 1;
    int   joyAxisZ              = 2;
    int   joyAxisR              = 3;
    bool  joyInvertX            = false;
    bool  joyInvertY            = false;
    bool  joyInvertZ            = false;
    bool  joyInvertR            = false;
    float joyDeadzone           = 0.08f;
    int   joyBtn1               = 0;
    int   joyBtn2               = 1;
    int   joyBtn3               = 2;
    int   joyBtn4               = 3;
    bool  audioMute             = false;
    float audioMasterVol        = 1.0f;
    float audioMusicVol         = 1.0f;
    float audioSfxVol           = 1.0f;
    float audioEngineVol        = 1.0f;
    float audioVoiceVol         = 1.0f;
    int   netPort               = 47710;
    char  netJoinAddress[128]   = "";
    char  netPlayerName[16]     = "";
    bool  lanPlayerTags         = true;
};

// The two parts of the stock game.cfg the launcher sets: menu music and the player's name.
struct StockGameCfg {
    bool loaded = false;
    bool dirty  = false;
    bool music  = false;
    uint8_t raw[38] = {};
    void setName(const char* name) {
        std::memset(raw + 29, 0, 9);
        std::strncpy(reinterpret_cast<char*>(raw + 29), name, 8);
        dirty = loaded;
    }
};

static bool LoadStockGameCfg(const std::string& path, StockGameCfg& g) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    g.loaded = std::fread(g.raw, 1, sizeof g.raw, f) == sizeof g.raw;
    std::fclose(f);
    int32_t music = 0;
    std::memcpy(&music, g.raw, 4);
    g.music = music != 0;
    return g.loaded;
}

static void SaveStockGameCfg(const std::string& path, StockGameCfg& g) {
    if (!g.loaded || !g.dirty) return;
    const int32_t music = g.music;
    std::memcpy(g.raw, &music, 4);
    FILE* f = std::fopen(path.c_str(), "r+b");
    if (!f) return;
    std::fwrite(g.raw, 1, sizeof g.raw, f);
    std::fclose(f);
}

static bool FileExists(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void SaveIni(const std::string& path, const LauncherCfg& c);

// Returns true when settings from an older version were replaced with the defaults.
static bool LoadIni(const std::string& path, LauncherCfg& c) {
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    if (!m1::settings::current(f)) {
        std::fclose(f);
        SaveIni(path, c);
        return true;
    }
    char line[256], key[128], val[128];
    while (std::fgets(line, sizeof line, f))
        if (m1::settings::split(line, key, val)) m1::settings::read(c, key, val);
    std::fclose(f);
    return false;
}

static void SaveIni(const std::string& path, const LauncherCfg& c) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return;
    m1::settings::write(f, c);
    std::fclose(f);
}

static bool LaunchMainGame(const std::string& dir) {
    std::string origExe = dir + "\\M1TP2.exe";
    std::string binExe  = dir + "\\M1TP2_bin.exe";
    if (!FileExists(binExe)) {
        if (!CreateHardLinkA(binExe.c_str(), origExe.c_str(), nullptr)) {
            if (!CopyFileA(origExe.c_str(), binExe.c_str(), FALSE)) {
                MessageBoxA(nullptr, "Could not locate M1TP2.exe in the game directory.",
                            "M1TP2 Native Launcher", MB_ICONERROR);
                return false;
            }
        }
    }
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    if (!CreateProcessA(binExe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        MessageBoxA(nullptr, "Failed to launch M1TP2_bin.exe.", "M1TP2 Native Launcher", MB_ICONERROR);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static bool LaunchWarCollege(const std::string& dir) {
    std::string dsgDir  = dir + "\\Dsg";
    std::string omoExe  = dir + "\\Dsg\\OMOPLAY.EXE";
    std::string staFile = dir + "\\Dsg\\M1DSG.sta";

    if (!FileExists(omoExe)) {
        MessageBoxA(nullptr, "War College (Dsg\\OMOPLAY.EXE) was not found in this installation.",
                    "M1TP2 Native Launcher", MB_ICONERROR);
        return false;
    }

    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);

    // 1. Prefer GOG's bundled BoxedWine FIRST: GOG pre-installed 16-bit QuickTime for Windows (QTW)
    //    inside BoxedWine's Wine prefix, which OMOPLAY.EXE requires to play War College movies.
    std::string bwDir = dir + "\\Boxedwine";
    std::string bwExe = dir + "\\Boxedwine\\x64\\BoxedWine.exe";
    if (!FileExists(bwExe)) bwExe = dir + "\\Boxedwine\\x86\\BoxedWine.exe";
    if (FileExists(bwExe)) {
        char cmd[MAX_PATH * 3];
        std::snprintf(cmd, sizeof(cmd),
            "\"%s\" -title \"M1 Tank Platoon II - War College\" -root \"./FileSystems/root\" "
            "-resolution 1024x768 -env BOXED_DD_AUTOREFRESH=1 -zip ./FileSystems/Wine-6.0b.zip "
            "../Dsg/OMOPLAY.EXE M1DSG.sta",
            bwExe.c_str());
        if (CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, bwDir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
    }

    // 2. Fallback to otvdmw.exe (for Retail CD installs without BoxedWine; requires Dsg\QT16.EXE installed)
    char otvdm[MAX_PATH] = {};
    std::string localOtvdm = dir + "\\otvdmw.exe";
    if (FileExists(localOtvdm)) {
        lstrcpynA(otvdm, localOtvdm.c_str(), MAX_PATH);
    } else if (SearchPathA(nullptr, "otvdmw.exe", nullptr, MAX_PATH, otvdm, nullptr) == 0) {
        otvdm[0] = '\0';
    }
    if (otvdm[0]) {
        char cmd[MAX_PATH * 3];
        std::snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\" \"%s\"", otvdm, omoExe.c_str(), staFile.c_str());
        if (CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, dsgDir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
    }

    MessageBoxA(nullptr,
        "War College (Dsg\\OMOPLAY.EXE) is a 16-bit Windows 3.1 application.\n"
        "Install otvdm (winevdm) or keep the GOG Boxedwine folder to launch it on 64-bit Windows.",
        "M1TP2 Native Launcher", MB_ICONINFORMATION);
    return false;
}

static GLuint UploadTexture(const unsigned char* px, int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    using GenMipFn = void (APIENTRY *)(GLenum);
    auto genMip = reinterpret_cast<GenMipFn>(SDL_GL_GetProcAddress("glGenerateMipmap"));
    if (genMip) {
        genMip(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static GLuint LoadPngTexture(const std::string& path, int& outW, int& outH) {
    outW = outH = 0;
    if (!FileExists(path)) return 0;
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return 0;
    }
    GLuint tex = UploadTexture(px, w, h);
    stbi_image_free(px);
    outW = w;
    outH = h;
    return tex;
}

static void ApplyLauncherTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding   = 0.0f;
    st.ChildRounding    = 2.0f;
    st.FrameRounding    = 2.0f;
    st.GrabRounding     = 4.0f;
    st.FramePadding     = ImVec2(8.0f, 5.0f);
    st.ItemSpacing      = ImVec2(10.0f, 7.0f);

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg] = {0.052f,0.072f,0.065f,1};
    c[ImGuiCol_ChildBg] = {0.088f,0.116f,0.10f,1};
    c[ImGuiCol_Border] = {0.27f,0.32f,0.26f,1};
    c[ImGuiCol_FrameBg] = {0.13f,0.17f,0.14f,1};
    c[ImGuiCol_FrameBgHovered] = {0.20f,0.26f,0.21f,1};
    c[ImGuiCol_FrameBgActive] = {0.25f,0.32f,0.23f,1};
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_TabSelectedOverline] = launcher::sand;
    c[ImGuiCol_SliderGrabActive] = {1,.91f,.69f,1};
    c[ImGuiCol_TextDisabled] = {0.62f,0.68f,0.61f,1};
    c[ImGuiCol_Button] = c[ImGuiCol_Tab] = c[ImGuiCol_Header] = {0.18f,0.24f,0.19f,1};
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_TabHovered] = c[ImGuiCol_HeaderHovered] = {0.3f,0.39f,0.29f,1};
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_TabSelected] = c[ImGuiCol_HeaderActive] = {0.28f,0.33f,0.21f,1};
    c[ImGuiCol_PlotLines] = launcher::sand;
    c[ImGuiCol_PlotHistogram] = {0.27f,0.46f,0.33f,1};
}

// ==================== Native WinHTTP + BCrypt SHA-256 GitHub Auto-Updater ====================

enum class UpdatePhase : int {
    Idle = 0,
    Checking,
    UpToDate,
    Available,
    Downloading,
    Verifying,
    ReadyToInstall,
    Error,
};

struct UpdaterState {
    std::atomic<int>      phase{static_cast<int>(UpdatePhase::Idle)};
    std::atomic<bool>     cancel{false};
    std::atomic<uint64_t> dlBytes{0};
    std::atomic<uint64_t> dlTotal{0};

    std::mutex  mtx;
    std::string latestTag;
    std::string releaseUrl;
    std::string setupUrl;
    std::string setupName;
    std::string sumsUrl;
    std::string downloadedExe;
    std::string verifiedHash;
    std::string errorMsg;
};

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static bool ParseSemVer(const std::string& tag, int& maj, int& min, int& pat, std::string& pre) {
    maj = min = pat = 0;
    pre.clear();
    const char* p = tag.c_str();
    while (*p && (*p == 'v' || *p == 'V' || *p == ' ')) ++p;
    if (std::sscanf(p, "%d.%d.%d", &maj, &min, &pat) < 2) return false;
    const char* dash = std::strchr(p, '-');
    if (dash && dash[1]) pre = dash + 1;
    return true;
}

static bool IsNewerSemVer(const std::string& remoteTag, const std::string& localVer) {
    int rMaj, rMin, rPat, lMaj, lMin, lPat;
    std::string rPre, lPre;
    if (!ParseSemVer(remoteTag, rMaj, rMin, rPat, rPre)) return false;
    if (!ParseSemVer(localVer,  lMaj, lMin, lPat, lPre)) return false;
    if (rMaj != lMaj) return rMaj > lMaj;
    if (rMin != lMin) return rMin > lMin;
    if (rPat != lPat) return rPat > lPat;
    // SemVer pre-release ordering: 2.0.0-rc.1 < 2.0.0-rc.2 < 2.0.0 (final release)
    if (lPre.empty()) return false;
    if (rPre.empty()) return true;
    return rPre > lPre;
}

static bool WinHttpFetch(const std::string& url,
                         std::string* outStr,
                         const std::string* outFilePath,
                         const std::shared_ptr<UpdaterState>& st,
                         std::string& errOut) {
    std::wstring wurl = Utf8ToWide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {};
    wchar_t pathBuf[2048] = {};
    uc.lpszHostName     = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath      = pathBuf;
    uc.dwUrlPathLength  = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        errOut = "Invalid URL";
        return false;
    }

    std::wstring ua = L"m1tp2-native/" + Utf8ToWide(kLauncherVersion) + L"+" + Utf8ToWide(M1TP2_BUILD_GIT_SHA);
    HINTERNET hSess = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) {
        hSess = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSess) { errOut = "WinHttpOpen failed"; return false; }

    WinHttpSetTimeouts(hSess, 5000, 5000, 10000, 20000);
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSess, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    HINTERNET hConn = WinHttpConnect(hSess, hostBuf, uc.nPort, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSess);
        errOut = "Connection failed";
        return false;
    }

    DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", pathBuf, nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hReq) {
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        errOut = "Request creation failed";
        return false;
    }

    const wchar_t* hdrs = L"Accept: application/vnd.github+json\r\n";
    BOOL ok = WinHttpSendRequest(hReq, hdrs, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
              && WinHttpReceiveResponse(hReq, nullptr);
    if (!ok) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        errOut = "Network unreachable";
        return false;
    }

    DWORD status = 0, statusSz = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSz, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        errOut = "HTTP " + std::to_string(status);
        return false;
    }

    if (outFilePath && st) {
        wchar_t lenBuf[64] = {};
        DWORD lenSz = sizeof(lenBuf);
        if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH,
                                WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSz, WINHTTP_NO_HEADER_INDEX)) {
            st->dlTotal.store(static_cast<uint64_t>(_wcstoui64(lenBuf, nullptr, 10)));
        }
        st->dlBytes.store(0);
    }

    FILE* fp = nullptr;
    if (outFilePath) {
        fp = std::fopen(outFilePath->c_str(), "wb");
        if (!fp) {
            WinHttpCloseHandle(hReq);
            WinHttpCloseHandle(hConn);
            WinHttpCloseHandle(hSess);
            errOut = "Failed to open temp file";
            return false;
        }
    }

    std::vector<char> buf(65536);
    bool success = true;
    while (true) {
        if (st && st->cancel.load()) { success = false; errOut = "Cancelled"; break; }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail)) { success = false; errOut = "Read error"; break; }
        if (avail == 0) break;
        DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
        DWORD got = 0;
        if (!WinHttpReadData(hReq, buf.data(), toRead, &got)) { success = false; errOut = "Download interrupted"; break; }
        if (got == 0) break;
        if (outStr && outStr->size()+got>2*1024*1024) { success=false; errOut="Metadata too large"; break; }
        if (fp && st->dlBytes.load()+got>128*1024*1024) { success=false; errOut="Installer too large"; break; }
        if (outStr) outStr->append(buf.data(), got);
        if (fp) {
            if (std::fwrite(buf.data(), 1, got, fp) != got) { success = false; errOut = "Disk write failed"; break; }
            if (st) st->dlBytes.fetch_add(got);
        }
    }

    if (fp && std::fclose(fp)) { success=false; errOut="Disk write failed"; }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    if (!success && outFilePath) DeleteFileA(outFilePath->c_str());
    return success;
}

static bool ExtractJsonStringField(const std::string& json, const std::string& key, size_t startPos,
                                   std::string& outVal, size_t* outNextPos = nullptr) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat, startPos);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return false;
    ++pos;
    std::string val;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            ++pos;
        }
        val.push_back(json[pos++]);
    }
    outVal = val;
    if (outNextPos) *outNextPos = (pos < json.size()) ? (pos + 1) : pos;
    return true;
}

static bool ComputeFileSha256Hex(const std::string& path, std::string& outHex) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;

    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            std::vector<uint8_t> buf(65536);
            bool ioOk = true;
            while (size_t rd = std::fread(buf.data(), 1, buf.size(), f)) {
                if (BCryptHashData(hHash, buf.data(), static_cast<ULONG>(rd), 0) != 0) {
                    ioOk = false;
                    break;
                }
            }
            uint8_t digest[32] = {};
            if (ioOk && !std::ferror(f) && BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                char hex[65];
                for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 2, 3, "%02x", digest[i]);
                outHex = hex;
                ok = true;
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    std::fclose(f);
    return ok;
}

static void StartUpdateCheck(const std::shared_ptr<UpdaterState>& st) {
    int cur = st->phase.load();
    if (cur == static_cast<int>(UpdatePhase::Checking) ||
        cur == static_cast<int>(UpdatePhase::Downloading) ||
        cur == static_cast<int>(UpdatePhase::Verifying)) {
        return;
    }
    st->phase.store(static_cast<int>(UpdatePhase::Checking));
    std::thread([st]() {
        std::string body, err;
        if (!WinHttpFetch(kGithubLatestUrl, &body, nullptr, st, err)) {
            if (!st->cancel.load()) {
                std::lock_guard<std::mutex> lk(st->mtx);
                st->errorMsg = err;
                st->phase.store(static_cast<int>(UpdatePhase::Error));
            }
            return;
        }
        std::string tag, htmlUrl;
        if (!ExtractJsonStringField(body, "tag_name", 0, tag)) {
            std::lock_guard<std::mutex> lk(st->mtx);
            st->errorMsg = "Could not parse release tag";
            st->phase.store(static_cast<int>(UpdatePhase::Error));
            return;
        }
        const std::string releases="https://github.com/ajalberd/m1tp2-native/releases/";
        const auto prefix=releases+"download/"+tag+"/";
        const auto file="M1TP2-Native-Setup-"+tag+".exe";
        htmlUrl=releases+"tag/"+tag;
        std::string setupUrl, setupName, sumsUrl, dlUrl;
        size_t scanPos=body.find("\"assets\"");
        while (scanPos!=std::string::npos &&
               ExtractJsonStringField(body,"browser_download_url",scanPos,dlUrl,&scanPos)) {
            if (dlUrl==prefix+file) { setupUrl=dlUrl; setupName=file; }
            if (dlUrl==prefix+"SHA256SUMS.txt") sumsUrl=dlUrl;
        }
        std::lock_guard<std::mutex> lk(st->mtx);
        st->latestTag  = tag;
        st->releaseUrl = htmlUrl;
        st->setupUrl   = setupUrl;
        st->setupName  = setupName;
        st->sumsUrl    = sumsUrl;
        if (tag.size()>32 || !tag.starts_with('v') || tag.find_first_not_of("0123456789.",1)!=std::string::npos) {
            st->errorMsg="Unexpected release tag";
            st->phase.store(static_cast<int>(UpdatePhase::Error));
        } else if (IsNewerSemVer(tag,kLauncherVersion) && (setupUrl.empty() || sumsUrl.empty())) {
            st->errorMsg="Missing installer or checksums";
            st->phase.store(static_cast<int>(UpdatePhase::Error));
        } else if (IsNewerSemVer(tag, kLauncherVersion)) {
            st->phase.store(static_cast<int>(UpdatePhase::Available));
        } else {
            st->phase.store(static_cast<int>(UpdatePhase::UpToDate));
        }
    }).detach();
}

static void StartUpdateDownload(const std::shared_ptr<UpdaterState>& st) {
    std::string setupUrl, setupName, sumsUrl;
    {
        std::lock_guard<std::mutex> lk(st->mtx);
        setupUrl  = st->setupUrl;
        setupName = st->setupName;
        sumsUrl   = st->sumsUrl;
    }
    if (setupUrl.empty() || setupName.empty()) return;

    st->phase.store(static_cast<int>(UpdatePhase::Downloading));
    std::thread([st, setupUrl, setupName, sumsUrl]() {
        auto fail=[&](std::string error) {
            std::lock_guard<std::mutex> lk(st->mtx);
            st->errorMsg=error;
            st->phase.store(static_cast<int>(UpdatePhase::Error));
        };
        std::string sums, err;
        if (sumsUrl.empty() || !WinHttpFetch(sumsUrl,&sums,nullptr,st,err))
            return fail("No checksums. Update stopped.");
        std::string expected=launcher::Checksum(sums,setupName);
        if (expected.empty()) return fail("No unique installer checksum.");
        char temp[MAX_PATH]{}, unique[MAX_PATH]{};
        DWORD len=GetTempPathA(MAX_PATH,temp);
        if (!len || len>MAX_PATH-16 || !GetTempFileNameA(temp,"M1T",0,unique))
            return fail("Temp path unavailable");
        std::string folder=std::string(unique)+".update";
        DeleteFileA(unique);
        std::string dest=folder+"\\"+setupName;
        if (dest.size()>=MAX_PATH || !CreateDirectoryA(folder.c_str(),nullptr))
            return fail("Cannot create update directory");
        if (!WinHttpFetch(setupUrl,nullptr,&dest,st,err)) {
            RemoveDirectoryA(folder.c_str());
            return fail("Download failed: "+err);
        }
        st->phase.store(static_cast<int>(UpdatePhase::Verifying));
        std::string actual;
        if (!ComputeFileSha256Hex(dest,actual) || _stricmp(actual.c_str(),expected.c_str()) || st->cancel.load()) {
            DeleteFileA(dest.c_str());
            RemoveDirectoryA(folder.c_str());
            return fail("SHA-256 verification failed");
        }
        std::lock_guard<std::mutex> lk(st->mtx);
        st->downloadedExe=dest;
        st->verifiedHash=actual;
        st->phase.store(static_cast<int>(UpdatePhase::ReadyToInstall));
    }).detach();
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR lpCmd, int) {
    char dirBuf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, dirBuf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 1;
    std::string dir(dirBuf);
    size_t sl = dir.find_last_of("\\/");
    if (sl != std::string::npos) dir.resize(sl);
    SetCurrentDirectoryA(dir.c_str());

    bool forceLauncher = false;
    bool skipLauncher  = false;
    bool warCollegeCli = false;
    if (lpCmd) {
        auto hasFlag = [&](const char* flag) {
            const char* p = lpCmd;
            size_t flen = std::strlen(flag);
            while ((p = std::strstr(p, flag)) != nullptr) {
                bool leftOk  = (p == lpCmd || std::isspace(static_cast<unsigned char>(p[-1])));
                bool rightOk = (p[flen] == '\0' || std::isspace(static_cast<unsigned char>(p[flen])));
                if (leftOk && rightOk) return true;
                p += flen;
            }
            return false;
        };
        if (hasFlag("--war-college") || hasFlag("-w")) warCollegeCli = true;
        if (hasFlag("--launcher"))                     forceLauncher = true;
        if (hasFlag("--no-launcher") || hasFlag("--play")) skipLauncher = true;
    }

    if (warCollegeCli) {
        return LaunchWarCollege(dir) ? 0 : 1;
    }

    std::string iniPath = dir + "\\m1tp2_recomp.ini";
    LauncherCfg cfg;
    const bool settingsReplaced = LoadIni(iniPath, cfg);

    std::string stockCfgPath = dir + "\\game.cfg";
    StockGameCfg stockCfg;
    LoadStockGameCfg(stockCfgPath, stockCfg);

    bool hasGame       = FileExists(dir + "\\M1TP2.exe");
    bool hasWarCollege = FileExists(dir + "\\Dsg\\OMOPLAY.EXE");
    bool hasManualPdf  = FileExists(dir + "\\M1_Tank_Platoon_II_Manual.pdf");
    bool hasPatchTxt   = FileExists(dir + "\\M1TP2Readme.txt");
    bool hasReadmeTxt  = FileExists(dir + "\\ReadMe.txt");

    std::string keysPngPath = dir + "\\docs\\M1TP2_Quickstart_Keys.png";
    if (!FileExists(keysPngPath)) keysPngPath = dir + "\\recomp\\docs\\M1TP2_Quickstart_Keys.png";
    if (!FileExists(keysPngPath)) keysPngPath = dir + "\\M1TP2_Quickstart_Keys.png";
    bool hasKeysPng = FileExists(keysPngPath);

    if (lpCmd && (std::strstr(lpCmd,"--reference") || std::strstr(lpCmd,"--campaign-report") || std::strstr(lpCmd,"--mods")))
        forceLauncher=true;
    if (!forceLauncher && hasGame && (skipLauncher || !cfg.showLauncherOnStartup)) {
        return LaunchMainGame(dir) ? 0 : 1;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_JOYSTICK)) {
        // Fallback: if SDL video fails for any reason, launch directly
        return hasGame ? (LaunchMainGame(dir) ? 0 : 1) : 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_Window* win = SDL_CreateWindow(
        "M1 Tank Platoon II — Native Launcher",
        1120, 860,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) {
        SDL_Quit();
        return hasGame ? (LaunchMainGame(dir) ? 0 : 1) : 1;
    }
    SDL_SetWindowMinimumSize(win,880,640);
    SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_GLContext glCtx = SDL_GL_CreateContext(win);
    SDL_GL_MakeCurrent(win, glCtx);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    // Load crisp TrueType font baked at high res (28px) so maximizing on 1440p/21:9/4K stays razor-sharp
    float baseFontScale = 1.0f;
    const char* fontCandidates[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "C:\\Windows\\Fonts\\tahoma.ttf"
    };
    for (const char* fp : fontCandidates) {
        if (FileExists(fp)) {
            if (io.Fonts->AddFontFromFileTTF(fp, 28.0f)) {
                baseFontScale = 15.5f / 28.0f;
                break;
            }
        }
    }

    ApplyLauncherTheme();
    const ImGuiStyle baseStyle = ImGui::GetStyle();
    ImGui_ImplSDL3_InitForOpenGL(win, glCtx);
    ImGui_ImplOpenGL3_Init("#version 330 core");

    int keysW = 0, keysH = 0;
    GLuint keysTex = hasKeysPng ? LoadPngTexture(keysPngPath, keysW, keysH) : 0;

    launcher::Desk desk;
    desk.load(dir);
    bool reportCli = lpCmd && std::strstr(lpCmd, "--campaign-report");
    bool modsCli   = lpCmd && std::strstr(lpCmd, "--mods");
    desk.open = reportCli || modsCli || (lpCmd && std::strstr(lpCmd, "--reference"));
    desk.tab  = modsCli ? 2 : (reportCli ? 1 : 0);
    GLuint art[2]{};
    for (int i=0; i<2; ++i) {
        auto pcx=launcher::Read(dir+(i ? "\\Art\\PICS\\CAMPGN.PCX" : "\\Art\\PICS\\MAIN.PCX"),1024*1024);
        auto pixels=launcher::MenuArt(pcx);
        if (!pixels.empty()) art[i]=UploadTexture(pixels.data(),640,480);
    }

    int   selCard       = 0; // 0 = M1TP2, 1 = War College
    bool  showKeysModal = false;
    float keysZoom      = 0.0f; // 0.0 = Fit to Window, >0 = manual scale factor (1.0 = native 1920x1080)
    m1::range::Setup rangeSetup;
    rangeSetup.maneuver = true;
    m1::range::load(rangeSetup, dir + "\\");
    bool rangeModal = false;
    int   launchChoice  = -1; // -1=none, 0=M1TP2, 1=WarCollege, 2=Quit, 3=Range, 4=LanHost, 5=LanJoin, 6=LanRange
    std::string statusNote = settingsReplaced ? "Settings reset for v2.0. Check sound and controls." : "";

    // Async LAN browser / direct-IP probe state
    struct LanBrowserState {
        std::mutex mtx;
        std::atomic<bool> scanning{false};
        std::vector<m1::netproto::ProbeResult> results;
        std::string status = "Find games searches your network. Check host tries one address.";
    };
    auto lanState = std::make_shared<LanBrowserState>();
    int selLanIdx = -1;
    int selLanTank = 0; // 2..4 (0 = auto/unassigned)
    std::string joinTargetAddr;
    bool lanWaitingForLobby = false;
    std::string lanWaitTarget;
    uint16_t lanWaitPort = 47710;
    int lanWaitTank = 0;
    DWORD lanWaitNextProbe = 0;
    auto StartLanProbe = [&](const std::string& directText, int defPort, bool broadcast) {
        if (lanState->scanning.exchange(true)) return;
        {
            std::lock_guard<std::mutex> lk(lanState->mtx);
            lanState->status = broadcast ? "Searching..." : "Checking the host...";
        }
        std::vector<std::string> hosts;
        size_t pos = 0;
        while (pos < directText.size()) {
            size_t end = directText.find_first_of(",; ", pos);
            if (end == std::string::npos) end = directText.size();
            std::string item = directText.substr(pos, end - pos);
            pos = end + 1;
            if (!item.empty()) hosts.push_back(item);
        }
        std::thread([lanState, hosts, defPort, broadcast]() {
            auto found = m1::netproto::ProbeLan(hosts, static_cast<uint16_t>(std::clamp(defPort, 1024, 65535)),
                                                broadcast, M1TP2_BUILD_GIT_SHA, broadcast ? 600 : 450);
            {
                std::lock_guard<std::mutex> lk(lanState->mtx);
                lanState->results = std::move(found);
                if (lanState->results.empty())
                    lanState->status = "No answer. Check the host's address, port and firewall.";
                else
                    lanState->status = "Found " + std::to_string(lanState->results.size()) + " game(s). Double-click to join.";
            }
            lanState->scanning.store(false);
        }).detach();
    };

    bool runningInstaller=false;
    auto updater = std::make_shared<UpdaterState>();
    if (cfg.checkForUpdates) {
        StartUpdateCheck(updater);
    }

    // Live SDL3 Joystick / HOTAS tester & binder state
    struct JoyEntry {
        SDL_JoystickID id = 0;
        std::string    name;
    };
    std::vector<JoyEntry> joyDevices;
    SDL_Joystick*         activeJoy      = nullptr;
    SDL_JoystickID        activeJoyId    = 0;
    int                   bindingBtnSlot = -1; // -1=none, 0..3 = waiting for button press for M1TP2 Btn 1..4
    bool                  prevBtnState[32] = {};

    auto RefreshJoyList = [&]() {
        joyDevices.clear();
        int cnt = 0;
        if (SDL_JoystickID* ids = SDL_GetJoysticks(&cnt)) {
            for (int i = 0; i < cnt; ++i) {
                const char* nm = SDL_GetJoystickNameForID(ids[i]);
                joyDevices.push_back({ ids[i], nm ? nm : ("Joystick #" + std::to_string(i + 1)) });
            }
            SDL_free(ids);
        }
        // Pick matching joystick to open for live testing
        SDL_JoystickID wantId = 0;
        if (!joyDevices.empty()) {
            bool isAuto = (cfg.joyDeviceName.empty() || _stricmp(cfg.joyDeviceName.c_str(), "Auto") == 0);
            if (!isAuto) {
                for (const auto& d : joyDevices) {
                    if (_stricmp(d.name.c_str(), cfg.joyDeviceName.c_str()) == 0) {
                        wantId = d.id;
                        break;
                    }
                }
            }
            if (wantId == 0) wantId = joyDevices[0].id;
        }
        if (wantId != activeJoyId) {
            if (activeJoy) { SDL_CloseJoystick(activeJoy); activeJoy = nullptr; }
            activeJoyId = 0;
            if (wantId != 0) {
                activeJoy = SDL_OpenJoystick(wantId);
                if (activeJoy) activeJoyId = wantId;
            }
            std::memset(prevBtnState, 0, sizeof(prevBtnState));
        }
    };
    RefreshJoyList();

    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                launchChoice = 2;
                running = false;
            }
            if (ev.type == SDL_EVENT_JOYSTICK_ADDED || ev.type == SDL_EVENT_JOYSTICK_REMOVED) {
                RefreshJoyList();
            }
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (rangeModal) continue; // ImGui owns keys inside the range setup modal
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (desk.open) {
                        desk.open=false;
                    } else if (bindingBtnSlot >= 0) {
                        bindingBtnSlot = -1;
                    } else if (showKeysModal) {
                        showKeysModal = false;
                    } else {
                        launchChoice = 2;
                        running = false;
                    }
                } else if (!desk.open && !showKeysModal && !ImGui::GetIO().WantTextInput && ev.key.scancode == SDL_SCANCODE_LEFT) {
                    selCard = 0;
                } else if (!desk.open && !showKeysModal && !ImGui::GetIO().WantTextInput && ev.key.scancode == SDL_SCANCODE_RIGHT) {
                    selCard = 1;
                } else if (!desk.open && !showKeysModal && !ImGui::GetIO().WantTextInput &&
                           (ev.key.scancode == SDL_SCANCODE_RETURN || ev.key.scancode == SDL_SCANCODE_KP_ENTER)) {
                    if ((selCard == 0 && hasGame) || (selCard == 1 && hasWarCollege)) {
                        launchChoice = selCard;
                        running = false;
                    }
                }
            }
        }

        int winW = 1080, winH = 790;
        SDL_GetWindowSizeInPixels(win, &winW, &winH);
        glViewport(0, 0, winW, winH);
        glClearColor(0.045f, 0.065f, 0.095f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();

        // Dynamically scale the entire launcher proportionally with window size
        const float dispW = std::max(320.0f, io.DisplaySize.x);
        const float dispH = std::max(240.0f, io.DisplaySize.y);
        const float s = std::clamp(std::min(dispW / 1120.0f, dispH / 860.0f), 0.78f, 2.50f);
        auto S = [s](float v) { return v * s; };

        ImGuiStyle& curStyle = ImGui::GetStyle();
        curStyle = baseStyle;
        curStyle.ScaleAllSizes(s);
        io.FontGlobalScale = baseFontScale * s;

        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(dispW, dispH));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(24.0f), S(18.0f)));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

        if (ImGui::Begin("##M1TP2NativeLauncher", nullptr, flags)) {
            const float availW        = ImGui::GetContentRegionAvail().x;
            // Full-width layout for Quickstart Keyboard viewer; proportionally scaled 1020*s layout for main launcher
            const float contentW      = showKeysModal ? availW : std::min(availW, S(1060.0f));
            const float leftPad       = std::max(0.0f, (availW - contentW) * 0.5f);
            if (leftPad > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + leftPad);
            const float contentRightX = ImGui::GetCursorPosX() + contentW;

            ImGui::BeginGroup();

            // Header Banner
            ImGui::SetWindowFontScale(1.50f);
            ImGui::TextColored(launcher::sand, "M1 TANK PLATOON II");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.90f, 0.94f, 0.98f, 1.0f), "NATIVE LAUNCHER");
            ImGui::SetWindowFontScale(1.0f);
            ImGui::SameLine(0.0f, S(10.0f));
            ImGui::TextColored(ImVec4(0.55f, 0.66f, 0.78f, 1.0f), "v%s (%s)", kLauncherVersion, M1TP2_BUILD_GIT_SHA);

            // Non-intrusive GitHub Release Auto-Update Banner (top-right of header)
            {
                auto uPhase = static_cast<UpdatePhase>(updater->phase.load());
                if (uPhase == UpdatePhase::ReadyToInstall) {
                    ImGui::SameLine();
                    ImGui::SetCursorPosX(contentRightX-S(245));
                    if (ImGui::Button("Verified  /  Install and restart",{S(245),S(28)})) {
                        std::string exePath;
                        {
                            std::lock_guard<std::mutex> lk(updater->mtx);
                            exePath = updater->downloadedExe;
                        }
                        SaveIni(iniPath, cfg);
                        SaveStockGameCfg(stockCfgPath, stockCfg);
                        char cmdBuf[MAX_PATH * 4];
                        std::snprintf(cmdBuf, sizeof(cmdBuf), "\"%s\" /S /W=%lu /R /D=\"%s\"",
                                      exePath.c_str(), static_cast<unsigned long>(GetCurrentProcessId()), dir.c_str());
                        STARTUPINFOA si{};
                        PROCESS_INFORMATION pi{};
                        si.cb = sizeof(si);
                        // Hold a read-only shared handle through process creation.
                        HANDLE lock=CreateFileA(exePath.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                                OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
                        std::string actual;
                        if (lock!=INVALID_HANDLE_VALUE && ComputeFileSha256Hex(exePath,actual) &&
                            actual==updater->verifiedHash &&
                            CreateProcessA(exePath.c_str(), cmdBuf, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                            CloseHandle(pi.hThread);
                            CloseHandle(pi.hProcess);
                            runningInstaller=true;
                            launchChoice = 2;
                            running = false;
                        } else {
                            std::lock_guard<std::mutex> lk(updater->mtx);
                            updater->errorMsg = "Failed to launch updater executable";
                            updater->phase.store(static_cast<int>(UpdatePhase::Error));
                        }
                        if (lock!=INVALID_HANDLE_VALUE) CloseHandle(lock);
                    }
                } else if (uPhase == UpdatePhase::Available) {
                    std::string tag, relUrl;
                    {
                        std::lock_guard<std::mutex> lk(updater->mtx);
                        tag = updater->latestTag;
                        relUrl = updater->releaseUrl;
                    }
                    float updBtnW   = S(165.0f);
                    float notesBtnW = S(84.0f);
                    float rightW    = updBtnW + notesBtnW + S(8.0f);
                    ImGui::SameLine();
                    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + S(10.0f), contentRightX - rightW));
                    ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.14f, 0.56f, 0.28f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.68f, 0.35f, 1.0f));
                    char lbl[64];
                    std::snprintf(lbl, sizeof(lbl), "Download %s", tag.c_str());
                    if (ImGui::Button(lbl, ImVec2(updBtnW, S(28.0f)))) {
                        StartUpdateDownload(updater);
                    }
                    ImGui::PopStyleColor(2);
                    ImGui::SameLine(0.0f, S(8.0f));
                    if (ImGui::Button("Notes", ImVec2(notesBtnW, S(28.0f))) && !relUrl.empty()) {
                        ShellExecuteA(nullptr, "open", relUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                } else if (uPhase == UpdatePhase::Downloading || uPhase == UpdatePhase::Verifying) {
                    uint64_t got = updater->dlBytes.load();
                    uint64_t tot = updater->dlTotal.load();
                    float frac = (uPhase == UpdatePhase::Verifying) ? 1.0f
                               : ((tot > 0) ? static_cast<float>(static_cast<double>(got) / static_cast<double>(tot)) : 0.0f);
                    char ovl[64];
                    if (uPhase == UpdatePhase::Verifying) {
                        std::snprintf(ovl, sizeof(ovl), "Verifying SHA-256...");
                    } else if (tot > 0) {
                        std::snprintf(ovl, sizeof(ovl), "Downloading %.1f / %.1f MB",
                                      got / (1024.0 * 1024.0), tot / (1024.0 * 1024.0));
                    } else {
                        std::snprintf(ovl, sizeof(ovl), "Downloading %.1f MB...", got / (1024.0 * 1024.0));
                    }
                    float barW = S(245.0f);
                    ImGui::SameLine();
                    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + S(10.0f), contentRightX - barW));
                    ImGui::ProgressBar(frac, ImVec2(barW, S(26.0f)), ovl);
                }
            }

            ImGui::TextColored(launcher::ink, desk.open ?
                "FIELD LIBRARY     /     Esc returns to the launcher." :
                "COMMAND POST     /     Select a program and press Enter to launch.");
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // Show Quickstart Keyboard Layout Full Viewer OR Main Launcher Body
            if (desk.open) {
                desk.draw(contentW, s, art[1], cfg.enableMods, cfg.campaignMode == 2);
            } else if (showKeysModal) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.55f, 1.0f), "QUICKSTART KEYBOARD & GUNNERY LAYOUT");

                ImGui::SameLine(0.0f, S(18.0f));
                if (ImGui::Button("Fit",  ImVec2(S(52.0f), S(28.0f)))) keysZoom = 0.0f;
                ImGui::SameLine(0.0f, S(6.0f));
                if (ImGui::Button("100%", ImVec2(S(58.0f), S(28.0f)))) keysZoom = 1.0f;
                ImGui::SameLine(0.0f, S(6.0f));
                if (ImGui::Button("125%", ImVec2(S(58.0f), S(28.0f)))) keysZoom = 1.25f;
                ImGui::SameLine(0.0f, S(6.0f));
                if (ImGui::Button("150%", ImVec2(S(58.0f), S(28.0f)))) keysZoom = 1.5f;

                float btnPngW  = S(175.0f);
                float btnBackW = S(155.0f);
                float rightBtnsW = hasKeysPng ? (btnPngW + btnBackW + S(10.0f)) : btnBackW;
                float targetX = std::max(ImGui::GetCursorPosX() + S(12.0f), contentRightX - rightBtnsW);
                ImGui::SameLine();
                ImGui::SetCursorPosX(targetX);
                if (hasKeysPng && ImGui::Button("Open PNG Externally", ImVec2(btnPngW, S(28.0f)))) {
                    ShellExecuteA(nullptr, "open", keysPngPath.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
                }
                if (hasKeysPng) ImGui::SameLine(0.0f, S(10.0f));
                if (ImGui::Button("Back to Launcher (Esc)", ImVec2(btnBackW, S(28.0f)))) {
                    showKeysModal = false;
                }
                ImGui::Spacing();

                ImVec2 viewAvail = ImGui::GetContentRegionAvail();
                float viewerW = std::max(S(320.0f), viewAvail.x);
                float viewerH = std::max(S(220.0f), viewAvail.y);
                if (keysTex && keysW > 0 && keysH > 0) {
                    ImGuiWindowFlags childFlags = (keysZoom > 0.0f) ? ImGuiWindowFlags_HorizontalScrollbar : 0;
                    ImGui::BeginChild("##KeysImageScroll", ImVec2(viewerW, viewerH), ImGuiChildFlags_None, childFlags);
                    ImVec2 inner = ImGui::GetContentRegionAvail();
                    float aspect = static_cast<float>(keysW) / static_cast<float>(keysH);
                    float drawW, drawH;
                    if (keysZoom <= 0.0f) {
                        drawW = inner.x;
                        drawH = drawW / aspect;
                        if (drawH > inner.y) {
                            drawH = inner.y;
                            drawW = drawH * aspect;
                        }
                    } else {
                        drawW = static_cast<float>(keysW) * keysZoom;
                        drawH = static_cast<float>(keysH) * keysZoom;
                    }
                    float padX = std::max(0.0f, (inner.x - drawW) * 0.5f);
                    float padY = std::max(0.0f, (inner.y - drawH) * 0.5f);
                    if (padX > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + padX);
                    if (padY > 0.0f) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + padY);
                    ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(keysTex)), ImVec2(drawW, drawH));
                    ImGui::EndChild();
                } else {
                    ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.30f, 1.0f),
                        "docs\\M1TP2_Quickstart_Keys.png not found. Essential Keys:");
                    ImGui::Spacing();
                    ImGui::Text("VIEWS:   F1=TC Pit | F2=Gnr Pit | F3=IVIS Map | F4=GPS Sight | F5=Aux | F6=VisBlk | F7=TC Hatch | F8=Chase");
                    ImGui::Text("TANKS:   Shift+F1..F4 = Jump to Tank #1..#4 | F9/F10 = Prev/Next Vehicle");
                    ImGui::Text("GUNNERY: 1=Sabot 2=HEAT 3=MPAT 4=STAFF 5=Coax | Space=Lase | Enter/LMB=Fire | T=Thermal | Z=10x X=3x");
                    ImGui::Text("DRIVE:   Arrow Keys=Drive | A=Auto-Drive | S=Stop | C/V/B=1/3, 2/3, Max Speed | Shift+G=Hull to Gun");
                    ImGui::Text("EXTRAS:  F12=Settings | F11=Smooth 2D screens | Alt+Enter=Fullscreen");
                }
            } else {
                // 2 Side-by-Side Launch Cards (matching Falcon 3.0 Trilogy Launcher)
                struct CardDef {
                    const char *badge, *title, *desc;
                    bool ready;
                };
                CardDef cards[] = {
                    {"01    /    SIMULATION","M1 TANK PLATOON II","Single battles, training and campaigns",hasGame},
                    {"02    /    LIBRARY","WAR COLLEGE","Original interactive multimedia archive",hasWarCollege}
                };

                const float cardGap = S(16.0f);
                const bool  warOn   = cfg.campaignMode == 2 && desk.war.ready;
                const float cardH   = S(216.0f);

                for (int i = 0; i < 2; ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, cardGap);
                    const auto& cd = cards[i];
                    const float cardW = (contentW - cardGap) * (i ? 0.34f : 0.66f);
                    bool isSel = (selCard == i);

                    ImVec4 bg=ImGui::GetStyleColorVec4(ImGuiCol_ChildBg);
                    ImVec4 border=isSel ? launcher::sand : ImGui::GetStyleColorVec4(ImGuiCol_Border);
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
                    ImGui::PushStyleColor(ImGuiCol_Border,  border);
                    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, isSel ? S(2.5f) : S(1.0f));

                    char cid[32];
                    std::snprintf(cid, sizeof(cid), "##LaunchCard_%d", i);
                    ImGui::BeginChild(cid, ImVec2(cardW, cardH), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                    launcher::Banner(art[i],{cardW,cardH});
                    ImGui::SetCursorPos({S(17),S(15)});
                    ImGui::TextColored(launcher::sand,"%s",cd.badge);
                    ImGui::SetCursorPos({S(17),S(87)});
                    ImGui::SetWindowFontScale(1.55f);
                    ImGui::TextUnformatted(cd.title);
                    ImGui::SetWindowFontScale(1);
                    ImGui::SetCursorPos({S(17),S(121)});
                    if (i == 0 && warOn) {
                        ImGui::TextUnformatted(desk.war.headline().c_str());
                        ImGui::SetCursorPos({S(17),S(144)});
                        ImGui::TextColored(launcher::ink, "%s", desk.war.when().c_str());
                        const ImVec2 p = ImGui::GetWindowPos();
                        desk.war.map(ImGui::GetWindowDrawList(), {p.x + cardW * .56f, p.y + S(20)},
                                     {p.x + cardW - S(26), p.y + cardH - S(20)}, s, false);
                    } else ImGui::TextUnformatted(cd.desc);
                    ImGui::SetCursorPos({S(17),S(177)});
                    ImGui::TextColored(isSel ? launcher::sand : launcher::ink,
                        !cd.ready ? "UNAVAILABLE" : isSel ? "SELECTED     /     ENTER TO LAUNCH" : "READY");
                    ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));
                    char bid[32];
                    std::snprintf(bid, sizeof(bid), "##CardHit_%d", i);
                    if (ImGui::InvisibleButton(bid, ImVec2(cardW-1, cardH-1))) selCard = i;
                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && cd.ready) {
                        selCard = i;
                        launchChoice = i;
                        running = false;
                    }

                    ImGui::EndChild();
                    ImGui::PopStyleVar();
                    ImGui::PopStyleColor(2);
                }

                ImGui::Spacing();

                // Manuals & Quickstart Reference Panel
                ImGui::BeginChild("##DocsPanel", ImVec2(contentW, S(74.0f)), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::SetCursorPos(ImVec2(S(14.0f), S(7.0f)));
                ImGui::TextColored(launcher::sand, "FIELD LIBRARY");

                ImGui::SetCursorPos(ImVec2(S(14.0f), S(32.0f)));
                const float btnH = S(30.0f);
                const float docInnerW = contentW - S(28.0f) - S(60.0f);
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.14f, 0.36f, 0.28f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.50f, 0.38f, 1.0f));
                if (ImGui::Button("Tactical Reference", {docInnerW*.18f,btnH})) {
                    desk.open=true; desk.tab=0;
                }
                ImGui::SameLine(0,S(10));
                if (ImGui::Button("Campaign Report", {docInnerW*.17f,btnH})) {
                    desk.open=true; desk.tab=1;
                }
                ImGui::SameLine(0,S(10));
                if (ImGui::Button("Quick Keys", ImVec2(docInnerW * 0.13f, btnH))) {
                    showKeysModal = true;
                }
                ImGui::PopStyleColor(2);

                ImGui::SameLine(0.0f, S(10.0f));
                if (!hasManualPdf) ImGui::BeginDisabled();
                if (ImGui::Button("Manual (PDF)", ImVec2(docInnerW * 0.14f, btnH))) {
                    std::string p = dir + "\\M1_Tank_Platoon_II_Manual.pdf";
                    ShellExecuteA(nullptr, "open", p.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
                    statusNote = "Opened M1_Tank_Platoon_II_Manual.pdf";
                }
                if (!hasManualPdf) ImGui::EndDisabled();

                ImGui::SameLine(0.0f, S(10.0f));
                if (!hasPatchTxt) ImGui::BeginDisabled();
                if (ImGui::Button("Patch Notes", ImVec2(docInnerW * 0.14f, btnH))) {
                    std::string p = dir + "\\M1TP2Readme.txt";
                    ShellExecuteA(nullptr, "open", p.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
                    statusNote = "Opened M1TP2Readme.txt";
                }
                if (!hasPatchTxt) ImGui::EndDisabled();

                ImGui::SameLine(0.0f, S(10.0f));
                if (!hasReadmeTxt) ImGui::BeginDisabled();
                if (ImGui::Button("ReadMe", ImVec2(docInnerW * 0.12f, btnH))) {
                    std::string p = dir + "\\ReadMe.txt";
                    ShellExecuteA(nullptr, "open", p.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
                    statusNote = "Opened ReadMe.txt";
                }
                if (!hasReadmeTxt) ImGui::EndDisabled();

                ImGui::SameLine(0.0f, S(10.0f));
                char modsLbl[32];
                if (!cfg.enableMods) std::snprintf(modsLbl, sizeof modsLbl, "Mods (Off)");
                else std::snprintf(modsLbl, sizeof modsLbl, "Mods (%d)", desk.activeModCount());
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.14f, 0.32f, 0.24f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.44f, 0.34f, 1.0f));
                if (ImGui::Button(modsLbl, ImVec2(docInnerW * 0.12f, btnH))) {
                    desk.refreshMods();
                    desk.open = true;
                    desk.tab = 2;
                }
                ImGui::PopStyleColor(2);
                ImGui::EndChild();

                ImGui::Spacing();

                // Comprehensive Pre-Launch Settings Panel (synced 2-way with m1tp2_recomp.ini & game.cfg)
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(S(10),S(4)));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(S(12),S(10)));
                ImGui::BeginChild("##QuickSettingsPanel", ImVec2(contentW, S(374.0f)), ImGuiChildFlags_Borders);
                ImGui::PopStyleVar();

                auto heading = [](const char* text) { ImGui::TextColored(launcher::sand, "%s", text); };
                auto tip = [](const char* text) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text); };
                if (ImGui::BeginTabBar("##LauncherSettingsTabs")) {
                    if (ImGui::BeginTabItem("  Settings  ")) {
                        ImGui::Spacing();
                        const float w = contentW * 0.165f;
                        const float baseY = ImGui::GetCursorPosY();
                        auto percent = [&](const char* label, float& v) {
                            int pct = static_cast<int>(std::lround(v * 100.0f));
                            ImGui::SetNextItemWidth(w);
                            const bool moved = ImGui::SliderInt(label, &pct, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
                            if (moved) v = pct / 100.0f;
                            return moved;
                        };

                        ImGui::SetCursorPos(ImVec2(S(14.0f), baseY));
                        ImGui::BeginGroup();
                        heading("DISPLAY");
                        ImGui::Checkbox("Full screen", &cfg.fullscreen);
                        {
                            struct Size { int w, h; const char* name; };
                            static constexpr Size sizes[] = {{0, 0, "Automatic"}, {1280, 720, "1280 x 720"}, {1600, 900, "1600 x 900"},
                                                             {1920, 1080, "1920 x 1080"}, {2560, 1440, "2560 x 1440"}};
                            char custom[32];
                            std::snprintf(custom, sizeof custom, "%d x %d", cfg.windowWidth, cfg.windowHeight);
                            const char* now = custom;
                            for (const auto& z : sizes) if (z.w == cfg.windowWidth && z.h == cfg.windowHeight) now = z.name;
                            ImGui::BeginDisabled(cfg.fullscreen);
                            ImGui::SetNextItemWidth(w);
                            if (ImGui::BeginCombo("Window size", now)) {
                                for (const auto& z : sizes)
                                    if (ImGui::Selectable(z.name, now == z.name)) { cfg.windowWidth = z.w; cfg.windowHeight = z.h; }
                                ImGui::EndCombo();
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::SetNextItemWidth(w);
                        ImGui::SliderFloat("Brightness", &cfg.gamma, 0.70f, 1.60f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
                        int aa = cfg.msaaSamples >= 8 ? 3 : cfg.msaaSamples >= 4 ? 2 : cfg.msaaSamples >= 2 ? 1 : 0;
                        ImGui::SetNextItemWidth(w);
                        if (ImGui::Combo("Anti-aliasing", &aa, "Off\0" "2x\0" "4x\0" "8x\0")) cfg.msaaSamples = aa ? 1 << aa : 0;
                        ImGui::Checkbox("VSync", &cfg.vsync);
                        ImGui::Checkbox("Light graphics for slow PCs", &cfg.lightGraphics);
                        tip("Turns off sun shadows and contact shading.");
                        ImGui::Checkbox("Smooth menus and maps (F11)", &cfg.linearFilter2D);
                        tip("Softens the 1998 menu and map artwork. Off keeps the pixels sharp.");
                        ImGui::Checkbox("Show frame rate", &cfg.showStatsHud);
                        ImGui::EndGroup();

                        ImGui::SetCursorPos(ImVec2(contentW * 0.345f, baseY));
                        ImGui::BeginGroup();
                        heading("SOUND");
                        ImGui::Checkbox("Mute all", &cfg.audioMute);
                        ImGui::BeginDisabled(cfg.audioMute);
                        percent("Master", cfg.audioMasterVol);
                        // Zero also turns the stock menu music off in game.cfg.
                        float music = stockCfg.loaded && !stockCfg.music ? 0.0f : cfg.audioMusicVol;
                        if (percent("Music", music)) {
                            cfg.audioMusicVol = music;
                            if (stockCfg.loaded) { stockCfg.music = music > 0.0f; stockCfg.dirty = true; }
                        }
                        percent("Guns and effects", cfg.audioSfxVol);
                        percent("Engines", cfg.audioEngineVol);
                        percent("Crew and radio", cfg.audioVoiceVol);
                        ImGui::EndDisabled();
                        ImGui::Checkbox("Commander's gunnery calls", &cfg.commanderVoice);
                        tip("Your commander calls targets and turret corrections, and where your misses land.");
                        ImGui::Checkbox("Commander fires the .50 cal", &cfg.commanderGun);
                        tip("While you are in the gunner's sight (F4, F5), he engages infantry and light vehicles within 1,100 m.\nIn the hatch view (F7) the gun is yours. He leaves you the last 100 rounds.\nInfantry shoots at him while he is up. J switches between automatic, up and down.");
                        ImGui::Checkbox("Radio subtitles", &cfg.radioSubtitles);
                        tip("Shows the last five radio calls in the top left corner.");
                        ImGui::EndGroup();

                        ImGui::SetCursorPos(ImVec2(contentW * 0.690f, baseY));
                        ImGui::BeginGroup();
                        heading("CAMPAIGN");
                        ImGui::SetNextItemWidth(w);
                        int mode = cfg.campaignMode ? 0 : 1;
                        if (ImGui::Combo("Mode", &mode, "Dynamic\0Original 1998\0")) cfg.campaignMode = mode ? 0 : 2;
                        tip("Original 1998: the stock campaign.\n"
                            "Dynamic: a sector map with battalions, supply and intel that carry over between battles.");
                        ImGui::Spacing();
                        heading("CONTROLS");
                        ImGui::SetNextItemWidth(w);
                        ImGui::Combo("Gunner mouse", &cfg.gunnerMouseMode, "Smooth stick\0Direct\0");
                        tip("Smooth stick: the turret turns faster the further you push.\nDirect: the sight follows the mouse, up to the real turret speed.");
                        ImGui::SetNextItemWidth(w);
                        ImGui::SliderFloat("Sensitivity", &cfg.gunnerMouseSens, 0.25f, 3.00f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
                        ImGui::Checkbox("(Multi-monitor) Lock mouse to the game while aiming", &cfg.lockMouse);
                        tip("Click into the gunner's sight to take the turret. The mouse then stays in the game window.\nRight-click lets go of both. So do Alt+Tab, F12, pausing and leaving the sight.\nDirect mouse is always locked while aiming.");
                        ImGui::Spacing();
                        heading("START-UP");
                        ImGui::Checkbox("Skip the intro videos", &cfg.skipIntro);
                        ImGui::Checkbox("Open this launcher first", &cfg.showLauncherOnStartup);
                        ImGui::EndGroup();

                        ImGui::EndTabItem();
                    }

                    if (ImGui::BeginTabItem("  Joystick  ")) {
                        ImGui::Spacing();
                        SDL_UpdateJoysticks();
                        if (activeJoy && !SDL_JoystickConnected(activeJoy)) {
                            RefreshJoyList();
                        }

                        const float baseY = ImGui::GetCursorPosY();

                        // Helper to read normalized axis [-1, +1] with deadzone & invert
                        auto readNormAxis = [&](int axisIdx, bool inv, bool applyDz) -> float {
                            if (!activeJoy || axisIdx < 0 || axisIdx >= SDL_GetNumJoystickAxes(activeJoy)) return 0.0f;
                            int16_t raw = SDL_GetJoystickAxis(activeJoy, axisIdx);
                            float v = (raw >= 0) ? (raw / 32767.0f) : (raw / 32768.0f);
                            if (inv) v = -v;
                            if (applyDz) {
                                float dz = std::clamp(cfg.joyDeadzone, 0.0f, 0.40f);
                                float a = std::fabs(v);
                                if (a <= dz) return 0.0f;
                                if (dz > 0.001f) v = (v >= 0.0f ? 1.0f : -1.0f) * ((a - dz) / (1.0f - dz));
                            }
                            return std::clamp(v, -1.0f, 1.0f);
                        };

                        // Capture next physical button press if user clicked "Bind..."
                        if (bindingBtnSlot >= 0 && activeJoy) {
                            int nb = std::min(SDL_GetNumJoystickButtons(activeJoy), 32);
                            for (int b = 0; b < nb; ++b) {
                                bool down = SDL_GetJoystickButton(activeJoy, b);
                                if (down && !prevBtnState[b]) {
                                    int* targets[4] = { &cfg.joyBtn1, &cfg.joyBtn2, &cfg.joyBtn3, &cfg.joyBtn4 };
                                    *targets[bindingBtnSlot] = b;
                                    statusNote = "Bound M1TP2 Button " + std::to_string(bindingBtnSlot + 1) +
                                                 " -> Stick Btn " + std::to_string(b + 1);
                                    bindingBtnSlot = -1;
                                    break;
                                }
                            }
                        }
                        if (activeJoy) {
                            int nb = std::min(SDL_GetNumJoystickButtons(activeJoy), 32);
                            for (int b = 0; b < nb; ++b) prevBtnState[b] = SDL_GetJoystickButton(activeJoy, b);
                        }

                        // Column 1: Device Picker & Live 2D Visual Crosshair Tester
                        ImGui::SetCursorPos(ImVec2(S(14.0f), baseY));
                        ImGui::BeginGroup();
                        bool joyEn = !cfg.disableJoystick;
                        if (ImGui::Checkbox("Use a joystick or gamepad", &joyEn)) {
                            cfg.disableJoystick = !joyEn;
                        }
                        ImGui::SameLine(0.0f, S(8.0f));
                        if (ImGui::Button("Refresh", ImVec2(S(72.0f), 0.0f))) {
                            RefreshJoyList();
                            statusNote = joyDevices.empty() ? "No joysticks detected" : ("Detected " + std::to_string(joyDevices.size()) + " device(s)");
                        }

                        // Device dropdown
                        std::string preview = (cfg.joyDeviceName.empty() || _stricmp(cfg.joyDeviceName.c_str(), "Auto") == 0)
                            ? (joyDevices.empty() ? "No joystick found" : ("Auto (" + joyDevices[0].name + ")"))
                            : cfg.joyDeviceName;
                        ImGui::SetNextItemWidth(contentW * 0.31f);
                        if (ImGui::BeginCombo("##JoyDevCombo", preview.c_str())) {
                            bool isAuto = (cfg.joyDeviceName.empty() || _stricmp(cfg.joyDeviceName.c_str(), "Auto") == 0);
                            if (ImGui::Selectable("Auto (First Detected)", isAuto)) {
                                cfg.joyDeviceName = "Auto";
                                RefreshJoyList();
                            }
                            for (const auto& d : joyDevices) {
                                bool sel = (!isAuto && _stricmp(cfg.joyDeviceName.c_str(), d.name.c_str()) == 0);
                                if (ImGui::Selectable(d.name.c_str(), sel)) {
                                    cfg.joyDeviceName = d.name;
                                    RefreshJoyList();
                                }
                            }
                            ImGui::EndCombo();
                        }

                        ImGui::Spacing();
                        // Live 2D X/Y Stick Crosshair Box + Deadzone Ring
                        const float boxSz = S(150.0f);
                        ImVec2 p0 = ImGui::GetCursorScreenPos();
                        ImVec2 p1 = ImVec2(p0.x + boxSz, p0.y + boxSz);
                        ImVec2 ctr = ImVec2(p0.x + boxSz * 0.5f, p0.y + boxSz * 0.5f);
                        float half = boxSz * 0.46f;
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        dl->AddRectFilled(p0, p1, IM_COL32(14, 22, 30, 255), S(4.0f));
                        dl->AddRect(p0, p1, IM_COL32(60, 120, 95, 220), S(4.0f), 0, S(1.5f));
                        dl->AddLine(ImVec2(ctr.x, p0.y + S(4.0f)), ImVec2(ctr.x, p1.y - S(4.0f)), IM_COL32(45, 75, 65, 180));
                        dl->AddLine(ImVec2(p0.x + S(4.0f), ctr.y), ImVec2(p1.x - S(4.0f), ctr.y), IM_COL32(45, 75, 65, 180));
                        if (cfg.joyDeadzone > 0.005f) {
                            float dzR = half * std::clamp(cfg.joyDeadzone, 0.0f, 0.40f);
                            dl->AddCircleFilled(ctr, dzR, IM_COL32(220, 160, 40, 38), 24);
                            dl->AddCircle(ctr, dzR, IM_COL32(230, 175, 55, 150), 24, S(1.2f));
                        }
                        float rawX = readNormAxis(cfg.joyAxisX, cfg.joyInvertX, false);
                        float rawY = readNormAxis(cfg.joyAxisY, cfg.joyInvertY, false);
                        float outX = readNormAxis(cfg.joyAxisX, cfg.joyInvertX, true);
                        float outY = readNormAxis(cfg.joyAxisY, cfg.joyInvertY, true);
                        // Dim raw dot + bright green deadzone-filtered output dot
                        dl->AddCircleFilled(ImVec2(ctr.x + rawX * half, ctr.y + rawY * half), S(3.5f), IM_COL32(150, 170, 190, 160));
                        dl->AddCircleFilled(ImVec2(ctr.x + outX * half, ctr.y + outY * half), S(5.5f),
                                            activeJoy ? IM_COL32(75, 245, 130, 255) : IM_COL32(100, 110, 120, 180));
                        ImGui::Dummy(ImVec2(boxSz, boxSz));

                        // Live Z / R / POV readout next to crosshair
                        ImGui::SameLine(0.0f, S(12.0f));
                        ImGui::BeginGroup();
                        int nAxes = activeJoy ? SDL_GetNumJoystickAxes(activeJoy) : 0;
                        int nBtns = activeJoy ? SDL_GetNumJoystickButtons(activeJoy) : 0;
                        int nHats = activeJoy ? SDL_GetNumJoystickHats(activeJoy) : 0;
                        ImGui::TextColored(activeJoy ? ImVec4(0.35f, 0.95f, 0.55f, 1.0f) : ImVec4(0.95f, 0.55f, 0.40f, 1.0f),
                                           activeJoy ? "CONNECTED" : "NO DEVICE");
                        ImGui::TextDisabled("%d axes | %d btns | %d hat", nAxes, nBtns, nHats);
                        ImGui::Spacing();
                        float barW = S(115.0f);
                        int showAxes = std::min(nAxes, 4);
                        for (int a = 0; a < showAxes; ++a) {
                            float av = readNormAxis(a, false, false);
                            char albl[24];
                            std::snprintf(albl, sizeof(albl), "A%d: %+.2f", a, av);
                            ImGui::ProgressBar(av * 0.5f + 0.5f, ImVec2(barW, S(17.0f)), albl);
                        }
                        if (nHats > 0) {
                            uint8_t h = SDL_GetJoystickHat(activeJoy, 0);
                            const char* hStr = (h == SDL_HAT_UP) ? "N" : (h == SDL_HAT_RIGHT) ? "E" :
                                               (h == SDL_HAT_DOWN) ? "S" : (h == SDL_HAT_LEFT) ? "W" :
                                               (h == SDL_HAT_RIGHTUP) ? "NE" : (h == SDL_HAT_RIGHTDOWN) ? "SE" :
                                               (h == SDL_HAT_LEFTDOWN) ? "SW" : (h == SDL_HAT_LEFTUP) ? "NW" : "CTR";
                            ImGui::Text("POV Hat: %s", hStr);
                        }
                        ImGui::EndGroup();

                        // Live Button Grid (first 16 buttons)
                        ImGui::Spacing();
                        ImGui::TextDisabled("Live Buttons:");
                        int showBtns = std::clamp(nBtns, 8, 16);
                        for (int b = 0; b < showBtns; ++b) {
                            if (b > 0 && b != 8) ImGui::SameLine(0.0f, S(4.0f));
                            bool down = (activeJoy && b < nBtns && SDL_GetJoystickButton(activeJoy, b));
                            ImGui::PushStyleColor(ImGuiCol_Button, down ? ImVec4(0.20f, 0.78f, 0.36f, 1.0f) : ImVec4(0.11f, 0.16f, 0.22f, 1.0f));
                            char btxt[12];
                            std::snprintf(btxt, sizeof(btxt), "%d", b + 1);
                            ImGui::Button(btxt, ImVec2(S(26.0f), S(20.0f)));
                            ImGui::PopStyleColor();
                        }
                        ImGui::EndGroup();

                        // Column 2: Axis Mapping & Deadzone
                        ImGui::SetCursorPos(ImVec2(contentW * 0.355f, baseY));
                        ImGui::BeginGroup();
                        ImGui::TextColored(ImVec4(0.88f, 0.82f, 0.45f, 1.0f), "AXES");
                        const char* axisOpts[] = { "None", "Axis 0", "Axis 1", "Axis 2", "Axis 3", "Axis 4", "Axis 5", "Axis 6", "Axis 7" };
                        auto axisRow = [&](const char* label, const char* invId, int& axisVal, bool& invVal) {
                            int idx = std::clamp(axisVal + 1, 0, 8);
                            ImGui::SetNextItemWidth(contentW * 0.135f);
                            if (ImGui::Combo(label, &idx, axisOpts, 9)) axisVal = idx - 1;
                            ImGui::SameLine(0.0f, S(8.0f));
                            ImGui::Checkbox(invId, &invVal);
                        };
                        axisRow("X (Yaw/Turn)",   "Inv##X", cfg.joyAxisX, cfg.joyInvertX);
                        axisRow("Y (Pitch/Move)", "Inv##Y", cfg.joyAxisY, cfg.joyInvertY);
                        axisRow("Z (Throttle)",   "Inv##Z", cfg.joyAxisZ, cfg.joyInvertZ);
                        axisRow("R (Rudder)",     "Inv##R", cfg.joyAxisR, cfg.joyInvertR);

                        ImGui::Spacing();
                        int dzPct = std::clamp(static_cast<int>(std::lround(cfg.joyDeadzone * 100.0f)), 0, 35);
                        ImGui::SetNextItemWidth(contentW * 0.195f);
                        if (ImGui::SliderInt("Deadzone", &dzPct, 0, 35, "%d%%")) {
                            cfg.joyDeadzone = static_cast<float>(dzPct) / 100.0f;
                        }
                        ImGui::Spacing();
                        if (ImGui::Button("Reset axes and buttons", ImVec2(contentW * 0.275f, S(28.0f)))) {
                            cfg.joyAxisX = 0; cfg.joyAxisY = 1; cfg.joyAxisZ = 2; cfg.joyAxisR = 3;
                            cfg.joyInvertX = cfg.joyInvertY = cfg.joyInvertZ = cfg.joyInvertR = false;
                            cfg.joyDeadzone = 0.08f;
                            cfg.joyBtn1 = 0; cfg.joyBtn2 = 1; cfg.joyBtn3 = 2; cfg.joyBtn4 = 3;
                            bindingBtnSlot = -1;
                            statusNote = "Joystick axes and buttons reset";
                        }
                        ImGui::Spacing();
                        ImGui::TextWrapped("Any USB stick, HOTAS, pedals or gamepad works.");
                        ImGui::EndGroup();

                        // Column 3: 1-Click Button Binder
                        ImGui::SetCursorPos(ImVec2(contentW * 0.685f, baseY));
                        ImGui::BeginGroup();
                        ImGui::TextColored(launcher::sand, "BUTTONS");
                        const char* btnNames[4] = { "Btn 1 (Fire Gun)", "Btn 2 (Lase/Coax)", "Btn 3 (Aux 1)", "Btn 4 (Aux 2)" };
                        int* btnPtrs[4] = { &cfg.joyBtn1, &cfg.joyBtn2, &cfg.joyBtn3, &cfg.joyBtn4 };
                        for (int i = 0; i < 4; ++i) {
                            ImGui::AlignTextToFramePadding();
                            ImGui::Text("%-17s", btnNames[i]);
                            ImGui::SameLine();
                            bool waiting = (bindingBtnSlot == i);
                            char bLbl[48];
                            if (waiting) {
                                std::snprintf(bLbl, sizeof(bLbl), "Press stick...##b%d", i);
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.45f, 0.12f, 1.0f));
                            } else if (*btnPtrs[i] >= 0) {
                                std::snprintf(bLbl, sizeof(bLbl), "Stick #%d##b%d", *btnPtrs[i] + 1, i);
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.30f, 0.42f, 1.0f));
                            } else {
                                std::snprintf(bLbl, sizeof(bLbl), "Unbound##b%d", i);
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.18f, 0.22f, 1.0f));
                            }
                            if (ImGui::Button(bLbl, ImVec2(S(102.0f), S(26.0f)))) {
                                bindingBtnSlot = waiting ? -1 : i;
                            }
                            ImGui::PopStyleColor();
                            ImGui::SameLine(0.0f, S(5.0f));
                            char cLbl[16];
                            std::snprintf(cLbl, sizeof(cLbl), "X##clr%d", i);
                            if (ImGui::Button(cLbl, ImVec2(S(26.0f), S(26.0f)))) {
                                *btnPtrs[i] = -1;
                                if (bindingBtnSlot == i) bindingBtnSlot = -1;
                            }
                        }
                        ImGui::Spacing();
                        ImGui::TextDisabled("Click one, then press the stick button. Esc cancels.");
                        ImGui::EndGroup();

                        ImGui::EndTabItem();
                    }

                    if (ImGui::BeginTabItem("  LAN co-op  ")) {
                        // A lobby, or a battle in which the AI drives a tank that a player can take over.
                        auto canEnter = [](const auto& pr) { return !pr.locked || m1::netproto::CanJoinBattle(pr.advert); };
                        // Auto-retry probe when guest clicked Join on an IN BATTLE host.
                        if (lanWaitingForLobby && !lanState->scanning.load()) {
                            bool launched = false;
                            {
                                std::lock_guard<std::mutex> lk(lanState->mtx);
                                for (const auto& pr : lanState->results) {
                                    if (std::string(pr.hostIp) == lanWaitTarget && pr.port == lanWaitPort && canEnter(pr) && pr.sameBuild) {
                                        joinTargetAddr = std::string(pr.hostIp) + ":" + std::to_string(pr.port);
                                        selLanTank = lanWaitTank;
                                                        lanWaitingForLobby = false;
                                        launchChoice = 5;
                                        running = false;
                                        launched = true;
                                        break;
                                    }
                                }
                            }
                            if (!launched && static_cast<int32_t>(GetTickCount() - lanWaitNextProbe) >= 0) {
                                lanWaitNextProbe = GetTickCount() + 2000;
                                StartLanProbe(lanWaitTarget + ":" + std::to_string(lanWaitPort), cfg.netPort, false);
                            }
                        }

                        ImGui::Spacing();
                        const float baseY = ImGui::GetCursorPosY();
                        const float hostColW = contentW * 0.30f;

                        // Left column: Host settings
                        ImGui::SetCursorPos(ImVec2(S(14.0f), baseY));
                        ImGui::BeginGroup();
                        ImGui::TextColored(launcher::sand, "HOST");
                        ImGui::SetNextItemWidth(hostColW * 0.85f);
                        if (ImGui::InputTextWithHint("Name", "Your callsign",
                                                     cfg.netPlayerName, sizeof(cfg.netPlayerName)))
                            stockCfg.setName(cfg.netPlayerName);
                        ImGui::Checkbox("Name tags above players", &cfg.lanPlayerTags);
                        ImGui::SetNextItemWidth(hostColW * 0.55f);
                        if (ImGui::InputInt("Port", &cfg.netPort))
                            cfg.netPort = std::clamp(cfg.netPort, 1024, 65535);
                        ImGui::Spacing();
                        const bool dynamicMode = cfg.campaignMode == 2;
                        ImGui::BeginDisabled(!hasGame || !dynamicMode);
                        ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.14f, 0.52f, 0.30f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.64f, 0.38f, 1.0f));
                        if (ImGui::Button("HOST CO-OP CAMPAIGN", ImVec2(hostColW * 0.90f, S(34.0f)))) {
                            launchChoice = 4;
                            running = false;
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::EndDisabled();
                        ImGui::Spacing();
                        ImGui::PushTextWrapPos(S(14.0f) + hostColW * 0.92f);
                        if (!dynamicMode) ImGui::TextDisabled("Co-op plays the Dynamic campaign. Set Mode to Dynamic first.");
                        else ImGui::TextDisabled("Opens the campaign lobby. "
                                                 "Allow port %d (TCP and UDP) in Windows Firewall.", cfg.netPort);
                        ImGui::PopTextWrapPos();
                        ImGui::EndGroup();

                        // Right column: Guest browser / Connect to IP
                        ImGui::SetCursorPos(ImVec2(S(24.0f) + hostColW, baseY));
                        ImGui::BeginGroup();
                        ImGui::TextColored(launcher::sand, "JOIN");
                        const float rightW = contentW - hostColW - S(42.0f);
                        ImGui::SetNextItemWidth(rightW - S(202.0f));
                        ImGui::InputTextWithHint("##connectip", "Host address, e.g. 192.168.1.50",
                                                 cfg.netJoinAddress, sizeof(cfg.netJoinAddress));
                        ImGui::SameLine(0.0f, S(6.0f));
                        const bool busy = lanState->scanning.load();
                        ImGui::BeginDisabled(busy);
                        if (ImGui::Button("Check host", ImVec2(S(92.0f), 0.0f)))
                            StartLanProbe(cfg.netJoinAddress, cfg.netPort, false);
                        ImGui::SameLine(0.0f, S(6.0f));
                        if (ImGui::Button("Find games", ImVec2(S(92.0f), 0.0f)))
                            StartLanProbe(cfg.netJoinAddress, cfg.netPort, true);
                        ImGui::EndDisabled();

                        if (lanWaitingForLobby) {
                            ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.30f, 1.0f),
                                "Host %s:%u is in battle - waiting for debrief to auto-join Tank %d...",
                                lanWaitTarget.c_str(), unsigned(lanWaitPort), selLanTank > 0 ? selLanTank : 2);
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Cancel")) lanWaitingForLobby = false;
                        } else {
                            std::lock_guard<std::mutex> lk(lanState->mtx);
                            ImGui::TextDisabled("%s", lanState->status.c_str());
                        }

                        std::vector<m1::netproto::ProbeResult> snap;
                        {
                            std::lock_guard<std::mutex> lk(lanState->mtx);
                            snap = lanState->results;
                        }
                        if (selLanIdx >= static_cast<int>(snap.size())) selLanIdx = snap.empty() ? -1 : 0;

                        ImGui::BeginChild("##LanSessions", ImVec2(rightW, S(140.0f)), ImGuiChildFlags_Borders);
                        if (snap.empty()) {
                            ImGui::TextDisabled("No games found yet.");
                        } else {
                            for (int i = 0; i < static_cast<int>(snap.size()); ++i) {
                                const auto& pr = snap[i];
                                char row[160];
                                std::snprintf(row, sizeof(row), "%s  (%u/%u)  |  %s:%u  |  %dms  |  %s##lan%d",
                                              pr.name, unsigned(pr.players), unsigned(pr.maxPlayers),
                                              pr.hostIp, unsigned(pr.port), pr.pingMs,
                                              !pr.sameBuild ? "[DIFFERENT VERSION]" : !pr.locked ? "[LOBBY]" : canEnter(pr) ? "[IN BATTLE, TANK FREE]" : "[IN BATTLE]", i);
                                bool sel = (selLanIdx == i);
                                if (ImGui::Selectable(row, sel, ImGuiSelectableFlags_AllowDoubleClick)) {
                                    selLanIdx = i;
                                    // Pick first selectable healthy tank automatically if none selected.
                                    if (selLanTank < 2 || selLanTank > 4 ||
                                        !m1::netproto::SeatSelectable(pr.advert.seats[selLanTank - 1], pr.advert.allowDamaged != 0)) {
                                        selLanTank = 0;
                                        for (int t = 1; t < 4; ++t) {
                                            if (m1::netproto::SeatSelectable(pr.advert.seats[t], pr.advert.allowDamaged != 0)) {
                                                selLanTank = t + 1;
                                                break;
                                            }
                                        }
                                    }
                                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hasGame && pr.sameBuild) {
                                        if (canEnter(pr)) {
                                            joinTargetAddr = std::string(pr.hostIp) + ":" + std::to_string(pr.port);
                                                                launchChoice = 5;
                                            running = false;
                                        } else {
                                            lanWaitingForLobby = true;
                                            lanWaitTarget = pr.hostIp;
                                            lanWaitPort = pr.port;
                                            lanWaitTank = selLanTank;
                                            lanWaitNextProbe = GetTickCount() + 1500;
                                        }
                                    }
                                }
                            }
                        }
                        ImGui::EndChild();

                        if (selLanIdx >= 0 && selLanIdx < static_cast<int>(snap.size())) {
                            const auto& pr = snap[selLanIdx];
                            const auto& adv = pr.advert;
                            if (adv.campaignMode == m1::netproto::PRACTICE)
                                ImGui::TextColored(launcher::sand, "Practice range");
                            else if (adv.hasCampaign) {
                                ImGui::TextColored(launcher::sand, "%s  ·  Day %u %02u:00  ·  W/L %u/%u",
                                                   m1::netproto::TheaterLabel(adv),
                                                   unsigned(adv.day), unsigned(adv.hour),
                                                   unsigned(adv.wins), unsigned(adv.losses));
                            }
                            if (!pr.sameBuild)
                                ImGui::TextWrapped("This host runs a different version (%s). You have %s. "
                                                   "Install the same version on both PCs to play together.",
                                                   pr.build, M1TP2_BUILD_GIT_SHA);
                            for (int t = 0; pr.sameBuild && t < 4; ++t) {
                                if (t > 0) ImGui::SameLine(0.0f, S(6.0f));
                                const auto& sa = adv.seats[t];
                                const bool isHostSeat = (t == 0);
                                const bool okSeat = !isHostSeat &&
                                    m1::netproto::SeatSelectable(sa, adv.allowDamaged != 0);
                                char lbl[64];
                                if (sa.occupied != m1::netproto::OCC_OPEN && sa.occupant[0])
                                    std::snprintf(lbl, sizeof(lbl), "T%d: %s", t + 1, sa.occupant);
                                else if (sa.status == m1::netproto::SEAT_REPAIR)
                                    std::snprintf(lbl, sizeof(lbl), "T%d: REP %uh", t + 1, unsigned(sa.repairHours));
                                else
                                    std::snprintf(lbl, sizeof(lbl), "T%d: %s %u/4", t + 1,
                                                  m1::netproto::SeatStatusLabel(sa.status), unsigned(sa.crewAlive));
                                bool chosen = (selLanTank == t + 1);
                                if (chosen) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.34f, 1.0f));
                                ImGui::BeginDisabled(!okSeat);
                                if (ImGui::Button(lbl, ImVec2((rightW - S(18.0f)) * 0.25f, S(28.0f))))
                                    selLanTank = t + 1;
                                ImGui::EndDisabled();
                                if (chosen) ImGui::PopStyleColor();
                            }
                            ImGui::Spacing();
                            ImGui::BeginDisabled(!hasGame || !pr.sameBuild);
                            const char* jLbl = !pr.locked ? "JOIN SELECTED SESSION" : canEnter(pr) ? "JOIN THE BATTLE" : "QUEUE FOR NEXT OP (HOST IN BATTLE)";
                            if (ImGui::Button(jLbl, ImVec2(rightW * 0.55f, S(30.0f)))) {
                                if (canEnter(pr)) {
                                    joinTargetAddr = std::string(pr.hostIp) + ":" + std::to_string(pr.port);
                                                launchChoice = 5;
                                    running = false;
                                } else {
                                    lanWaitingForLobby = true;
                                    lanWaitTarget = pr.hostIp;
                                    lanWaitPort = pr.port;
                                    lanWaitTank = selLanTank;
                                    lanWaitNextProbe = GetTickCount() + 1500;
                                }
                            }
                            ImGui::EndDisabled();
                        }
                        ImGui::EndGroup();

                        ImGui::EndTabItem();
                    }

                    if (ImGui::BeginTabItem("  Updates and files  ")) {
                        ImGui::Spacing();
                        const float baseY = ImGui::GetCursorPosY();
                        const ImVec2 button(contentW * 0.255f, S(30.0f));

                        ImGui::SetCursorPos(ImVec2(S(14.0f), baseY));
                        ImGui::BeginGroup();
                        heading("UPDATES");
                        ImGui::Checkbox("Check when the launcher opens", &cfg.checkForUpdates);
                        {
                            auto up = static_cast<UpdatePhase>(updater->phase.load());
                            ImGui::BeginDisabled(up == UpdatePhase::ReadyToInstall || up == UpdatePhase::Checking ||
                                                 up == UpdatePhase::Downloading || up == UpdatePhase::Verifying);
                            if (ImGui::Button("Check now", button)) StartUpdateCheck(updater);
                            ImGui::EndDisabled();
                            std::lock_guard<std::mutex> lk(updater->mtx);
                            if (up == UpdatePhase::Checking)
                                ImGui::TextDisabled("Checking...");
                            else if (up == UpdatePhase::UpToDate)
                                ImGui::TextColored(launcher::okCol, "You have the latest version, v%s.", kLauncherVersion);
                            else if (up == UpdatePhase::Available)
                                ImGui::TextColored(launcher::warnCol, "%s is out. Download it at the top right.", updater->latestTag.c_str());
                            else if (up == UpdatePhase::Error)
                                ImGui::TextColored(launcher::redCol, "Update check failed: %s", updater->errorMsg.c_str());
                        }
                        ImGui::EndGroup();

                        ImGui::SetCursorPos(ImVec2(contentW * 0.345f, baseY));
                        ImGui::BeginGroup();
                        heading("FILES");
                        auto file = [&](const char* label, const std::string& path) {
                            ImGui::BeginDisabled(GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES);
                            if (ImGui::Button(label, button))
                                ShellExecuteA(nullptr, "open", path.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
                            ImGui::EndDisabled();
                        };
                        file("Game log", dir + "\\m1tp2_recomp.log");
                        file("Crash report", dir + "\\m1tp2_crash.log");
                        file("Backups from updates", dir + "\\_m1tp2_updates");
                        ImGui::EndGroup();

                        ImGui::SetCursorPos(ImVec2(contentW * 0.690f, baseY));
                        ImGui::BeginGroup();
                        heading("RESET");
                        if (ImGui::Button("Reset display, sound and controls", button)) {
                            LauncherCfg fresh;
                            fresh.campaignMode = cfg.campaignMode;
                            fresh.campaignStyle = cfg.campaignStyle;
                            fresh.campaignZoom = cfg.campaignZoom;
                            std::copy_n(cfg.ammoLoad, 4, fresh.ammoLoad);
                            fresh.enableMods = cfg.enableMods;
                            fresh.netPort = cfg.netPort;
                            std::memcpy(fresh.netJoinAddress, cfg.netJoinAddress, sizeof fresh.netJoinAddress);
                            std::memcpy(fresh.netPlayerName, cfg.netPlayerName, sizeof fresh.netPlayerName);
                            fresh.lanPlayerTags = cfg.lanPlayerTags;
                            cfg = fresh;
                            RefreshJoyList();
                            statusNote = "Settings reset";
                        }
                        ImGui::TextDisabled("Keeps your campaign, mods and co-op details.");
                        ImGui::EndGroup();

                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }

                ImGui::EndChild();
                ImGui::PopStyleVar();

                ImGui::Spacing();
                ImGui::Spacing();

                // Bottom Action Bar
                bool canLaunch = (selCard == 0) ? hasGame : hasWarCollege;
                if (!canLaunch) ImGui::BeginDisabled();
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.14f, 0.56f, 0.28f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.68f, 0.35f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.12f, 0.48f, 0.24f, 1.0f));
                const char* btnLabel = (selCard == 0) ? "LAUNCH  M1 TANK PLATOON II" : "LAUNCH  WAR COLLEGE (DSG)";
                if (ImGui::Button(btnLabel, ImVec2(S(360.0f), S(46.0f)))) {
                    launchChoice = selCard;
                    running = false;
                }
                ImGui::PopStyleColor(3);
                if (!canLaunch) ImGui::EndDisabled();

                ImGui::SameLine();
                ImGui::BeginDisabled(!hasGame);
                if (ImGui::Button("PROVING GROUNDS", {S(176), S(46)})) {
                    launchChoice = 3;
                    running = false;
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Straight into the practice range: %d x %s at %d m%s, %s, %s.\nF12 changes the setup while you are there.",
                                      rangeSetup.count,m1::range::enemies[rangeSetup.enemy].name,rangeSetup.distance*100,
                                      rangeSetup.groups.empty() ? "" : " and more",m1::range::sites[rangeSetup.site].name,
                                      m1::range::skies[rangeSetup.sky].name);
                ImGui::SameLine();
                if (ImGui::Button("Range setup", {S(108), S(46)})) {
                    rangeModal = true;
                    ImGui::OpenPopup("Proving Grounds");
                }
                const auto space = ImGui::GetMainViewport()->Size;
                ImGui::SetNextWindowSize({std::min(S(780),space.x-S(20)),std::min(S(690),space.y-S(20))},ImGuiCond_Appearing);
                ImGui::SetNextWindowPos({space.x*.5f,space.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
                if (ImGui::BeginPopupModal("Proving Grounds",&rangeModal,ImGuiWindowFlags_NoSavedSettings)) {
                    ImGui::TextColored(launcher::sand,"GUNNERY RANGE    /    ALONE OR ON A LAN");
                    ImGui::TextWrapped("Start puts you straight in the gunner's seat. On a LAN: pick a platoon with a campaign under way, wait for the others, then press START. Your campaign is not touched.");
                    // The launch buttons stay visible while the setup scrolls.
                    ImGui::BeginChild("##rangeSetup",{0,-(S(38)+ImGui::GetTextLineHeight()*2+ImGui::GetStyle().ItemSpacing.y*5)});
                    m1::range::controls(rangeSetup);
                    ImGui::EndChild();
                    ImGui::TextWrapped("Protected hits show predicted damage. Press F12 in the range to change settings, restart or review impacts.");
                    ImGui::Spacing();
                    ImGui::BeginDisabled(!hasGame);
                    if (ImGui::Button("Start",{S(200),S(38)})) {
                        launchChoice = 3;
                        running = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Host on LAN",{S(150),S(38)})) {
                        launchChoice = 6;
                        running = false;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (ImGui::Button("Close",{S(104),S(38)})) {
                        rangeModal = false;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                } else rangeModal = false;
                ImGui::SameLine();
                if (!statusNote.empty()) {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(ImVec4(0.48f, 0.94f, 0.62f, 1.0f), "  %s", statusNote.c_str());
                } else {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("  F12 opens in-game settings");
                }

                ImGui::SameLine();
                ImGui::SetCursorPosX(contentRightX - S(120.0f));
                ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.36f, 0.14f, 0.14f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.50f, 0.18f, 0.18f, 1.0f));
                if (ImGui::Button("Quit", ImVec2(S(120.0f), S(46.0f)))) {
                    launchChoice = 2;
                    running = false;
                }
                ImGui::PopStyleColor(2);
            }

            ImGui::EndGroup();
        }
        ImGui::End();
        ImGui::PopStyleVar();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(win);
    }

    updater->cancel.store(true);
    if (!runningInstaller) {
        std::lock_guard<std::mutex> lk(updater->mtx);
        const auto& tmp=updater->downloadedExe;
        if (!tmp.empty() && DeleteFileA(tmp.c_str()))
            RemoveDirectoryA(tmp.substr(0,tmp.rfind('\\')).c_str());
    }

    // Always save updated INI & stock game.cfg settings on exit or launch
    SaveIni(iniPath, cfg);
    SaveStockGameCfg(stockCfgPath, stockCfg);
    m1::range::save(rangeSetup, dir + "\\");

    if (activeJoy) SDL_CloseJoystick(activeJoy);
    desk.shutdown();
    glDeleteTextures(2,art);
    if (keysTex) glDeleteTextures(1, &keysTex);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(glCtx);
    SDL_DestroyWindow(win);
    SDL_Quit();

    if (launchChoice == 3) {
        // Process-local configuration. A regular launch never inherits range settings from disk.
        if (!SetEnvironmentVariableA("M1TP2_RANGE", rangeSetup.encode().c_str())) return 1;
        return LaunchMainGame(dir) ? 0 : 1;
    }
    if (launchChoice == 4 || launchChoice == 6) {
        if (launchChoice == 6 && (!SetEnvironmentVariableA("M1TP2_RANGE", rangeSetup.encode().c_str()) ||
                                  !SetEnvironmentVariableA("M1TP2_LAN_RANGE", "1"))) return 1;
        SetEnvironmentVariableA("M1TP2_LAN_HOST", "1");
        return LaunchMainGame(dir) ? 0 : 1;
    }
    if (launchChoice == 5 && !joinTargetAddr.empty()) {
        SetEnvironmentVariableA("M1TP2_LAN_JOIN", joinTargetAddr.c_str());
        if (selLanTank >= 2 && selLanTank <= 4) {
            char tb[8];
            std::snprintf(tb, sizeof(tb), "%d", selLanTank);
            SetEnvironmentVariableA("M1TP2_LAN_TANK", tb);
        }
        return LaunchMainGame(dir) ? 0 : 1;
    }
    if (launchChoice == 0) return LaunchMainGame(dir) ? 0 : 1;
    if (launchChoice == 1) return LaunchWarCollege(dir) ? 0 : 1;
    return 0;
}
