#include "proving_grounds.h"
#include "action_cam.h"
#include "strongpoint.h"
#include "objectives.h"
#include "resupply.h"
#include "overlay_ui.h"
#include "video_sdl.h"
#include "glide_gl.h"
#include "vfs_mod.h"
#include "campaign_hud.h"
#include "crew.h"
#include "deployment.h"
#include "dynamic_campaign.h"
#include "campaign_ui.h"
#include "campaign_worker.h"
#include "campaign_director.h"
#include "gunnery.h"
#include "combat_ai.h"
#include "audio_mixer.h"
#include "spatial_audio.h"
#include "joystick_sdl.h"
#include "gl_loader.h"
#include "diagnostics.h"
#include "radio_chatter.h"
#include "hit_feedback.h"
#include "realistic_sight.h"
#include "net_lan.h"
#include "campaign_coop.h"
#include "coop_field.h"
#include "common.h"
#include "settings.h"

#include <windows.h>
#include <shellapi.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace m1 {

namespace {

bool g_open   = false;
static bool g_bindingHandle = false; // waiting for the key or button of the turret handle
static std::string HandleName(int code) {
    if (code <= 0) return "None";
    if (code == 1002) return "Middle mouse button";
    if (code > 1000) return "Mouse button " + std::to_string(code - 1000);
    const char* name = SDL_GetScancodeName(SDL_Scancode(code));
    return name && *name ? name : "Key " + std::to_string(code);
}

bool g_inited = false;

bool g_showSettings = true;
bool g_showCampaign = false;
bool g_showKeys     = false;
bool g_showDebug    = false;
bool g_showNet      = false;

std::string g_statusBanner;
uint64_t    g_statusUntilMs = 0;
uint64_t    g_quickToastUntilMs = 0;
char        g_quickToastText[256] = {};

// Quickstart Keyboard Layout texture (loaded lazily when Quick Keys window opens)
GLuint g_keysTex     = 0;
int    g_keysW       = 0;
int    g_keysH       = 0;
bool   g_keysTried   = false;

static void SetStatusMsg(const char* msg) {
    g_statusBanner = msg ? msg : "";
    g_statusUntilMs = SDL_GetTicks() + 3000;
}

static bool FileExistsA(const char* p) {
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void OpenExternalFile(const char* relPath, const char* label) {
    if (FileExistsA(relPath)) {
        ShellExecuteA(nullptr, "open", relPath, nullptr, nullptr, SW_SHOWNORMAL);
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Opened %s", label);
        SetStatusMsg(buf);
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Not found: %s", relPath);
        SetStatusMsg(buf);
    }
}

static void EnsureKeysTextureLoaded() {
    if (g_keysTried) return;
    g_keysTried = true;

    const char* candidates[] = {
        "docs\\M1TP2_Quickstart_Keys.png",
        "recomp\\docs\\M1TP2_Quickstart_Keys.png",
        "M1TP2_Quickstart_Keys.png"
    };
    const char* found = nullptr;
    for (const char* c : candidates) {
        if (FileExistsA(c)) { found = c; break; }
    }
    if (!found) return;

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(found, &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return;
    }

    glGenTextures(1, &g_keysTex);
    glBindTexture(GL_TEXTURE_2D, g_keysTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    gl::GenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    g_keysW = w;
    g_keysH = h;
    LogPrintf("[UI] Loaded Quickstart Keyboard Layout texture (%dx%d) from %s\n", w, h, found);
}

static void ApplyMilitaryTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding    = 6.0f;
    st.ChildRounding     = 5.0f;
    st.FrameRounding     = 4.0f;
    st.PopupRounding     = 4.0f;
    st.GrabRounding      = 4.0f;
    st.WindowBorderSize  = 1.5f;
    st.FramePadding      = ImVec2(8.0f, 4.0f);
    st.ItemSpacing       = ImVec2(8.0f, 6.0f);

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]         = ImVec4(0.055f, 0.082f, 0.095f, 0.94f);
    c[ImGuiCol_ChildBg]          = ImVec4(0.070f, 0.102f, 0.120f, 0.90f);
    c[ImGuiCol_PopupBg]          = ImVec4(0.060f, 0.090f, 0.105f, 0.96f);
    c[ImGuiCol_Border]           = ImVec4(0.24f, 0.56f, 0.36f, 0.85f);
    c[ImGuiCol_TitleBg]          = ImVec4(0.07f, 0.15f, 0.11f, 0.96f);
    c[ImGuiCol_TitleBgActive]    = ImVec4(0.10f, 0.24f, 0.16f, 0.98f);
    c[ImGuiCol_MenuBarBg]        = ImVec4(0.06f, 0.11f, 0.12f, 0.96f);
    c[ImGuiCol_FrameBg]          = ImVec4(0.10f, 0.16f, 0.19f, 0.90f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(0.15f, 0.25f, 0.28f, 0.95f);
    c[ImGuiCol_FrameBgActive]    = ImVec4(0.18f, 0.34f, 0.26f, 1.00f);
    c[ImGuiCol_CheckMark]        = ImVec4(0.32f, 0.95f, 0.52f, 1.00f);
    c[ImGuiCol_SliderGrab]       = ImVec4(0.26f, 0.78f, 0.44f, 0.95f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.34f, 0.96f, 0.54f, 1.00f);
    c[ImGuiCol_Button]           = ImVec4(0.12f, 0.28f, 0.20f, 0.92f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(0.18f, 0.42f, 0.28f, 1.00f);
    c[ImGuiCol_ButtonActive]     = ImVec4(0.22f, 0.52f, 0.34f, 1.00f);
    c[ImGuiCol_Tab]              = ImVec4(0.10f, 0.22f, 0.16f, 1.0f);
    c[ImGuiCol_TabHovered]       = ImVec4(0.20f, 0.46f, 0.31f, 1.0f);
    c[ImGuiCol_TabSelected]      = ImVec4(0.16f, 0.38f, 0.26f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = ImVec4(0.28f, 0.85f, 0.45f, 1.0f);
    c[ImGuiCol_Header]           = ImVec4(0.14f, 0.32f, 0.22f, 0.85f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.18f, 0.44f, 0.30f, 0.95f);
    c[ImGuiCol_HeaderActive]     = ImVec4(0.22f, 0.54f, 0.36f, 1.00f);
    c[ImGuiCol_Separator]        = ImVec4(0.24f, 0.45f, 0.34f, 0.65f);
}

static void DrawCampaignIntelSidebar(int winW, int winH, const CampaignSnapshot& cs) {
    int vx = 0, vy = 0, vw = winW, vh = winH;
    VideoGetViewport(false, vx, vy, vw, vh);
    int rightMargin = winW - (vx + vw);

    float px, py, pw;
    if (rightMargin >= 210) {
        pw = std::min(static_cast<float>(rightMargin - 16), 310.0f);
        px = static_cast<float>(vx + vw + 8);
        py = g_open ? 38.0f : std::max(16.0f, (winH - 470.0f) * 0.5f);
    } else {
        pw = 260.0f;
        px = static_cast<float>(winW) - pw - 12.0f;
        py = g_open ? 38.0f : 14.0f;
    }

    ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(pw, 0.0f), ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.045f, 0.072f, 0.062f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.28f, 0.72f, 0.42f, 0.92f));
    if (ImGui::Begin("##CampaignIntelHUD", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.68f, 1.0f), "CAMPAIGN INTEL");
        if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC)
            ImGui::TextWrapped("Original division map. See Operations for current sectors.");
        ImGui::Separator();

        // Verdict banner
        const char* verdict = "OPENING PHASE";
        ImVec4 vcol(0.40f, 0.86f, 0.98f, 1.0f);
        if (cs.totalBattles > 0) {
            if (cs.winPct >= cs.winThreshold) {
                verdict = "STATUS: WINNING";
                vcol = ImVec4(0.28f, 0.98f, 0.44f, 1.0f);
            } else if (cs.winPct <= cs.loseThreshold) {
                verdict = "STATUS: LOSING";
                vcol = ImVec4(1.00f, 0.34f, 0.30f, 1.0f);
            } else {
                verdict = "STATUS: CONTESTED";
                vcol = ImVec4(1.00f, 0.80f, 0.25f, 1.0f);
            }
        }
        ImGui::TextColored(vcol, "%s", verdict);
        ImGui::Text("Record: %dW - %dL  (%d%%)", cs.wins, cs.losses, cs.winPct);

        if (cs.previousBattles>=0)
            ImGui::Text("Since last report: +%dW / +%dL", cs.wins-cs.previousWins,
                        cs.losses-(cs.previousBattles-cs.previousWins));
        // Win-Rate Gauge vs Hidden Checkpoints
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        float gw = ImGui::GetContentRegionAvail().x;
        float gh = 14.0f;
        float loseX = gw * (cs.loseThreshold / 100.0f);
        float winX  = gw * (cs.winThreshold  / 100.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + gw,    p0.y + gh), IM_COL32(150, 112, 24, 235), 2.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + loseX, p0.y + gh), IM_COL32(175, 42,  42, 245), 2.0f);
        dl->AddRectFilled(ImVec2(p0.x + winX, p0.y), ImVec2(p0.x + gw, p0.y + gh), IM_COL32(36, 155, 65, 245), 2.0f);
        if (cs.totalBattles > 0) {
            float nx = p0.x + gw * (std::clamp(cs.winPct, 0, 100) / 100.0f);
            dl->AddRectFilled(ImVec2(nx - 2.0f, p0.y - 2.0f), ImVec2(nx + 2.0f, p0.y + gh + 2.0f),
                              IM_COL32(255, 255, 255, 255));
        }
        ImGui::Dummy(ImVec2(gw, gh + 2.0f));
        ImGui::TextDisabled("Defeat <= %d%%  |  Win >= %d%%", cs.loseThreshold, cs.winThreshold);

        ImGui::Separator();
        if (cs.nextCpIdx < 3) {
            ImGui::TextColored(ImVec4(0.65f, 0.94f, 0.74f, 1.0f), "Next Checkpoint #%d", cs.nextCpIdx + 1);
        } else {
            ImGui::TextColored(ImVec4(0.65f, 0.94f, 0.74f, 1.0f), "Final Campaign Cap");
        }
        ImGui::Text("Battles: %d / %d", cs.totalBattles, cs.nextCpBattles);
        ImGui::Text("Win line %d%%  |  Loss line %d%%", cs.winThreshold, cs.loseThreshold);
        ImGui::Text("Checkpoint clock   %d / %d hr", cs.elapsedHours, cs.nextCpHours);

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.65f, 0.94f, 0.74f, 1.0f), "NATO corridor progress");
        static const char* corridors[4] = { "North", "N-Central", "S-Central", "South" };
        static const char* stock[4] = { "RED", "GRN", "YEL", "BLU" };
        const auto* kFrontNames = g_cfg.campaignMode == CAMPAIGN_DYNAMIC ? corridors : stock;
        for (int i = 0; i < 4; ++i) {
            const auto& fr = cs.fronts[i];
            bool isYou = (i == cs.playerFront);
            bool isFlankRow = cs.flankEventActive && (i == cs.flankEventFront);
            const char* trend = isFlankRow
                ? (cs.flankEventIsPullback ? "FLK" : "RDP")
                : ((fr.lastDelta < 0) ? "ADV" : (fr.lastDelta > 0 ? "RET" : "HLD"));
            ImVec4 tcol = (isFlankRow && cs.flankEventIsPullback)
                ? ImVec4(1.0f, 0.52f, 0.34f, 1.0f)
                : (isYou ? ImVec4(1.0f, 0.95f, 0.45f, 1.0f)
                         : (fr.active ? ImVec4(0.84f, 0.88f, 0.86f, 1.0f) : ImVec4(0.45f, 0.50f, 0.48f, 1.0f)));
            if (fr.maxNodes<=1 || !fr.active)
                ImGui::TextColored(tcol, "%s%s    --   %s", isYou ? "> " : "  ", kFrontNames[i], fr.active ? "N/A" : "OFF");
            else ImGui::TextColored(tcol, "%s%s  %3d%%  %s",
                               isYou ? "> " : "  ", kFrontNames[i],
                               fr.progressPct, fr.active ? trend : "OFF");

            ImVec2 fp = ImGui::GetCursorScreenPos();
            float fw = ImGui::GetContentRegionAvail().x;
            float fh = 8.0f;
            if (fr.active && fr.maxNodes>1) {
                dl->AddRectFilled(fp, ImVec2(fp.x + fw, fp.y + fh), IM_COL32(148, 42, 42, 230), 2.0f);
                dl->AddRectFilled(fp, ImVec2(fp.x + fw * (fr.progressPct / 100.0f), fp.y + fh),
                                  isYou ? IM_COL32(82, 226, 250, 245) : IM_COL32(58, 162, 220, 240), 2.0f);
            } else {
                dl->AddRectFilled(fp, ImVec2(fp.x + fw, fp.y + fh), IM_COL32(48, 54, 52, 190), 2.0f);
            }
            ImGui::Dummy(ImVec2(fw, fh + 3.0f));
        }
        if (cs.flankEventActive && cs.flankEventText[0]) {
            ImVec4 fcol = cs.flankEventIsPullback ? ImVec4(1.0f, 0.52f, 0.34f, 1.0f)
                                                  : ImVec4(0.48f, 0.90f, 1.0f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, fcol);
            ImGui::TextWrapped("%s", cs.flankEventText);
            ImGui::PopStyleColor();
        }

        ImGui::Separator();
        DirectorTheaterSummary th{};
        CampaignDirectorGetTheaterSummary(th);
        if (th.valid && g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
            ImGui::TextColored(ImVec4(0.65f, 0.94f, 0.74f, 1.0f), "Theater");
            if (th.iadsStatus == 2 && th.iadsTurns > 0) {
                ImGui::TextColored(ImVec4(0.32f, 0.96f, 0.50f, 1.0f), "SAMs suppressed for %d %s", th.iadsTurns, th.iadsTurns == 1 ? "battle" : "battles");
            } else if (th.iadsStatus == 1 && th.iadsTurns > 0) {
                ImGui::TextColored(ImVec4(1.00f, 0.80f, 0.28f, 1.0f), "NATO helicopters only on Hard for %d %s", th.iadsTurns, th.iadsTurns == 1 ? "battle" : "battles");
            } else {
                ImGui::TextColored(ImVec4(1.00f, 0.42f, 0.36f, 1.0f), "SAMs active. No air support on hard missions");
            }
            if (th.artyDisruptedTurns > 0)
                ImGui::TextColored(ImVec4(0.42f, 0.92f, 0.62f, 1.0f), "Enemy artillery silenced for %d %s", th.artyDisruptedTurns, th.artyDisruptedTurns == 1 ? "battle" : "battles");
            else
                ImGui::TextDisabled("Enemy artillery operational");
            if (th.fuelDegradedTurns > 0)
                ImGui::TextColored(ImVec4(0.42f, 0.92f, 0.62f, 1.0f), "Enemy fuel shortage for %d %s", th.fuelDegradedTurns, th.fuelDegradedTurns == 1 ? "battle" : "battles");
            if (th.airbaseControlTurns > 0)
                ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.00f, 1.0f), "Airbase in use for %d %s", th.airbaseControlTurns, th.airbaseControlTurns == 1 ? "battle" : "battles");
            if (th.reconIntelTurns > 0)
                ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.00f, 1.0f), "Recon UAV ready for %d %s", th.reconIntelTurns, th.reconIntelTurns == 1 ? "battle" : "battles");
            ImGui::Separator();
        }
        DirectorOpInfo op{};
        CampaignDirectorGetOp(op);
        if (op.active && op.opKind > 0) {
            static const char* kDiffNames[3] = { "EASY", "MEDIUM", "HARD" };
            int dIdx = std::clamp(op.difficulty, 0, 2);
            ImVec4 postCol = (dIdx == 2) ? ImVec4(1.0f, 0.46f, 0.38f, 1.0f)
                           : (dIdx == 0) ? ImVec4(0.40f, 0.94f, 0.56f, 1.0f)
                           : ImVec4(0.98f, 0.82f, 0.42f, 1.0f);
            ImGui::TextColored(postCol, "%s  /  %s  /  %s", kDiffNames[dIdx], op.posture, op.title);
            if (op.landmark[0])    ImGui::TextColored(ImVec4(0.76f, 0.88f, 0.78f, 1.0f), "Objective: %s", op.landmark);
            if (op.supportNote[0]) {
                ImVec4 sCol = (op.airPolicy == AIR_POLICY_DENIED) ? ImVec4(1.0f, 0.42f, 0.36f, 1.0f)
                            : (op.airPolicy == AIR_POLICY_HELI_ONLY) ? ImVec4(1.0f, 0.82f, 0.32f, 1.0f)
                            : (op.airPolicy == AIR_POLICY_FULL) ? ImVec4(0.35f, 0.96f, 0.54f, 1.0f)
                            : ImVec4(0.58f, 0.86f, 0.98f, 1.0f);
                ImGui::TextColored(sCol, "Support: %s", op.supportNote);
            }
            if (op.hvts[0])        ImGui::TextWrapped("Targets: %s", op.hvts);
            if (op.allies[0])      ImGui::TextColored(ImVec4(0.54f, 0.86f, 1.0f, 1.0f), "Allies: %s", op.allies);
            if (op.rewardNote[0]) {
                dynamic::ActiveMission am{};
                if (dynamic::activeMission(am))
                    ImGui::TextWrapped("Reward: +%d CP (%s)", am.rewardCp, am.sectorName);
            }
            ImGui::Separator();
        }
        dynamic::drawSidebarSummary();
        ImGui::TextDisabled("F12 for settings");
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

static float g_pillBottom = 0.0f;

static bool     g_prevInGlide3D    = false;
static uint64_t g_opToastUntilMs   = 0;
static uint64_t g_hvtToastUntilMs  = 0;
static char     g_hvtToastText[128] = {};
static int      g_missionModalState = 0; // 0=idle, 1=open, 2=accepted, 3=cancelled
static bool     g_rushRepairs = false;
static int      g_updateModalState  = 0; // 0=idle, 1=open, 2=done

static void DrawSelectServiceGuide(int winW, int winH) {
    int vx = 0, vy = 0, vw = winW, vh = winH;
    VideoGetViewport(false, vx, vy, vw, vh);
    int rightMargin = winW - (vx + vw);

    float px, py, pw;
    if (rightMargin >= 220) {
        pw = std::clamp(static_cast<float>(rightMargin - 16), 220.0f, 360.0f);
        px = static_cast<float>(vx + vw + 8);
        py = g_open ? 38.0f : std::max(16.0f, (winH - 460.0f) * 0.5f);
    } else {
        pw = std::min(560.0f, static_cast<float>(winW) - 24.0f);
        px = (static_cast<float>(winW) - pw) * 0.5f;
        py = static_cast<float>(winH) - 185.0f;
    }

    ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(pw, 0.0f), ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.045f, 0.072f, 0.062f, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.32f, 0.78f, 0.46f, 0.95f));
    if (ImGui::Begin("##SelectServiceGuide", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.68f, 1.0f), "SERVICE BRANCH GUIDE");
        ImGui::TextDisabled("Your platoon is always 4x M1A2 Abrams.\nService sets your task force & air support:");
        ImGui::Separator();

        ImGui::TextColored(ImVec4(0.98f, 0.72f, 0.36f, 1.0f), "U.S. MARINE CORPS (USMC)");
        ImGui::TextWrapped("Ground: Fast wheeled LAV-25, LAV-AT (TOW), LAV-AD, LAV-M mortars, AAV-7A1 APCs.");
        ImGui::TextColored(ImVec4(0.58f, 0.86f, 1.0f, 1.0f), "Air: AH-1W SuperCobra + AV-8B Harrier II");
        ImGui::TextDisabled("Lighter, agile combined-arms; 1st-3rd Marine units.");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.42f, 0.96f, 0.56f, 1.0f), "U.S. ARMY - ARMOR");
        ImGui::TextWrapped("Ground: Heavy M2A3 Bradley IFVs (25mm+TOW), extra M1A2 tanks, M-113A3, Avenger / M5 Linebacker, M-106.");
        ImGui::TextColored(ImVec4(0.58f, 0.86f, 1.0f, 1.0f), "Air: AH-64A / AH-64D Longbow + A-10 CAS");
        ImGui::TextDisabled("Heaviest armored punch & tough mechanized infantry.");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.98f, 0.88f, 0.36f, 1.0f), "U.S. ARMY - CAVALRY");
        ImGui::TextWrapped("Ground: M3A3 Bradley CFVs (recon/heavy TOW), extra M1A2 tanks, M-901 ITV, Avenger / M5 Linebacker.");
        ImGui::TextColored(ImVec4(0.58f, 0.86f, 1.0f, 1.0f), "Air: OH-58D/AH-64 Air Cav + RAH-66 Comanche + A-10");
        ImGui::TextDisabled("Best recon optics & attack helicopter package (ACR).");
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

// Use a matching director offer for the highlighted operation on entry, after
// rest, and on explicit clicks (matching by mission posture/type, not slot index).
static void SyncCommandSelection(const DirectorBoardState& board) {
    dynamic::DynamicCampaignSlot slot{};
    if (g_cfg.campaignMode != CAMPAIGN_DYNAMIC || !dynamic::current(slot) || !slot.worldInitialized) return;
    int index = campaign_ui::selectedMission(slot);
    if (index >= 0 && board.offerCount > 0) {
        int matched = campaign_ui::matchDirectorOffer(board, slot.missions[index]);
        if (matched >= 0) CampaignDirectorSelectOffer(matched);
    }
}

// Time, territory or the operation changed. Picks that no longer fit the free allowance start over.
static void RefreshCommandBoard() {
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    SyncCommandSelection(board);
    CampaignDirectorGetBoard(board);
    if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(board.reqPresetIdx == 3 ? 3 : 0);
}

static void DrawMissionSelectModal(const DirectorBoardState& board) {
    const bool lanSession = NetLanSessionActive();
    const bool lanCoop = lanSession && NetLanIsHost();
    if (lanSession && !lanCoop) {
        g_missionModalState = 3;
        return;
    }
    dynamic::DynamicCampaignSlot slot{};
    if (!dynamic::current(slot) || !slot.worldInitialized) {
        g_missionModalState = lanSession ? 3 : 2;
        return;
    }
    const auto& offer = board.offers[board.selectedIdx];
    RequisitionUnit catalog[20]{};
    int count =
        CampaignDirectorGetRequisitionCatalog(board.serviceBranch, board.world, offer.opKind == 5, catalog, 20);
    auto dir = damage::gameFile("World\\") + board.world + "\\";
    BattleLayoutPreview battlePreview{};
    bool hasPreview = CampaignDirectorGetBattlePreview(battlePreview);
    if (hasPreview) {
        int mi = campaign_ui::selectedMission(slot);
        if (mi >= 0 && mi < dynamic::kMaxMissions && slot.missions[mi].valid) {
            const auto& dm = slot.missions[mi];
            battlePreview.estEnemyVehicles   = dm.estimatedEnemy;
            battlePreview.intelConfidencePct = dm.intelConfidence;
            if (dm.redFormation < dynamic::kMaxFormations && slot.formations[dm.redFormation].valid)
                std::snprintf(battlePreview.enemyFormation, sizeof battlePreview.enemyFormation, "%s",
                              slot.formations[dm.redFormation].name);
        }
    }
    campaign_ui::Input input{board, &slot, dir.c_str(), catalog, count,
                             deploy::requested()};
    input.coopLan = lanCoop;
    if (lanCoop) {
        auto adv = NetLanGetAdvert();
        NetLanStatus st{};
        NetLanGetStatus(st);
        input.coopAllowDamaged = adv.allowDamaged != 0;
        for (int i = 0; i < 4; ++i) {
            auto& dst = input.coopSeats[i];
            const auto& src = adv.seats[i];
            dst.occupied = src.occupied;
            dst.status = src.status;
            dst.crewAlive = src.crewAlive;
            dst.repairHours = src.repairHours;
            dst.pingMs = -1;
            if (src.occupied) input.crews |= 1u << i; // every player's tank goes
            std::strncpy(dst.occupant, src.occupant, sizeof(dst.occupant) - 1);
            if (dst.occupant[0]) {
                for (int p = 0; p < st.numPlayers; ++p) {
                    if (std::strncmp(st.players[p].name, dst.occupant, 15) == 0) {
                        dst.pingMs = st.players[p].pingMs;
                        break;
                    }
                }
            }
        }
    }
    dynamic::LastBattleReport lastRep{};
    if (dynamic::lastReport(lastRep)) input.lastReport = &lastRep;
    if (hasPreview) input.preview = &battlePreview;
    input.resolveWorldFile = [](const char* dir, const char* world, const char* name) {
        std::string path;
        if (g_cfg.enableMods && VfsResolvePath(std::string("World\\") + world + "\\" + name, path)) return path;
        return std::string(dir) + name;
    };
    damage::Repairs rep{};
    if (damage::campaignRepairs(rep)) {
        dynamic::spending::advanceTo(rep, slot.clock.nativeHours);
        input.damaged = g_cfg.enhancedDamage && std::any_of(rep.tank, rep.tank + 4,
                                                           [](const auto& w) { return w.pending(); });
        input.rushRepairs = g_rushRepairs && input.damaged &&
                            slot.economy.salvage >= dynamic::spending::kRepairCost;
        if (input.rushRepairs) dynamic::spending::accelerate(rep);
        const unsigned missing = damage::missingTanks(rep);
        if (!lanCoop) input.crews = deploy::limit(input.crews, missing);
        else for (int c = 1; c < 4; ++c) // a player always gets a tank
            if (missing & (1u << c) && !input.coopSeats[c].occupied) input.crews &= ~(1u << c);
        int worn[4];
        for (int c = 0; c < 4; ++c)
            worn[c] = missing & (1u << c) ? damage::noTank : damage::hullDamage(rep.tank[c]);
        // In co-op everyone keeps the tank picked in the lobby.
        if (!lanCoop) deploy::assignHulls(worn, input.crews, input.hull);
        for (int c = 0; c < 4; ++c) {
            int h = input.hull[c];
            const auto& w = rep.tank[h];
            if (missing & (1u << h)) input.waitHours[c] = rep.wait[h];
            if (lanCoop && input.waitHours[c] && !input.coopSeats[c].occupied) {
                input.coopSeats[c].status = netproto::SEAT_REPAIR;
                input.coopSeats[c].repairHours = rep.wait[h];
                continue;
            }
            input.repairHours[c] =
                std::max(0, 12 * std::max({int(w.heat[0]), int(w.heat[1]), int(w.heat[2])}) - rep.rest[h]);
            if (lanCoop && input.rushRepairs) { // the lobby shows the tanks before the rush
                auto& seat = input.coopSeats[c];
                seat.repairHours = uint8_t(std::min(255, input.repairHours[c]));
                if (seat.status == netproto::SEAT_REPAIR && !seat.repairHours)
                    seat.status = worn[c] ? netproto::SEAT_DAMAGED : netproto::SEAT_OK;
            }
        }
    }
    std::copy_n(g_cfg.ammoLoad, 4, input.load.n);
    int style = g_cfg.campaignStyle, zoom = g_cfg.campaignZoom;
    auto action = campaign_ui::draw(input, g_cfg.campaignStyle, g_cfg.campaignZoom);
    if (style != g_cfg.campaignStyle || zoom != g_cfg.campaignZoom) SaveConfig();
    if (action.reload && action.load.valid()) {
        std::copy_n(action.load.n, 4, g_cfg.ammoLoad);
        SaveConfig();
    }
    if (action.cancel) {
        g_missionModalState = 3;
        return;
    }
    if (action.war != campaign_ui::WarChoice::None) {
        action.war == campaign_ui::WarChoice::FreePlay ? dynamic::continueWar() : dynamic::restartWar();
        g_rushRepairs = false;
        CampaignDirectorSetSupport(0);
        RefreshCommandBoard();
        return;
    }
    if (action.recon) {
        // Paid for now, so the purchase stays even if the player backs out.
        dynamic::buyRecon(campaign_ui::selectedMission(slot));
        return;
    }
    if (action.support) {
        CampaignDirectorSetSupport(board.support ^ action.support);
        return;
    }
    if (action.toggleRepairs) {
        g_rushRepairs = !input.rushRepairs;
        return;
    }
    if (action.mission >= 0) {
        dynamic::selectMission(action.mission);
        if (action.mission < dynamic::kMaxMissions && slot.missions[action.mission].valid) {
            int matched = campaign_ui::matchDirectorOffer(board, slot.missions[action.mission]);
            if (matched >= 0) CampaignDirectorSelectOffer(matched);
            if (action.mission != campaign_ui::selectedMission(slot)) {
                g_rushRepairs = false;
                CampaignDirectorSetSupport(0);
                RefreshCommandBoard();
                return;
            }
        }
    }
    if (action.preset >= 0) CampaignDirectorApplyRequisitionPreset(action.preset);
    if (action.delta) {
        CampaignDirectorAdjustRequisitionUnit(action.pid, action.delta);
    }
    if (action.crews) deploy::request(action.crews);
    if (action.rest) {
        dynamic::restAndRefit(action.rest);
        g_rushRepairs = false;
        CampaignDirectorSetSupport(0);
        RefreshCommandBoard();
        return;
    }
    // A simultaneous Enter must not confirm a purchase that hasn't been displayed.
    if (action.preset >= 0 || action.delta) return;
    if (action.accept) {
        if (lanCoop && (!NetLanSessionActive() || !NetLanIsHost())) {
            g_missionModalState = 3;
            return;
        }
        dynamic::ActiveMission am{};
        if (!dynamic::commitSelectedMission(&am)) {
            if (lanCoop) OverlayShowToast("Unable to commit selected operation.", 4500);
            return;
        }
        CampaignSetPlayerFront(am.front);
        CampaignSyncNativeFronts();
        const bool built = CampaignDirectorRebuildForSelectedMission();
        if (lanCoop) {
            if (!built) {
                OverlayShowToast("Unable to build operation for LAN co-op. Review selection or press Back.", 4500);
                return;
            }
        }
        const int extra = std::max(0, board.reqSpent - board.reqBudget);
        const bool rush = input.rushRepairs;
        if ((extra || rush || board.support) &&
            (!built || !dynamic::stageMissionSpending(slot, extra, rush, board.support))) {
            OverlayShowToast("Unable to confirm task force costs. Review your order.", 4500);
            return;
        }
        g_missionModalState = 2;
    }
}

static void DrawHvtStatusPill(int winW, const DirectorHvtStatus& hvt) {
    if (!hvt.active || hvt.total <= 0) return;
    float topY = g_open ? 34.0f : 10.0f;
    ImGui::SetNextWindowPos(ImVec2(static_cast<float>(winW) - 12.0f, topY), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGuiWindowFlags pf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImVec4 col = hvt.thresholdMet ? ImVec4(0.34f, 0.98f, 0.54f, 1.0f) : ImVec4(1.00f, 0.78f, 0.34f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.07f, 0.06f, 0.82f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(col.x, col.y, col.z, 0.88f));
    if (ImGui::Begin("##M1HvtPill", nullptr, pf)) {
        ImGui::TextColored(col, "%s   %d of %d destroyed%s",
                           hvt.label, hvt.destroyed, hvt.total,
                           hvt.thresholdMet ? "   -   enough for a partial result" : "");
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

static void DrawHvtAchievedToast(int winW, const char* msg, float alpha) {
    if (alpha <= 0.01f || !msg || !msg[0]) return;
    ImGui::SetNextWindowPos(ImVec2(winW * 0.5f, g_open ? 38.0f : 16.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGuiWindowFlags pf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.14f, 0.08f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.34f, 0.98f, 0.54f, 0.95f));
    if (ImGui::Begin("##M1HvtToast", nullptr, pf)) {
        ImGui::TextColored(ImVec4(0.40f, 1.0f, 0.58f, 1.0f), "%s", msg);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

static void DrawBattleOpToast(int winW, const DirectorOpInfo& op, float alpha) {
    if (alpha <= 0.01f) return;
    float maxW = std::min(580.0f, std::max(340.0f, winW * 0.50f));
    ImGui::SetNextWindowPos(ImVec2(winW * 0.5f, g_open ? 36.0f : 14.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 0.0f), ImVec2(maxW, 260.0f));
    ImGuiWindowFlags pf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    static const char* kDiffTag[3] = { "EASY", "MEDIUM", "HARD" };
    int dIdx = std::clamp(op.difficulty, 0, 2);
    ImVec4 postCol = (dIdx == 2) ? ImVec4(1.0f, 0.46f, 0.38f, alpha)
                   : (dIdx == 0) ? ImVec4(0.38f, 0.95f, 0.56f, alpha)
                   : ImVec4(0.95f, 0.81f, 0.51f, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.09f, 0.07f, 0.88f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(postCol.x, postCol.y, postCol.z, 0.85f));
    if (ImGui::Begin("##M1BattleOpToast", nullptr, pf)) {
        ImGui::PushTextWrapPos(maxW - 20.0f);
        ImGui::TextColored(postCol, "%s  /  %s  /  %s", kDiffTag[dIdx], op.posture, op.title);
        ImGui::Separator();
        if (op.landmark[0] && !objectives::planned.count) {
            ImGui::TextColored(ImVec4(0.84f, 0.90f, 0.82f, 1.0f), "Objective: %s   /   Grid %d %d",
                               op.landmark, op.objGridX, op.objGridZ);
        }
        for (int i = 0; i < objectives::planned.count; ++i) {
            const auto& g = objectives::planned.goals[i];
            const bool done = objectives::now.done[i];
            ImGui::TextColored(done ? ImVec4(0.45f, 0.95f, 0.58f, 1.0f) : ImVec4(1.0f, 0.86f, 0.45f, 1.0f), "%d  %s%s%s", i + 1,
                               objectives::planned.hold && g.kind == objectives::Kind::Main ? "Hold " : "",
                               g.kind == objectives::Kind::Bunkers ? "Bunkers" : g.name,
                               done ? "   DONE" : g.kind == objectives::Kind::Main ? "" : " (optional)");
        }
        if (op.supportNote[0]) {
            ImVec4 sCol = (op.airPolicy == AIR_POLICY_DENIED) ? ImVec4(1.0f, 0.42f, 0.36f, 1.0f)
                        : (op.airPolicy == AIR_POLICY_HELI_ONLY) ? ImVec4(1.0f, 0.82f, 0.32f, 1.0f)
                        : (op.airPolicy == AIR_POLICY_FULL) ? ImVec4(0.35f, 0.96f, 0.54f, 1.0f)
                        : ImVec4(0.54f, 0.86f, 1.0f, 1.0f);
            ImGui::TextColored(sCol, "Support: %s", op.supportNote);
        }
        if (op.hvts[0]) {
            ImGui::TextColored(ImVec4(0.96f, 0.72f, 0.64f, 1.0f), "Targets: %s", op.hvts);
        }
        if (const auto& line = strongpoint::planned; line.count || line.dugCount || line.trenchCount) {
            dynamic::ActiveMission am{};
            const int intel = dynamic::activeMission(am) && am.intel ? am.intel : 75;
            char text[128];
            if (line.friendly || line.count) {
                line.describe(text, sizeof text, intel);
                ImGui::TextColored(line.friendly ? ImVec4(0.54f, 0.86f, 1.0f, 1.0f) : ImVec4(1.0f, 0.62f, 0.52f, 1.0f),
                                   line.friendly ? "Your line: %s" : "Dug in:  %s", text);
            }
            line.describeCover(text, sizeof text, intel);
            if (text[0]) ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.52f, 1.0f), "Cover:   %s", text);
        }
        if (op.allies[0]) {
            ImGui::TextColored(ImVec4(0.54f, 0.86f, 1.0f, 1.0f), "Allies:  %s", op.allies);
        }
        if (op.rewardNote[0]) {
            if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
                dynamic::ActiveMission am{};
                if (coop::order())
                    ImGui::TextColored(ImVec4(0.74f, 0.94f, 0.76f, 1.0f), "Reward:  %s", op.rewardNote);
                else if (dynamic::activeMission(am))
                    ImGui::TextColored(ImVec4(0.74f, 0.94f, 0.76f, 1.0f), "Reward:  +%d CP (%s)", am.rewardCp, am.sectorName);
            } else {
                ImGui::TextColored(ImVec4(0.74f, 0.94f, 0.76f, 1.0f), "Reward:  %s", op.rewardNote);
            }
        }
        if (!NetLanSessionActive()) ImGui::TextDisabled("F12, Campaign shows this again");
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

static void DrawStatsPill() {
    float topY = g_open ? 32.0f : 10.0f;
    ImGui::SetNextWindowPos(ImVec2(10.0f, topY), ImGuiCond_Always);
    ImGuiWindowFlags pf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.07f, 0.06f, 0.82f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.28f, 0.82f, 0.44f, 0.88f));
    if (ImGui::Begin("##M1StatsPill", nullptr, pf)) {
        if (g_stats.inGlide3D) {
            ImGui::TextColored(ImVec4(0.40f, 0.98f, 0.55f, 1.0f),
                "GLIDE HD %dx%d [%s %s] | %.0f FPS | MSAA %dX | AF %dX | TRIS %d",
                g_stats.renderW, g_stats.renderH,
                GlideGetViewName(g_stats.currentView),
                g_stats.horPlusActive ? "HOR+" : "4:3",
                g_stats.fps, g_stats.activeMsaa, g_cfg.anisotropy, g_stats.triangles);
            DiagSnapshot d;
            DiagnosticsGetSnapshot(d);
            bool nearFull = d.poolUsed >= kDiagObjectPoolSlots - 16;
            ImVec4 poolCol = (d.failedTotal > 0 || nearFull) ? ImVec4(1.0f, 0.45f, 0.35f, 1.0f)
                                                             : ImVec4(0.70f, 0.86f, 0.74f, 1.0f);
            ImGui::TextColored(poolCol,
                "OBJECTS %d/%d (peak %d) | LOST: %u shells, %u missiles, %u effects",
                d.poolUsed, kDiagObjectPoolSlots, d.poolPeak,
                d.failedSpawns[5], d.failedSpawns[6], d.failedSpawns[2]);
        } else {
            int winW = 0, winH = 0;
            VideoGetWindowSize(winW, winH);
            ImGui::TextColored(ImVec4(0.40f, 0.98f, 0.55f, 1.0f),
                "2D/SW MODE %dx%d | %.0f FPS | F12 for the menu",
                winW, winH, g_stats.fps);
        }
        g_pillBottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

// Last few platoon-net radio calls as text, top-left (below the stats pill when it is shown).
static void DrawRadioSubtitles(int winW, float topY) {
    RadioSubtitle subs[5];
    int n = RadioGetSubtitles(subs, 5);
    if (n == 0) return;
    ImGui::SetNextWindowPos(ImVec2(10.0f, topY), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(std::max(320.0f, winW * 0.42f), 10000.0f));
    ImGuiWindowFlags pf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.05f, 0.04f, 0.62f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.28f, 0.82f, 0.44f, 0.35f));
    if (ImGui::Begin("##M1RadioSubtitles", nullptr, pf)) {
        ImGui::PushTextWrapPos(std::max(320.0f, winW * 0.42f) - 16.0f);
        for (int i = n - 1; i >= 0; --i) {  // oldest at the top, newest at the bottom
            bool newest = (i == 0) && subs[i].ageSeconds < 12.0f;
            float a = newest ? 1.0f : std::max(0.45f, 0.85f - 0.1f * static_cast<float>(i));
            ImVec4 col = newest ? ImVec4(0.98f, 0.86f, 0.45f, 1.0f) : ImVec4(0.72f, 0.88f, 0.76f, a);
            ImGui::TextColored(col, "%s", subs[i].text);
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

// The same settings and names as the launcher.
static void DrawSettingsWindow() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 44.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430.0f, 0.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Settings", &g_showSettings)) {
        ImGui::End();
        return;
    }
    bool changed = false;
    auto tip = [](const char* text) { if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text); };
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
    if (ImGui::BeginTabBar("##SettingsTabs")) {
        if (ImGui::BeginTabItem("Display")) {
            bool video = ImGui::Checkbox("Full screen (Alt+Enter)", &g_cfg.fullscreen);
            changed |= ImGui::SliderFloat("Brightness", &g_cfg.gamma, 0.70f, 1.60f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            int aa = g_cfg.msaaSamples >= 8 ? 3 : g_cfg.msaaSamples >= 4 ? 2 : g_cfg.msaaSamples >= 2 ? 1 : 0;
            if (ImGui::Combo("Anti-aliasing", &aa, "Off\0" "2x\0" "4x\0" "8x\0")) {
                g_cfg.msaaSamples = std::min(aa ? 1 << aa : 0, g_stats.maxMsaa);
                GlideApplySettings();
                changed = true;
            }
            video |= ImGui::Checkbox("VSync", &g_cfg.vsync);
            if (ImGui::Checkbox("Light graphics for slow PCs", &g_cfg.lightGraphics)) {
                ApplyLightGraphics();
                changed = true;
            }
            tip("Turns off sun shadows and contact shading.");
            video |= ImGui::Checkbox("Smooth menus and maps (F11)", &g_cfg.linearFilter2D);
            tip("Softens the 1998 menu and map artwork. Off keeps the pixels sharp.");
            changed |= ImGui::Checkbox("Show frame rate", &g_cfg.showStatsHud);
            if (video) {
                VideoApplyDisplaySettings();
                changed = true;
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sound")) {
            bool audio = ImGui::Checkbox("Mute all", &g_cfg.audioMute);
            auto percent = [&](const char* label, float& v) {
                int pct = static_cast<int>(std::lround(v * 100.0f));
                const bool moved = ImGui::SliderInt(label, &pct, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
                if (moved) v = pct / 100.0f;
                audio |= moved;
                return moved;
            };
            ImGui::BeginDisabled(g_cfg.audioMute);
            percent("Master", g_cfg.audioMasterVol);
            // Zero also turns the stock menu music off in game.cfg.
            float music = mem<int>(addr::g_GameCfgMusic) ? g_cfg.audioMusicVol : 0.0f;
            if (percent("Music", music)) {
                g_cfg.audioMusicVol = music;
                mem<int>(addr::g_GameCfgMusic) = music > 0.0f;
                settings::fixGameCfg("game.cfg", music > 0.0f);
            }
            percent("Guns and effects", g_cfg.audioSfxVol);
            percent("Engines", g_cfg.audioEngineVol);
            percent("Crew and radio", g_cfg.audioVoiceVol);
            ImGui::EndDisabled();
            changed |= ImGui::Checkbox("Commander's gunnery calls", &g_cfg.commanderVoice);
            tip("Your commander calls targets and turret corrections, and where your misses land.");
            changed |= ImGui::Combo("Mute crew and radio", &g_cfg.muteCrewOutside, "Never\0In the action camera\0In all outside views\0");
            tip("Crew and radio stop talking while you watch from outside, for a cleaner picture or a recording.");
            changed |= ImGui::Checkbox("Radio subtitles", &g_cfg.radioSubtitles);
            tip("Shows the last five radio calls in the top left corner.");
            if (audio) {
                AudioApplySettings();
                SpatialAudioOnSettingsChanged();
                changed = true;
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Controls")) {
            changed |= ImGui::Combo("Gunner mouse", &g_cfg.gunnerMouseMode, "Smooth stick\0Direct\0");
            tip("Smooth stick: the turret turns faster the further you push.\nDirect: the sight follows the mouse, up to the real turret speed.\nThe binoculars and the vision blocks always follow the mouse directly.");
            changed |= ImGui::SliderFloat("Sensitivity", &g_cfg.gunnerMouseSens, 0.25f, 3.00f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
            changed |= ImGui::Checkbox("Commander fires the .50 cal", &g_cfg.commanderGun);
            tip("While you are in the gunner's sight (F4, F5), he engages infantry and light vehicles within 1,800 m.\nIn the hatch view (F7) the gun is yours, and J gets you down and up again. He leaves you the last 100 rounds.\nOff: he only keeps watch. J switches between automatic, up and down.");
            if (ImGui::Button(((g_bindingHandle ? std::string("Press a key or mouse button...") : HandleName(g_cfg.turretHandle)) + "###handle").c_str(),
                              ImVec2(ImGui::CalcItemWidth(), 0))) g_bindingHandle = !g_bindingHandle;
            ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::TextUnformatted("Commander's turret handle");
            tip("Hold it in the hatch view (F7) or at the binoculars (Z or wheel up there) and the turret turns to where you look.\nLet go on an enemy and the gunner engages it. Otherwise the gun stays there until he finds a target.\nClick to choose another key or button. Delete: none.");
            changed |= ImGui::Checkbox("(Multi-monitor) Lock mouse to the game while aiming", &g_cfg.lockMouse);
            tip("Click into the gunner's sight to take the turret. The mouse then stays in the game window.\nRight-click lets go of both. So do Alt+Tab, F12, pausing and leaving the sight.\nDirect mouse is always locked while aiming.");
            bool stick = !g_cfg.disableJoystick;
            if (ImGui::Checkbox("Use a joystick or gamepad", &stick)) {
                g_cfg.disableJoystick = !stick;
                JoystickSDLOnConfigChanged();
                changed = true;
            }
            if (stick) {
                ImGui::TextDisabled("%s. Set axes and buttons in the launcher.", JoystickSDLGetActiveName());
                int pct = static_cast<int>(std::lround(g_cfg.joyDeadzone * 100.0f));
                if (ImGui::SliderInt("Dead zone", &pct, 0, 35, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
                    g_cfg.joyDeadzone = pct / 100.0f;
                    changed = true;
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Game")) {
            int mode = g_cfg.campaignMode == CAMPAIGN_ORIGINAL;
            if (ImGui::Combo("Campaign", &mode, "Dynamic\0Original 1998\0")) {
                g_cfg.campaignMode = mode ? CAMPAIGN_ORIGINAL : CAMPAIGN_DYNAMIC;
                changed = true;
            }
            tip("Original 1998: the stock campaign.\n"
                "Dynamic: a sector map with battalions, supply and intel that carry over between battles.\n"
                "Takes effect at the next campaign screen.");
            changed |= ImGui::Checkbox("Skip the intro videos", &g_cfg.skipIntro);
            changed |= ImGui::Checkbox("Open the launcher first", &g_cfg.showLauncherOnStartup);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::PopItemWidth();
    if (changed) SaveConfig();
    ImGui::End();
}

static void DrawCampaignWindow(int winW, int winH) {
    ImGui::SetNextWindowSize({std::min(640.f, winW - 24.f), std::min(420.f, winH - 50.f)}, ImGuiCond_Appearing);
    if (ImGui::Begin("Campaign", &g_showCampaign)) {
        DirectorOpInfo op{};
        CampaignDirectorGetOp(op);
        if (op.active) {
            ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.42f, 1.0f), "%s: %s", op.posture, op.title);
            if (op.landmark[0]) ImGui::Text("Objective: %s, grid %d %d", op.landmark, op.objGridX, op.objGridZ);
            if (op.hvts[0]) ImGui::TextWrapped("Targets: %s", op.hvts);
            if (op.allies[0]) ImGui::Text("With you: %s", op.allies);
            ImGui::TextWrapped("%s", op.summary);
            ImGui::Separator();
        }
        dynamic::draw();
        deploy::draw();
        crew::draw(CampaignRoster());
    }
    ImGui::End();
}

static float g_keysZoom = 0.0f; // 0.0 = Fit to window, >0 = manual scale

static void DrawQuickKeysWindow(int winW, int winH) {
    EnsureKeysTextureLoaded();
    float maxH = std::max(420.0f, static_cast<float>(winH) - 80.0f);
    float maxW = std::max(640.0f, static_cast<float>(winW) - 80.0f);
    float aspect = (g_keysW > 0 && g_keysH > 0) ? (static_cast<float>(g_keysW) / static_cast<float>(g_keysH)) : (16.0f / 9.0f);
    float initH = std::min(maxH, 1140.0f);
    float initW = std::min(maxW, initH * aspect + 24.0f);
    initH = std::min(maxH, (initW - 24.0f) / aspect + 68.0f);
    ImGui::SetNextWindowPos(ImVec2((winW - initW) * 0.5f, std::max(30.0f, (winH - initH) * 0.5f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(initW, initH), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("M1TP2 Quickstart Keyboard Layout", &g_showKeys)) {
        ImGui::End();
        return;
    }

    if (ImGui::Button("Fit")) g_keysZoom = 0.0f;
    ImGui::SameLine();
    if (ImGui::Button("100%")) g_keysZoom = 1.0f;
    ImGui::SameLine();
    if (ImGui::Button("125%")) g_keysZoom = 1.25f;
    ImGui::SameLine();
    if (ImGui::Button("Open Manual PDF")) OpenExternalFile("M1_Tank_Platoon_II_Manual.pdf", "Manual PDF");
    ImGui::SameLine();
    if (ImGui::Button("Open Keyboard Image Externally")) OpenExternalFile("docs\\M1TP2_Quickstart_Keys.png", "Quickstart PNG");
    ImGui::Separator();

    if (g_keysTex && g_keysW > 0 && g_keysH > 0) {
        ImVec2 avail = ImGui::GetContentRegionAvail();
        float imgAreaW = std::max(200.0f, avail.x);
        float imgAreaH = std::max(140.0f, avail.y);
        ImGuiWindowFlags cf = (g_keysZoom > 0.0f) ? ImGuiWindowFlags_HorizontalScrollbar : 0;
        ImGui::BeginChild("##OverlayKeysScroll", ImVec2(imgAreaW, imgAreaH), ImGuiChildFlags_None, cf);
        ImVec2 inner = ImGui::GetContentRegionAvail();
        float drawW, drawH;
        if (g_keysZoom <= 0.0f) {
            drawW = inner.x;
            drawH = drawW / aspect;
            if (drawH > inner.y) {
                drawH = inner.y;
                drawW = drawH * aspect;
            }
        } else {
            drawW = static_cast<float>(g_keysW) * g_keysZoom;
            drawH = static_cast<float>(g_keysH) * g_keysZoom;
        }
        float padX = std::max(0.0f, (inner.x - drawW) * 0.5f);
        float padY = std::max(0.0f, (inner.y - drawH) * 0.5f);
        if (padX > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + padX);
        if (padY > 0.0f) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + padY);
        ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(g_keysTex)), ImVec2(drawW, drawH));
        ImGui::EndChild();
    } else {
        ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Quickstart Controls Summary (docs\\M1TP2_Quickstart_Keys.png not found)");
        ImGui::Separator();
        ImGui::Text("VIEWS:   F1=TC Pit | F2=Gnr Pit | F3=IVIS Map | F4=GPS Sight | F5=Aux | F6=VisBlk | F7=TC Hatch | F8=Chase");
        ImGui::Text("TANKS:   Shift+F1..F4 = Jump to Tank #1..#4 | F9/F10 = Prev/Next Vehicle (Shift = Platoon) | U=Action Camera");
        ImGui::Text("GUNNERY: 1=Sabot 2=HEAT 3=MPAT 4=STAFF 5=Coax | Space=Lase | Enter/LMB=Fire | T=Thermal | Z=10x X=3x");
        ImGui::Text("DRIVE:   Arrows=Drive | A=AutoDrive, evades | S=Stop | C/V/B=Speed | G=Gun->Hull | Shift+G=Hull->Gun");
        ImGui::Text("PLATOON: F=Fire at Will | H=Hold Fire | Shift+W/L/C/V=Wedge/Line/Col/Vee | Bksp=Smoke Gren | /=Smoke Gen");
    }

    ImGui::End();
}

static void DrawCoopSeatBoard(const NetLanStatus& st, bool compact) {
    auto adv = NetLanGetAdvert();
    if (adv.hasCampaign) {
        ImGui::TextColored(ImVec4(0.92f, 0.84f, 0.48f, 1.0f), "%s · Day %u %02u:00 · W/L %u/%u",
                           netproto::TheaterLabel(adv),
                           unsigned(adv.day), unsigned(adv.hour), unsigned(adv.wins), unsigned(adv.losses));
    } else {
        ImGui::TextColored(ImVec4(0.92f, 0.84f, 0.48f, 1.0f), "Co-op  ·  %s",
                           adv.inBattle ? "IN BATTLE" : "LOBBY");
    }
    if (st.isHost) {
        bool allowDmg = coop::allowDamaged();
        if (ImGui::Checkbox("Allow guests to take damaged tanks", &allowDmg)) {
            coop::setAllowDamaged(allowDmg);
        }
    }
    if (ImGui::BeginTable("##coopseats", compact ? 3 : 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Tank", ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Health", ImGuiTableColumnFlags_WidthFixed, compact ? 74.0f : 86.0f);
        ImGui::TableSetupColumn("Occupant");
        if (!compact) ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableHeadersRow();
        for (int i = 0; i < 4; ++i) {
            const auto& sa = adv.seats[i];
            const bool selectable = netproto::SeatSelectable(sa, adv.allowDamaged != 0);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("Tank %d", i + 1);
            ImGui::TableNextColumn();
            ImVec4 stCol = sa.status == netproto::SEAT_OK ? ImVec4(0.45f, 0.92f, 0.55f, 1.0f)
                         : sa.status == netproto::SEAT_DAMAGED ? ImVec4(0.98f, 0.82f, 0.32f, 1.0f)
                         : ImVec4(0.92f, 0.45f, 0.40f, 1.0f);
            if (sa.status == netproto::SEAT_REPAIR)
                ImGui::TextColored(stCol, "REP %uh", unsigned(sa.repairHours));
            else
                ImGui::TextColored(stCol, "%s %u/4", netproto::SeatStatusLabel(sa.status), unsigned(sa.crewAlive));
            ImGui::TableNextColumn();
            bool isMine = false;
            int ping = -1;
            if (sa.occupied != netproto::OCC_OPEN && sa.occupant[0]) {
                for (int p = 0; p < st.numPlayers; ++p) {
                    if (std::strncmp(st.players[p].name, sa.occupant, 15) == 0) {
                        isMine = st.players[p].isLocal;
                        ping = st.players[p].pingMs;
                        break;
                    }
                }
                if (ping >= 0) ImGui::Text("%s (%dms)", sa.occupant, ping);
                else ImGui::Text("%s%s", sa.occupant, sa.occupied == netproto::OCC_HOST ? " [H]" : "");
            } else {
                ImGui::TextDisabled("OPEN (AI)");
            }
            if (!compact) {
                ImGui::TableNextColumn();
                ImGui::PushID(i);
                if (!st.isHost && i >= 1 && adv.inBattle) {
                    if (netproto::CanJoinBattle(adv) && selectable) {
                        if (ImGui::SmallButton("Join")) NetLanRequestSeat(i + 1);
                    } else {
                        ImGui::TextDisabled("-");
                    }
                } else if (!st.isHost && i >= 1 && !st.locked) {
                    if (isMine) {
                        if (ImGui::SmallButton("Leave")) NetLanRequestSeat(0);
                    } else if (selectable) {
                        if (ImGui::SmallButton("Take")) NetLanRequestSeat(i + 1);
                    } else {
                        ImGui::TextDisabled("-");
                    }
                } else if (st.isHost && i >= 1 && !st.locked && sa.occupied == netproto::OCC_GUEST) {
                    if (ImGui::SmallButton("Unseat")) {
                        for (int p = 0; p < st.numPlayers; ++p) {
                            if (std::strncmp(st.players[p].name, sa.occupant, 15) == 0) {
                                coop::assignSeatHost(st.players[p].dpid, 0);
                                break;
                            }
                        }
                    }
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
}

static void DrawCoopLobbyStrip(int winW, int /*winH*/) {
    NetLanStatus st{};
    NetLanGetStatus(st);
    if (!st.active) return;
    float w = std::min(340.0f, winW * 0.28f);
    ImGui::SetNextWindowPos(ImVec2(winW - w - 12.0f, 12.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.86f);
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    if (ImGui::Begin("Co-op Platoon##lobbyStrip", nullptr, wf)) {
        DrawCoopSeatBoard(st, false);
        const auto adv = NetLanGetAdvert();
        if (!st.isHost && adv.inBattle)
            ImGui::TextWrapped("%s", netproto::CanJoinBattle(adv) ? "The host is in battle. Join takes a tank over from its AI crew."
                                                                   : "The host is in battle. No tank is free, wait for the next one.");
        if (st.isHost && !st.locked) {
            bool range = coop::practiceNext();
            if (ImGui::Checkbox("Practice range", &range)) coop::setPractice(range);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("START opens the range instead of a campaign battle.\nThe campaign is not touched.");
            if (range) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Set up...")) { range::openPanel(); OverlayToggle(); }
            }
        } else if (!st.isHost && adv.campaignMode == netproto::PRACTICE) {
            ImGui::TextUnformatted(adv.inBattle ? "Practice range" : "Next: practice range");
        }
        if (coop::war() && ImGui::SmallButton("Last battle report")) coop::openReport();
        ImGui::TextDisabled("F12 = chat  |  Insert = overlay");
    }
    ImGui::End();
}

static void DrawNetWindow() {
    ImGui::SetNextWindowPos(ImVec2(560.0f, 515.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(470.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("LAN co-op", &g_showNet)) {
        ImGui::End();
        return;
    }
    NetLanStatus st;
    NetLanGetStatus(st);
    if (!st.active) {
        ImGui::TextDisabled("No session. Host or join from the launcher, or from Multiplayer in the main menu.");
    } else {
        ImGui::Text("%s \"%s\"  |  port %d  |  %s", st.isHost ? "HOSTING" : "JOINED", st.sessionName, st.port,
                    st.locked ? "LOCKED (battle)" : "open");
        if (!st.isHost) ImGui::Text("Host: %s", st.hostAddr);
        ImGui::Separator();
        if (ImGui::BeginTable("##netplayers", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
            ImGui::TableSetupColumn("Player");
            ImGui::TableSetupColumn("Role");
            ImGui::TableSetupColumn("Ping");
            ImGui::TableHeadersRow();
            for (int i = 0; i < st.numPlayers; ++i) {
                const NetLanPlayerInfo& p = st.players[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%s%s", p.name, p.isLocal ? "  (you)" : "");
                ImGui::TableNextColumn(); ImGui::TextUnformatted(p.isHost ? "host" : "client");
                ImGui::TableNextColumn();
                if (p.pingMs >= 0) ImGui::Text("%d ms", p.pingMs); else ImGui::TextDisabled("-");
            }
            ImGui::EndTable();
        }
        ImGui::Separator();
        DrawCoopSeatBoard(st, false);
        ImGui::Separator();
        ImGui::Text("Sent %.1f KB / %u msgs   Received %.1f KB / %u msgs",
                    static_cast<double>(st.bytesSent) / 1024.0, st.msgsSent,
                    static_cast<double>(st.bytesRecv) / 1024.0, st.msgsRecv);
    }
    ImGui::Separator();
    ImGui::TextDisabled("These apply to the next session.");
    if (ImGui::Checkbox("Name tags above players", &g_cfg.lanPlayerTags)) SaveConfig();
    if (ImGui::InputTextWithHint("Name", "Empty uses your game name",
                                 g_cfg.netPlayerName, sizeof(g_cfg.netPlayerName))) SaveConfig();
    if (ImGui::InputInt("Port", &g_cfg.netPort)) {
        if (g_cfg.netPort < 1024) g_cfg.netPort = 1024;
        if (g_cfg.netPort > 65535) g_cfg.netPort = 65535;
        SaveConfig();
    }
    if (ImGui::InputText("Extra host addresses", g_cfg.netJoinAddress, sizeof(g_cfg.netJoinAddress))) SaveConfig();
    ImGui::TextDisabled("e.g. 10.0.0.5, 192.168.2.20:47710  (VPN / other subnets)");
    ImGui::TextDisabled("In a lobby F12 opens chat. Insert opens this menu.");
    ImGui::End();
}

static void DrawDebugWindow() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 515.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(520.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Diagnostics", &g_showDebug)) {
        ImGui::End();
        return;
    }

    int winW = 0, winH = 0;
    VideoGetWindowSize(winW, winH);
    ImGui::Text("Window: %dx%d  |  FPS: %.1f", winW, winH, g_stats.fps);
    ImGui::Text("Glide 3D: %s  |  View %d (%s)  |  Hor+: %s",
                g_stats.inGlide3D ? "YES" : "NO",
                g_stats.currentView, GlideGetViewName(g_stats.currentView),
                g_stats.horPlusActive ? "ACTIVE" : "4:3");
    ImGui::Text("Draw Calls: %d  |  Triangles: %d  |  Cached Textures: %d",
                g_stats.drawCalls, g_stats.triangles, g_stats.cachedTex);
    ImGui::Text("Game Cfg Render Mode: %s  |  VFS Hits: %d",
                mem<uint32_t>(addr::g_GameCfgRenderMode) == 1 ? "GLIDE" :
                (mem<uint32_t>(addr::g_GameCfgRenderMode) == 2 ? "D3D->GLIDE" : "SOFTWARE"),
                g_stats.vfsHits);

    ImGui::Separator();
    DiagSnapshot d;
    DiagnosticsGetSnapshot(d);
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "World Object Pool (this mission)");
    ImGui::Text("Effects skipped to keep the reserve free: %u", d.effectsSkippedForReserve);
    ImGui::Text("In use: %d / %d  |  Peak: %d  |  Frames at 100%%: %u",
                d.poolUsed, kDiagObjectPoolSlots, d.poolPeak, d.framesPoolFull);
    ImGui::Text("Failed spawns: %u  (shells %u, missiles %u, effects %u, vehicles %u)",
                d.failedTotal, d.failedSpawns[5], d.failedSpawns[6], d.failedSpawns[2], d.failedSpawns[1]);
    if (d.failedTotal > 0) {
        ImGui::Text("Last failure: type %d %s from 0x%08X",
                    d.lastFailType, DiagObjectTypeName(d.lastFailType), d.lastFailSite);
    }
    ImGui::Text("Bad CreateSurface requests: %u", d.badSurfaceCount);
    if (d.badSurfaceCount > 0) {
        ImGui::Text("Last: %u bytes (w=%d h=%d) from 0x%08X",
                    d.badSurfaceLastSize, d.badSurfaceLastW, d.badSurfaceLastH, d.badSurfaceLastSite);
    }

    ImGui::Separator();
    RadioStats rs;
    RadioGetStats(rs);
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Platoon Radio Calls");
    ImGui::Text("Calls this mission: %u  |  Dropped (radio busy): %u  |  Waiting: %u",
                rs.callsSent, rs.callsDropped, rs.queued);
    ImGui::Text("Last: %s", rs.lastCall[0] ? rs.lastCall : "-");
    if (ImGui::Button("Test Radio Call")) RadioRequestTestCall();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A platoon mate sends a SPOTREP: \"<you> six, <callsign> <number>, SPOTREP, enemy armor ...\"");
    }
    ImGui::SameLine();
    if (ImGui::Button("List Platoons in Log")) RadioRequestUnitDump();

    ImGui::Separator();
    GunneryTelemetry gt;
    GunneryGetTelemetry(gt);
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Fire control");
    ImGui::Text("Turret %+.2f deg/s (smoothed %+.2f)  |  Tank %.1f m/s", gt.instOmegaDegS, gt.smoothOmegaDegS, gt.tankSpeedMps);
    ImGui::Text("Last shot: %.0f m, lead %+.1f m/s (stock %+.1f)  |  Rounds kept after AI shots: %u",
                gt.lastLasedRangeM, gt.lastLeadMps, gt.lastStockLeadMps, gt.ammoKeptCount);

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Mods");
    ImGui::Text("Active: %d  |  Files: %d  |  Unit changes: %d  |  Reads this session: %d",
                g_stats.activeMods, g_stats.modFiles, g_stats.unitOverrides, g_stats.vfsHits);
    if (ImGui::Button("Reload mods")) {
        VfsModReload();
        SetStatusMsg("Mods reloaded");
    }
    ImGui::SameLine();
    if (ImGui::Button("Open mods folder")) {
        CreateDirectoryA("mods", nullptr);
        ShellExecuteA(nullptr, "open", "mods", nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::TextDisabled("Details are in m1tp2_recomp.log.");
    ImGui::End();
}

} // namespace

void OverlayInit(SDL_Window* window, SDL_GLContext glCtx) {
    if (g_inited || !window || !glCtx) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigDebugHighlightIdConflicts = false; // a message for programmers, the UI test looks for these
    io.IniFilename = nullptr; // Keep clean, don't litter imgui.ini in game root
    ApplyMilitaryTheme();
    campaign_ui::init();

    ImGui_ImplSDL3_InitForOpenGL(window, glCtx);
    ImGui_ImplOpenGL3_Init("#version 330 core");
    g_inited = true;
    LogPrintf("[UI] Dear ImGui F12 Overlay initialized (OpenGL 3.3 Core)\n");
}

void OverlayShutdown() {
    if (!g_inited) return;
    if (g_keysTex) {
        glDeleteTextures(1, &g_keysTex);
        g_keysTex = 0;
    }
    campaign_ui::shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_inited = false;
}

bool OverlayIsOpen() { return g_open; }

void OverlayToggle() {
    g_open = !g_open;
    g_bindingHandle = false;
    if (g_inited) {
        // Draw ImGui's own software cursor while the overlay is open so M1TP2's Win32
        // ShowCursor(FALSE) counter can never hide the cursor in fullscreen OpenGL.
        ImGui::GetIO().MouseDrawCursor = g_open;
    }
    SDL_HideCursor();
    if (!g_open) {
        SaveConfig();
    }
}

bool OverlayHandleEvent(const SDL_Event& ev) {
    if (g_bindingHandle && g_open) {
        if (ev.type == SDL_EVENT_KEY_DOWN) {
            const auto key = ev.key.scancode;
            if (key == SDL_SCANCODE_DELETE || key == SDL_SCANCODE_BACKSPACE) g_cfg.turretHandle = 0;
            else if (key != SDL_SCANCODE_ESCAPE && (key < SDL_SCANCODE_F1 || key > SDL_SCANCODE_F12)) g_cfg.turretHandle = int(key);
            g_bindingHandle = false;
            SaveConfig();
            return true;
        }
        // Left fires the .50 cal and right is taken by the stock game.
        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button != SDL_BUTTON_LEFT && ev.button.button != SDL_BUTTON_RIGHT) {
            g_cfg.turretHandle = 1000 + std::min<int>(ev.button.button, 5);
            g_bindingHandle = false;
            SaveConfig();
            return true;
        }
    }
    if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
        // F12 is the stock multiplayer lobby chat key (0x40B260): leave it to the game while in a
        // LAN session outside the 3D sim. Insert always opens the overlay.
        bool f12ToGame = ev.key.scancode == SDL_SCANCODE_F12 && !g_open &&
                         NetLanSessionActive() && !g_stats.inGlide3D;
        if ((ev.key.scancode == SDL_SCANCODE_F12 && !f12ToGame) || ev.key.scancode == SDL_SCANCODE_INSERT) {
            OverlayToggle();
            return true;
        }
    }
    if (!g_open) {
        bool coopStrip = g_inited && NetLanSessionActive() && !g_stats.inGlide3D &&
                         g_missionModalState != 1 && g_updateModalState != 1 && !campaign_worker::active();
        if (coopStrip && (ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                          ev.type == SDL_EVENT_MOUSE_BUTTON_UP || ev.type == SDL_EVENT_MOUSE_WHEEL)) {
            ImGui_ImplSDL3_ProcessEvent(&ev);
            return ImGui::GetIO().WantCaptureMouse;
        }
        return false;
    }

    if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_ESCAPE) {
        OverlayToggle();
        return true;
    }

    if (g_inited) {
        ImGui_ImplSDL3_ProcessEvent(&ev);
    }

    // Swallow all keyboard & mouse input while F12 overlay is open
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
            return true;
        default:
            return false;
    }
}

static void DrawQuickToast(int winW, float alpha) {
    if (!g_quickToastText[0] || alpha <= 0.01f) return;
    ImGui::SetNextWindowPos(ImVec2(static_cast<float>(winW) * 0.5f, g_open ? 40.0f : 18.0f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.13f, 0.08f, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_Border,   ImVec4(0.32f, 0.92f, 0.50f, 0.95f));
    if (ImGui::Begin("##QuickToast", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.65f, 1.0f, 0.75f, 1.0f), "%s", g_quickToastText);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

void OverlayShowToast(const char* msg, uint32_t durationMs) {
    if (!msg || !msg[0]) return;
    std::snprintf(g_quickToastText, sizeof(g_quickToastText), "%s", msg);
    g_quickToastUntilMs = SDL_GetTicks() + durationMs;
    SetStatusMsg(msg);
}

void OverlayRender(int winW, int winH) {
    if (!g_inited || winW <= 0 || winH <= 0) return;

    range::onFrame();
    strongpoint::frame();
    objectives::frame();
    resupply::frame();
    campaign_worker::frame();
    CampaignSnapshot cs;
    bool showCampHud = false;
    bool showMissionModal = false;
    bool showSvcGuide = false;
    DirectorBoardState board{};
    if (!g_stats.inGlide3D) {
        showSvcGuide = CampaignInSelectServiceDialog();
        if (g_missionModalState == 1) {
            CampaignDirectorGetBoard(board);
            showMissionModal = board.ready && board.offerCount > 0;
        }
        if (g_cfg.campaignIntelHud) {
            CampaignGetSnapshot(cs);
            showCampHud = cs.valid && cs.inCampaignUi && !showMissionModal;
        }
    }

    // Detect entry into 3D battle and trigger 14-second auto-fading Special Op briefing toast + HVT ticker
    DirectorOpInfo battleOp{};
    DirectorHvtStatus hvtStatus{};
    if (g_stats.inGlide3D) {
        CampaignDirectorTick3D();
        CampaignDirectorGetOp(battleOp);
        CampaignDirectorGetHvtStatus(hvtStatus, true);
        if (const auto* o = coop::order()) battleOp = *o; // a moment after the start
        if (const auto* t = coop::targets(true)) hvtStatus = *t;
        static bool shown;
        if (!g_prevInGlide3D) shown = false;
        if (!shown && battleOp.active && battleOp.opKind > 0) {
            shown = true;
            g_opToastUntilMs = SDL_GetTicks() + 14000;
        }
        if (hvtStatus.justMetThreshold && hvtStatus.bannerText[0]) {
            std::snprintf(g_hvtToastText, sizeof g_hvtToastText, "%s", hvtStatus.bannerText);
            g_hvtToastUntilMs = SDL_GetTicks() + 9000;
        }
    } else {
        g_opToastUntilMs = 0;
        g_hvtToastUntilMs = 0;
    }
    g_prevInGlide3D = g_stats.inGlide3D;

    float opToastAlpha = 0.0f;
    if (g_stats.inGlide3D && battleOp.active && battleOp.opKind > 0 && g_opToastUntilMs > 0) {
        uint64_t nowMs = SDL_GetTicks();
        if (nowMs < g_opToastUntilMs) {
            uint64_t rem = g_opToastUntilMs - nowMs;
            opToastAlpha = (rem < 2500) ? (static_cast<float>(rem) / 2500.0f) : 1.0f;
        }
    }
    float hvtToastAlpha = 0.0f;
    if (g_stats.inGlide3D && g_hvtToastUntilMs > 0 && opToastAlpha <= 0.01f) {
        uint64_t nowMs = SDL_GetTicks();
        if (nowMs < g_hvtToastUntilMs) {
            uint64_t rem = g_hvtToastUntilMs - nowMs;
            hvtToastAlpha = (rem < 2000) ? (static_cast<float>(rem) / 2000.0f) : 1.0f;
        }
    }
    bool showHvtPill = g_stats.inGlide3D && hvtStatus.active && hvtStatus.total > 0 && !action_cam::on();

    RadioSubtitle anySub[1];
    bool showRadioSubs = g_cfg.radioSubtitles && !AudioCrewMuted() && g_stats.inGlide3D && RadioGetSubtitles(anySub, 1) > 0;

    float quickToastAlpha = 0.0f;
    if (g_quickToastUntilMs > 0 && g_quickToastText[0]) {
        uint64_t nowMs = SDL_GetTicks();
        if (nowMs < g_quickToastUntilMs) {
            uint64_t rem = g_quickToastUntilMs - nowMs;
            quickToastAlpha = (rem < 450) ? (static_cast<float>(rem) / 450.0f) : 1.0f;
        }
    }

    float shotAlpha = 0;
    const char* shotText = g_stats.inGlide3D ? action_cam::caption(shotAlpha) : nullptr;
    bool showHitFx = g_stats.inGlide3D && HitFeedbackHasVisuals() && !action_cam::on();
    bool showSight = RealisticSightActive() || BinocularsActive() || (LookDialActive() && !action_cam::on());
    bool showUpdateModal = (g_updateModalState == 1);
    bool showCoopTags = coop::hasLabels() && !action_cam::on();
    bool showCoopStrip = NetLanSessionActive() && !g_stats.inGlide3D && !showMissionModal &&
                         !showUpdateModal && !g_open && !campaign_worker::active();

    if (!g_open && !shotText && !damage::warning() && !range::active() && !range::loading() && !g_cfg.showStatsHud && !showCampHud && !showMissionModal && !showUpdateModal && !showSvcGuide && !showRadioSubs &&
        !showHvtPill && !showHitFx && !showSight && !showCoopStrip && !showCoopTags && opToastAlpha <= 0.01f && hvtToastAlpha <= 0.01f && quickToastAlpha <= 0.01f) {
        return;
    }

    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, winW, winH);

    ImGui::GetIO().MouseDrawCursor = g_open || showUpdateModal || (showMissionModal && !campaign_worker::active());
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    if (showSight) {
        RealisticSightDrawOverlay(winW, winH);
        BinocularsDrawOverlay(winW, winH);
        if (!action_cam::on()) LookDialDraw(winW, winH);
    }
    if (showHitFx) {
        HitFeedbackDrawOverlay(winW, winH);
    }
    if (showUpdateModal) {
        dynamic::DynamicCampaignSlot slot{};
        const bool local = dynamic::current(slot) && slot.worldInitialized;
        const coop::War* war = local ? nullptr : coop::war();
        if (war) slot = war->slot;
        if (local || war) {
            dynamic::LastBattleReport rep{};
            bool hasRep = dynamic::lastReport(rep);
            if (war) { rep = war->report; hasRep = true; }
            const char* wname = war && war->world[0] ? war->world : (board.world[0]) ? board.world : "poland";
            auto dir = damage::gameFile("World\\") + wname + "\\";
            campaign_ui::UpdateInput uin{slot, hasRep ? &rep : nullptr, wname, dir.c_str()};
            uin.resolveWorldFile = [](const char* d, const char* w, const char* n) {
                std::string path;
                if (g_cfg.enableMods && VfsResolvePath(std::string("World\\") + w + "\\" + n, path)) return path;
                return std::string(d) + n;
            };
            int st = g_cfg.campaignStyle, zm = g_cfg.campaignZoom;
            bool done = campaign_ui::drawUpdate(uin, g_cfg.campaignStyle, g_cfg.campaignZoom);
            if (st != g_cfg.campaignStyle || zm != g_cfg.campaignZoom) SaveConfig();
            if (done) g_updateModalState = 2;
        } else {
            g_updateModalState = 2;
        }
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        return;
    }
    if (showMissionModal) {
        DrawMissionSelectModal(board);
        if (g_quickToastUntilMs > 0 && g_quickToastText[0]) {
            uint64_t nowMs = SDL_GetTicks();
            if (nowMs < g_quickToastUntilMs) {
                uint64_t rem = g_quickToastUntilMs - nowMs;
                float toastA = (rem < 450) ? (static_cast<float>(rem) / 450.0f) : 1.0f;
                if (toastA > 0.01f) DrawQuickToast(winW, toastA);
            }
        }
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        return;
    }
    if (showSvcGuide) {
        DrawSelectServiceGuide(winW, winH);
    }
    if (showCampHud) {
        DrawCampaignIntelSidebar(winW, winH, cs);
    }
    if (g_cfg.showStatsHud) {
        DrawStatsPill();
    }
    if (showRadioSubs) {
        float topY = g_cfg.showStatsHud ? g_pillBottom + 6.0f : (g_open ? 32.0f : 10.0f);
        DrawRadioSubtitles(winW, topY);
    }
    if (showHvtPill) {
        DrawHvtStatusPill(winW, hvtStatus);
    }
    if (opToastAlpha > 0.01f) {
        DrawBattleOpToast(winW, battleOp, opToastAlpha);
    } else if (hvtToastAlpha > 0.01f) {
        DrawHvtAchievedToast(winW, g_hvtToastText, hvtToastAlpha);
    }
    if (quickToastAlpha > 0.01f) {
        DrawQuickToast(winW, quickToastAlpha);
    }

    if (g_open) {
        if (ImGui::BeginMainMenuBar()) {
            ImGui::TextColored(ImVec4(0.32f, 0.96f, 0.50f, 1.0f), "M1TP2 NATIVE");
            ImGui::Separator();

            if (ImGui::BeginMenu("Game")) {
                if (ImGui::MenuItem("War College")) {
                    ShellExecuteA(nullptr, "open", "m1tp2_native.exe", "--war-college", nullptr, SW_SHOWNORMAL);
                    SetStatusMsg("Launching War College...");
                }
                if (ImGui::MenuItem("Manual (PDF)")) {
                    OpenExternalFile("M1_Tank_Platoon_II_Manual.pdf", "Official Manual PDF");
                }
                if (ImGui::MenuItem("v1.2 patch notes")) {
                    OpenExternalFile("M1TP2Readme.txt", "v1.2 Patch Notes");
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Quit M1 Tank Platoon II")) {
                    SaveConfig();
                    using GameShutdownFn = int(__cdecl*)();
                    using CrtExitFn      = void(__cdecl*)(int);
                    reinterpret_cast<GameShutdownFn>(addr::GameShutdown)();
                    reinterpret_cast<CrtExitFn>(addr::CrtExit)(0);
                }
                ImGui::EndMenu();
            }

            ImGui::MenuItem("Settings", nullptr, &g_showSettings);
            const bool campaign = CampaignIsActive() && !NetLanSessionActive();
            if (campaign) ImGui::MenuItem("Campaign", nullptr, &g_showCampaign);
            range::menuItem();
            ImGui::MenuItem("Keys", nullptr, &g_showKeys);
            ImGui::MenuItem("Diagnostics", nullptr, &g_showDebug);
            ImGui::MenuItem("LAN co-op", nullptr, &g_showNet);
            if (ImGui::MenuItem("Screenshot")) {
                VideoRequestScreenshotToClipboard();
            }

            ImGui::Separator();
            if (!g_statusBanner.empty() && SDL_GetTicks() < g_statusUntilMs) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", g_statusBanner.c_str());
            } else {
                ImGui::TextDisabled("[PrtScr] Screenshot | [Alt+Enter] Fullscreen | [F12 / Esc] Close");
            }
            ImGui::EndMainMenuBar();
        }

        if (g_showSettings) DrawSettingsWindow();
        if (g_showCampaign && CampaignIsActive() && !NetLanSessionActive()) DrawCampaignWindow(winW, winH);
        if (g_showKeys)     DrawQuickKeysWindow(winW, winH);
        if (g_showDebug)    DrawDebugWindow();
        if (g_showNet)      DrawNetWindow();
    }

    if (!g_open && shotText) {
        const float size = std::max(18.f, winH * .026f), x = winW * .05f, y = winH * .88f;
        auto* dl = ImGui::GetBackgroundDrawList();
        dl->AddText(nullptr, size, {x + 2, y + 2}, IM_COL32(0, 0, 0, int(170 * shotAlpha)), shotText);
        dl->AddText(nullptr, size, {x, y}, IM_COL32(236, 230, 214, int(255 * shotAlpha)), shotText);
    }
    if (!g_open) damage::draw();
    if (!g_open && showCoopTags) coop::drawLabels(winH);
    if (showCoopStrip) DrawCoopLobbyStrip(winW, winH);
    range::draw(g_open, winW, winH);
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool OverlayRunMissionSelectModal() {
    dynamic::clearMissionSpending();
    if (!campaign_worker::active()) dynamic::uncommit(); // the autopilot picks its mission before the board opens
    g_rushRepairs = false;
    const bool enteredLan = NetLanSessionActive();
    if (enteredLan && !NetLanIsHost()) return false;
    if (!g_inited || !VideoGetWindow()) return !enteredLan;
    DirectorBoardState board{};
    CampaignDirectorGetBoard(board);
    if (!board.ready || board.offerCount <= 0) return !enteredLan;
    SyncCommandSelection(board);
    CampaignDirectorGetBoard(board);

    campaign_ui::reset();
    SyncCommandSelection(board);
    if (enteredLan) {
        CampaignDirectorGetBoard(board);
        CampaignDirectorSetSupport(0);
        if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(board.reqPresetIdx == 3 ? 3 : 0);
    }
    g_missionModalState = 1;
    ImGui::GetIO().MouseDrawCursor = true;
    SDL_HideCursor();

    using GameShutdownFn = int(__cdecl*)();
    using CrtExitFn      = void(__cdecl*)(int);

    // The scratch campaign worker can capture a live board without driving
    // the desktop, spending game time, or changing the selected operation.
    if (campaign_worker::active()) {
        const int original=g_cfg.campaignStyle;
        for (int i=0;i<campaign_ui::StyleCount;++i) {
            g_cfg.campaignStyle=i;
            VideoPresent2DNow();
            VideoCaptureCampaignBoard(i);
            VideoPresent2DNow();
        }
        g_cfg.campaignStyle=original;
        g_missionModalState=2;
    }
    while (g_missionModalState == 1) {
        NetLanPump();
        if (enteredLan && (!NetLanSessionActive() || !NetLanIsHost())) {
            g_missionModalState = 3;
            break;
        }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                SaveConfig();
                reinterpret_cast<GameShutdownFn>(addr::GameShutdown)();
                reinterpret_cast<CrtExitFn>(addr::CrtExit)(0);
                g_missionModalState = 0;
                return false;
            }
            if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || ev.type == SDL_EVENT_WINDOW_RESIZED) {
                VideoApplyDisplaySettings();
                continue;
            }
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                    g_missionModalState = 3;
                    break;
                }
                // Forward Enter to the same selection and commit path as the launch button.
            }
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }
        if (g_missionModalState != 1) break;
        VideoPresent2DNow();
        SDL_Delay(8);
    }

    bool accepted = (g_missionModalState == 2) && (!enteredLan || (NetLanSessionActive() && NetLanIsHost()));
    g_missionModalState = 0;
    ImGui::GetIO().MouseDrawCursor = g_open;
    return accepted;
}

bool OverlayRunCampaignUpdateModal() {
    if (!g_inited || !VideoGetWindow()) return false;
    const bool enteredLan = NetLanSessionActive();
    const bool host = NetLanIsHost();
    dynamic::DynamicCampaignSlot slot{};
    const bool local = dynamic::current(slot) && slot.worldInitialized;
    if (!local && !coop::war()) return false;
    if (campaign_worker::active()) { // headless tests don't block on interactive update modal
        LogPrintf("[AUTOPILOT] Campaign report opened (%s)\n", local ? "own campaign" : "from the host");
        if (local) dynamic::markReportShown();
        return true;
    }

    campaign_ui::reset();
    g_updateModalState = 1;
    ImGui::GetIO().MouseDrawCursor = true;
    SDL_HideCursor();

    using GameShutdownFn = int(__cdecl*)();
    using CrtExitFn      = void(__cdecl*)(int);

    bool sessionLost = false;
    while (g_updateModalState == 1) {
        NetLanPump();
        if (enteredLan && (!NetLanSessionActive() || NetLanIsHost() != host)) {
            sessionLost = true;
            break;
        }
        if (enteredLan && !host && coop::called()) break; // the host has started the next battle
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                SaveConfig();
                reinterpret_cast<GameShutdownFn>(addr::GameShutdown)();
                reinterpret_cast<CrtExitFn>(addr::CrtExit)(0);
                g_updateModalState = 0;
                return true;
            }
            if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || ev.type == SDL_EVENT_WINDOW_RESIZED) {
                VideoApplyDisplaySettings();
                continue;
            }
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.scancode == SDL_SCANCODE_ESCAPE ||
                    ev.key.scancode == SDL_SCANCODE_RETURN ||
                    ev.key.scancode == SDL_SCANCODE_KP_ENTER ||
                    ev.key.scancode == SDL_SCANCODE_SPACE) {
                    g_updateModalState = 2;
                    break;
                }
            }
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }
        if (g_updateModalState != 1) break;
        VideoPresent2DNow();
        SDL_Delay(8);
    }

    g_updateModalState = 0;
    ImGui::GetIO().MouseDrawCursor = g_open;
    if (sessionLost) return false;
    if (local) dynamic::markReportShown();
    return true;
}

} // namespace m1
