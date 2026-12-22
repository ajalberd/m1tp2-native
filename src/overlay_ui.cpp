#include "proving_grounds.h"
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
#include "common.h"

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
bool g_inited = false;

bool g_showDisplay  = true;
bool g_showAudio    = false;
bool g_showGunnery  = false;
bool g_showCampaign = false;
bool g_showCrew = false;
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
        if (th.valid && g_cfg.enhancedCampaignMissions) {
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
                if (g_cfg.campaignMode == CAMPAIGN_DYNAMIC) {
                    dynamic::ActiveMission am{};
                    if (dynamic::activeMission(am))
                        ImGui::TextWrapped("Reward: +%d CP (%s)", am.rewardCp, am.sectorName);
                } else {
                    ImGui::TextWrapped("Reward: %s", op.rewardNote);
                }
            }
            ImGui::Separator();
        }
        ImGui::TextColored(g_cfg.fixCampaignFrontBug ? ImVec4(0.42f, 0.95f, 0.55f, 1.0f)
                                                     : ImVec4(0.98f, 0.72f, 0.26f, 1.0f),
                           g_cfg.fixCampaignFrontBug ? "AI Fronts: Balanced (/10)" : "AI Fronts: 1998 Stock Bug");
        ImGui::TextColored(g_cfg.enhancedCampaignMissions ? ImVec4(0.42f, 0.95f, 0.55f, 1.0f)
                                                          : ImVec4(0.62f, 0.68f, 0.64f, 1.0f),
                           g_cfg.enhancedCampaignMissions ? "Campaign Director: Active" : "Campaign Director: Stock");
        dynamic::drawSidebarSummary();
        ImGui::TextDisabled("Press F12 for Native Settings");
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

static void DrawMissionSelectModal(const DirectorBoardState& board) {
    const bool lanSession = NetLanSessionActive();
    const bool lanCoop = lanSession && NetLanIsHost();
    if (lanSession && !lanCoop) {
        g_missionModalState = 3;
        return;
    }
    dynamic::DynamicCampaignSlot slot{};
    bool dynamicMode = g_cfg.campaignMode == CAMPAIGN_DYNAMIC && dynamic::current(slot) && slot.worldInitialized;
    const auto& offer = board.offers[board.selectedIdx];
    RequisitionUnit catalog[20]{};
    int count =
        CampaignDirectorGetRequisitionCatalog(board.serviceBranch, board.world, offer.opKind == 5, catalog, 20);
    auto dir = damage::gameFile("World\\") + board.world + "\\";
    BattleLayoutPreview battlePreview{};
    bool hasPreview = CampaignDirectorGetBattlePreview(battlePreview);
    if (hasPreview && dynamicMode) {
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
    campaign_ui::Input input{board, dynamicMode ? &slot : nullptr, dir.c_str(), catalog, count,
                             lanCoop ? 15u : deploy::requested()};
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
    if (dynamicMode && dynamic::lastReport(lastRep)) input.lastReport = &lastRep;
    if (hasPreview) input.preview = &battlePreview;
    input.resolveWorldFile = [](const char* dir, const char* world, const char* name) {
        std::string path;
        if (g_cfg.enableMods && VfsResolvePath(std::string("World\\") + world + "\\" + name, path)) return path;
        return std::string(dir) + name;
    };
    damage::Repairs rep{};
    if (dynamicMode && !lanCoop && damage::campaignRepairs(rep)) {
        dynamic::spending::advanceTo(rep, slot.clock.nativeHours);
        input.damaged = g_cfg.enhancedDamage && std::any_of(rep.tank, rep.tank + 4,
                                                           [](const auto& w) { return w.pending(); });
        input.rushRepairs = g_rushRepairs && input.damaged &&
                            slot.economy.salvage >= dynamic::spending::kRepairCost;
        if (input.rushRepairs) dynamic::spending::accelerate(rep);
        int worn[4];
        for (int c = 0; c < 4; ++c)
            worn[c] = damage::hullDamage(rep.tank[c]);
        deploy::assignHulls(worn, input.crews, input.hull);
        for (int c = 0; c < 4; ++c) {
            int h = input.hull[c];
            const auto& w = rep.tank[h];
            input.repairHours[c] =
                std::max(0, 12 * std::max({int(w.heat[0]), int(w.heat[1]), int(w.heat[2])}) - rep.rest[h]);
        }
    }
    std::copy_n(g_cfg.ammoLoad, 4, input.load.n);
    int style = g_cfg.campaignStyle, zoom = g_cfg.campaignZoom;
    auto action = campaign_ui::draw(input, g_cfg.campaignStyle, g_cfg.campaignZoom);
    if (style != g_cfg.campaignStyle || zoom != g_cfg.campaignZoom) SaveConfig();
    if (!lanCoop && action.reload && action.load.valid()) {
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
        SyncCommandSelection(board);
        if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(0);
        return;
    }
    if (action.recon) {
        // Paid for now, so the purchase stays even if the player backs out.
        dynamic::buyRecon(campaign_ui::selectedMission(slot));
        return;
    }
    if (action.support) {
        if (!lanCoop) CampaignDirectorSetSupport(board.support ^ action.support);
        return;
    }
    if (action.toggleRepairs) {
        if (!lanCoop) g_rushRepairs = !input.rushRepairs;
        return;
    }
    if (action.mission >= 0) {
        if (dynamicMode) {
            dynamic::selectMission(action.mission);
            if (action.mission < dynamic::kMaxMissions && slot.missions[action.mission].valid) {
                int matched = campaign_ui::matchDirectorOffer(board, slot.missions[action.mission]);
                if (matched >= 0) CampaignDirectorSelectOffer(matched);
                if (action.mission != campaign_ui::selectedMission(slot)) {
                    g_rushRepairs = false;
                    CampaignDirectorSetSupport(0);
                    if (matched == board.selectedIdx && board.reqSpent > board.reqBudget)
                        CampaignDirectorApplyRequisitionPreset(0);
                    return;
                }
            }
        } else {
            CampaignDirectorSelectOffer(action.mission % board.offerCount);
        }
    }
    if (action.preset >= 0) CampaignDirectorApplyRequisitionPreset(action.preset);
    if (action.delta) {
        bool allowDelta = true;
        if (lanCoop && action.delta > 0) {
            int unitCost = -1;
            for (int i = 0; i < count; ++i) {
                if (catalog[i].pid == action.pid) {
                    unitCost = catalog[i].cost;
                    break;
                }
            }
            allowDelta = (unitCost > 0) && (board.reqCount < 3) &&
                         (board.reqSpent + unitCost <= board.reqBudget);
        }
        if (allowDelta) CampaignDirectorAdjustRequisitionUnit(action.pid, action.delta);
    }
    if (action.crews && !lanCoop) deploy::request(action.crews);
    if (action.rest) {
        dynamic::restAndRefit(action.rest);
        g_rushRepairs = false;
        CampaignDirectorSetSupport(0);
        SyncCommandSelection(board);
        if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(0);
        return;
    }
    // A simultaneous Enter must not confirm a purchase that hasn't been displayed.
    if (action.preset >= 0 || action.delta) return;
    if (action.accept) {
        if (lanCoop && (!NetLanSessionActive() || !NetLanIsHost())) {
            g_missionModalState = 3;
            return;
        }
        if (lanCoop && (board.reqSpent > board.reqBudget || board.support != 0)) {
            CampaignDirectorSetSupport(0);
            if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(0);
            OverlayShowToast("Task force clamped to included LAN co-op budget. Review and launch again.", 4500);
            return;
        }
        if (dynamicMode) {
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
            } else {
                const int extra = std::max(0, board.reqSpent - board.reqBudget);
                if ((extra || input.rushRepairs || board.support) &&
                    (!built || !dynamic::stageMissionSpending(slot, extra, input.rushRepairs, board.support))) {
                    OverlayShowToast("Unable to confirm task force costs. Review your order.", 4500);
                    return;
                }
            }
        } else if (lanCoop) {
            if (!CampaignDirectorRebuildForSelectedMission()) {
                OverlayShowToast("Unable to build operation for LAN co-op. Review selection or press Back.", 4500);
                return;
            }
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
            ImGui::TextColored(done ? ImVec4(0.45f, 0.95f, 0.58f, 1.0f) : ImVec4(1.0f, 0.86f, 0.45f, 1.0f), "%d  %s%s", i + 1,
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
                if (dynamic::activeMission(am))
                    ImGui::TextColored(ImVec4(0.74f, 0.94f, 0.76f, 1.0f), "Reward:  +%d CP (%s)", am.rewardCp, am.sectorName);
            } else {
                ImGui::TextColored(ImVec4(0.74f, 0.94f, 0.76f, 1.0f), "Reward:  %s", op.rewardNote);
            }
        }
        ImGui::TextDisabled("F12, Campaign & Mods shows this again");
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
                "2D/SW MODE %dx%d | %.0f FPS | Press F12 for Native Menu",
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

static void DrawDisplayWindow() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 44.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430.0f, 485.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("3D / Display Settings", &g_showDisplay)) {
        ImGui::End();
        return;
    }

    bool changed = false;

    if (ImGui::Checkbox("Borderless Fullscreen (Alt+Enter)", &g_cfg.fullscreen)) {
        VideoApplyDisplaySettings();
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("VSync", &g_cfg.vsync)) {
        VideoApplyDisplaySettings();
        changed = true;
    }
    if (ImGui::Checkbox("100 FPS Mode (High-Precision Timer)", &g_cfg.unlock100Fps)) {
        VideoApplyFrameRateCap();
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Replaces M1TP2's 1998 15.6ms GetTickCount + 50 FPS cap with a microsecond QPC timer\n"
                          "and 100 FPS cap (72 FPS with 144Hz VSync, 100 FPS with VSync off / G-Sync).\n"
                          "Simulation speed remains 100%% authentic 1x real-time.");
    }

    const char* aspect3dNames[] = {
        "Smart Hor+ Widescreen (Recommended)",
        "All 3D Hor+ (Inc. GPS Sight)",
        "4:3 Original",
        "Fill Screen (Stretch)"
    };
    if (ImGui::Combo("3D Combat Aspect", &g_cfg.aspectMode, aspect3dNames, 4)) {
        GlideApplySettings();
        changed = true;
    }

    const int mapVals[] = { MAP_ASPECT_AUTO_NATIVE, MAP_ASPECT_16_10, MAP_ASPECT_16_9, MAP_ASPECT_STRETCH };
    const char* mapNames[] = { "Auto Aspect-Native (4:3)", "16:10 Wide (Capped)", "16:9 Wide (Capped)", "Stretch Fill" };
    int mapIdx = 0;
    for (int i = 0; i < 4; ++i) if (mapVals[i] == g_cfg.mapAspectMode) mapIdx = i;
    if (ImGui::Combo("Tactical Map / Planner", &mapIdx, mapNames, 4)) {
        g_cfg.mapAspectMode = mapVals[mapIdx];
        GlideApplySettings();
        changed = true;
    }

    const char* menuNames[] = { "Fill Screen", "4:3 Original", "16:10 Wide", "Crop Zoom" };
    if (ImGui::Combo("2D Menu Aspect", &g_cfg.menuAspectMode, menuNames, 4)) {
        changed = true;
    }

    ImGui::Separator();

    const char* drawNames[] = {
        "2.0 km (Stock 1x LOD)",
        "3.0 km (Extended 2x LOD)",
        "4.0 km (Long 3x LOD)",
        "6.0 km (Max 4x LOD)"
    };
    if (ImGui::Combo("3D Draw Distance / LOD", &g_cfg.drawDistMode, drawNames, 4)) {
        GlideApplySettings();
        changed = true;
    }

    changed |= ImGui::Combo("3D Foliage", &g_cfg.foliageMode, "Off (stock)\0Treelines + Forests\0Rich Countryside\0");
    if (g_cfg.foliageMode) {
        changed |= ImGui::Combo("Tree style", &g_cfg.foliageStyle, "A - Faceted\0B - Retro cutouts\0C - Natural woodland\0");
        changed |= ImGui::Combo("Foliage Density", &g_cfg.foliageDensity, "Low\0Medium\0High\0");
        ImGui::TextDisabled("Dense forests block movement. Thin treelines are crossable in single player.");
        changed |= ImGui::Checkbox("Wind sway", &g_cfg.foliageWind);
        ImGui::SameLine();
        ImGui::TextDisabled("%d plants in view", g_stats.foliageVisible);
    }

    changed |= ImGui::Checkbox("Flash and explosion lighting", &g_cfg.effectLighting);
    changed |= ImGui::Checkbox("Daylight shading and cast shadows", &g_cfg.daylightShadows);
    changed |= ImGui::Checkbox("Ambient occlusion", &g_cfg.ambientOcclusion);
    changed |= ImGui::Checkbox("Burning wreck light", &g_cfg.wreckLighting);
    changed |= ImGui::Checkbox("Weather-dependent sunlight", &g_cfg.weatherLighting);
    changed |= ImGui::Checkbox("Atmospheric haze", &g_cfg.atmosphericHaze);
    changed |= ImGui::Checkbox("Vehicle dust", &g_cfg.vehicleDust);
    changed |= ImGui::Checkbox("M1IP/M1A2 TIS thermal optics & muzzle blind", &g_cfg.realisticThermal);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Authentic green-phosphor TIS FLIR pixelation, scanlines & bloom.\n"
                          "Main-gun muzzle smoke lingers longer and briefly blinds thermal optics.");
    }
    changed |= ImGui::Checkbox("Realistic gunner's sight (GPS / GAS)", &g_cfg.realisticSight);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Gunner's primary sight (F4) as through the real eyepiece:\n"
                          "true optical field (~18 deg at 3x, ~6 deg at 10x), a larger eyepiece circle,\n"
                          "ammo / laser range / ready line instead of the ammo list and turret dial,\n"
                          "and image shading when hull motion or the gun knock your eye off the eyepiece.");
    }
    changed |= ImGui::Combo("Terrain Hills & Valleys (next battle)", &g_cfg.terrainRelief,
                            "Stock (1x flat)\0Enhanced (2x rolling ridges)\0Dramatic (3x hills & valleys)\0");
    changed |= ImGui::Checkbox("World-space terrain detail (farmland & slopes)", &g_cfg.terrainDetail);
    changed |= ImGui::Checkbox("3D powerlines, forest cuts & roadside poles", &g_cfg.worldPowerlines);
    if (g_cfg.worldPowerlines) {
        ImGui::SameLine();
        ImGui::TextDisabled("%d pylons/poles in view", g_stats.infraVisible);
    }
    changed |= ImGui::Checkbox("Smart road spurs & stub cleanup (next battle)", &g_cfg.smartRoads);
    changed |= ImGui::Checkbox("Improved vehicle avoidance (single player)", &g_cfg.betterDriving);

    const char* fogNames[] = {
        "Auto (Match Draw Distance)",
        "Extended 2x",
        "Extended 4x",
        "Off (Clear Horizon)"
    };
    if (ImGui::Combo("3D Fog Distance", &g_cfg.fogMode, fogNames, 4)) {
        changed = true;
    }

    const int msaaVals[] = { 0, 2, 4, 8 };
    const char* msaaLabels[] = { "Off", "2x MSAA", "4x MSAA", "8x MSAA" };
    int msaaIdx = 0;
    for (int i = 0; i < 4; ++i) if (msaaVals[i] == g_cfg.msaaSamples) msaaIdx = i;
    if (ImGui::Combo("3D MSAA Anti-Aliasing", &msaaIdx, msaaLabels, 4)) {
        g_cfg.msaaSamples = std::min(msaaVals[msaaIdx], g_stats.maxMsaa);
        GlideApplySettings();
        changed = true;
    }

    const int afVals[] = { 1, 2, 4, 8, 16 };
    const char* afLabels[] = { "Off (1x)", "2x AF", "4x AF", "8x AF", "16x AF" };
    int afIdx = 0;
    for (int i = 0; i < 5; ++i) if (afVals[i] == g_cfg.anisotropy) afIdx = i;
    if (ImGui::Combo("Anisotropic Filtering", &afIdx, afLabels, 5)) {
        g_cfg.anisotropy = std::min(afVals[afIdx], g_stats.maxAniso);
        GlideApplySettings();
        changed = true;
    }

    if (ImGui::SliderFloat("Night Sky Star Size", &g_cfg.starSize, 0.33f, 2.0f, "%.2fx")) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("1.00x = the original game's proportion (about %.0f px at %d lines).",
                          std::max(1.0f, g_stats.renderH / 480.0f), g_stats.renderH);
    }

    const char* texFiltNames[] = { "Trilinear (Mipmaps)", "Bilinear", "Nearest (Retro)", "Game Default" };
    if (ImGui::Combo("3D Texture Filter", &g_cfg.texFilter3D, texFiltNames, 4)) {
        GlideApplySettings();
        changed = true;
    }

    if (ImGui::Checkbox("2D Menu Bilinear Filter (F11)", &g_cfg.linearFilter2D)) {
        VideoApplyDisplaySettings();
        changed = true;
    }
    if (ImGui::Checkbox("3D Cockpit / HUD Bilinear Filter", &g_cfg.linearFilterLfb)) {
        GlideApplySettings();
        changed = true;
    }
    if (ImGui::SliderFloat("3D Gamma", &g_cfg.gamma, 0.70f, 1.60f, "%.2f")) {
        changed = true;
    }
    if (ImGui::Checkbox("Force Native Glide HD when Direct3D Selected", &g_cfg.forceGlideOnD3D)) {
        changed = true;
    }

    ImGui::Separator();
    if (g_stats.inGlide3D) {
        ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.58f, 1.0f),
            "Active: %s [%s %dx%d] | %.0f FPS",
            GlideGetViewName(g_stats.currentView),
            g_stats.horPlusActive ? "True Hor+" : "4:3",
            g_stats.renderW, g_stats.renderH, g_stats.fps);
    } else {
        ImGui::TextDisabled("Active: 2D Menu Mode | %.0f FPS", g_stats.fps);
    }

    if (changed) SaveConfig();
    ImGui::End();
}

static void DrawAudioWindow() {
    ImGui::SetNextWindowPos(ImVec2(470.0f, 44.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(410.0f, 325.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Audio Mixer", &g_showAudio)) {
        ImGui::End();
        return;
    }

    bool changed = false;
    if (ImGui::Checkbox("Mute All Audio", &g_cfg.audioMute)) {
        changed = true;
    }
    if (ImGui::Checkbox("Enhanced 3D Spatial Audio (Binaural)", &g_cfg.spatialAudio3D)) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("48 kHz 40-voice polyphonic 3D audio engine:\n"
                          "- Binaural ITD + head-shadow + rear pinna cues (front vs back)\n"
                          "- Live listener tracking as you slew the turret\n"
                          "- Inverse-distance rolloff, air absorption & speed of sound (343 m/s)\n"
                          "- Buttoned-up interior armor muffling vs open-hatch terrain echo\n"
                          "Uncheck to fall back to stock 1998 MPSSNDR panning.");
    }
    if (g_cfg.spatialAudio3D) {
        SpatialAudioStats st = SpatialAudioGetStats();
        ImGui::TextDisabled("  %s | %d WAVs | %d active, %d loops, %d in-flight | %s",
                            st.active ? "48 kHz Active" : "Ready",
                            st.loadedWavs, st.activeOneShots, st.activeLoops, st.queuedDelayed,
                            st.buttonedUp ? "Inside Armor" : "Open Air");
    }
    ImGui::Separator();

    auto pctSlider = [&](const char* label, float& v) {
        int pct = std::clamp(static_cast<int>(std::lround(v * 100.0f)), 0, 100);
        if (ImGui::SliderInt(label, &pct, 0, 100, "%d%%")) {
            v = static_cast<float>(pct) / 100.0f;
            changed = true;
        }
    };

    if (g_cfg.audioMute) ImGui::BeginDisabled();
    pctSlider("Master Volume",     g_cfg.audioMasterVol);
    pctSlider("Music (Menu/Map)",  g_cfg.audioMusicVol);
    pctSlider("Weapons & SFX",     g_cfg.audioSfxVol);
    pctSlider("Engines & Tracks",  g_cfg.audioEngineVol);
    pctSlider("Crew Radio / Voice",g_cfg.audioVoiceVol);
    if (g_cfg.audioMute) ImGui::EndDisabled();

    ImGui::Spacing();
    if (ImGui::Button("Reset All to 100%")) {
        g_cfg.audioMute      = false;
        g_cfg.audioMasterVol = 1.0f;
        g_cfg.audioMusicVol  = 1.0f;
        g_cfg.audioSfxVol    = 1.0f;
        g_cfg.audioEngineVol = 1.0f;
        g_cfg.audioVoiceVol  = 1.0f;
        changed = true;
    }

    if (changed) {
        AudioApplySettings();
        SpatialAudioOnSettingsChanged();
        SaveConfig();
    }
    ImGui::End();
}

static void DrawGunneryWindow() {
    ImGui::SetNextWindowPos(ImVec2(470.0f, 44.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Gunnery & Fire Control (FCS)", &g_showGunnery)) {
        ImGui::End();
        return;
    }

    bool changed = false;

    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Gunner Sight Mouse Precision (GPS / GAS)");
    const char* mouseModes[] = {
        "Precision Stick (No 10x Deadzone - Recommended)",
        "Direct Raw Mouse (1:1 Aim, M1A2 Slew Cap)",
        "Stock 1998 Virtual Stick"
    };
    if (ImGui::Combo("Gunner Mouse Mode", &g_cfg.gunnerMouseMode, mouseModes, 3)) {
        changed = true;
    }
    if (g_cfg.gunnerMouseMode != GUNNER_STOCK_1998) {
        if (ImGui::SliderFloat("Mouse Sensitivity", &g_cfg.gunnerMouseSens, 0.25f, 3.00f, "%.2fx")) {
            changed = true;
        }
    }
    if (g_cfg.gunnerMouseMode == GUNNER_PRECISION_STICK) {
        ImGui::TextWrapped("Replaces M1TP2's 640x480 quantization and integer /8 deadzone with sub-pixel smooth tracking for crisp long-range aiming in 10x zoom.");
    } else if (g_cfg.gunnerMouseMode == GUNNER_DIRECT_RAW) {
        ImGui::TextWrapped("Uses raw SDL mouse deltas for direct 1:1 aiming when left-clicked into GPS/GAS sight (right-click releases). Capped to authentic M1A2 turret slew speed.");
    }

    if (ImGui::Checkbox("Disable Joystick / Gamepad Input", &g_cfg.disableJoystick)) {
        JoystickSDLOnConfigChanged();
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("When unchecked, uses the SDL3 Joystick/HOTAS backend configured in the Launcher\n(works with any USB stick/HOTAS/gamepad regardless of WinMM slot).");
    }
    if (!g_cfg.disableJoystick) {
        ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f), "Active Stick: %s", JoystickSDLGetActiveName());
        int dzPct = std::clamp(static_cast<int>(std::lround(g_cfg.joyDeadzone * 100.0f)), 0, 35);
        if (ImGui::SliderInt("Stick Deadzone", &dzPct, 0, 35, "%d%%")) {
            g_cfg.joyDeadzone = static_cast<float>(dzPct) / 100.0f;
            changed = true;
        }
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Ballistic Dynamic Lead Computer (90-deg Broadside Fix)");
    const char* leadModes[] = {
        "Smooth FCS (0.45s Avg + 35 m/s Clamp - Recommended)",
        "Manual Aim (Disable Hidden Auto-Lead)",
        "Stock 1998 (Unclamped Single-Frame Lead)"
    };
    if (ImGui::Combo("Ballistic Lead FCS", &g_cfg.ballisticLeadMode, leadModes, 3)) {
        changed = true;
    }
    ImGui::TextWrapped("Fixes M1TP2's single-frame turret-rate lead spike that throws rounds 40-60m forward when tracking sideways while driving.");

    ImGui::Separator();
    GunneryTelemetry gt;
    GunneryGetTelemetry(gt);
    if (ImGui::Checkbox("Keep Round Loaded After AI Gunner Fires", &g_cfg.keepAmmoAfterAiFire)) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("While you are out of the gunner/TC sights (F2/F3/F7/F8...), the AI gunner fires your main gun.\n"
                          "Stock 1998 code then leaves the ammo grayed out, forcing a fresh 4-6 s load when you return.\n"
                          "With this on, the gun stays loaded (AI's ammo choice) and is ready after the normal reload.");
    }
    ImGui::Text("Rounds kept after AI shots this session: %u", gt.ammoKeptCount);

    changed |= ImGui::Checkbox("Allow spotting through treeline gaps", &g_cfg.treelineSpotting);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Dense woods always block sight and shells.\n"
                          "When off (recommended with 3D foliage), thin treelines block spotting and AI fire control.\n"
                          "Shells already in flight still punch through thin treelines.");
    }
    changed |= ImGui::Checkbox("Enhanced damage (single player, next battle)", &g_cfg.enhancedDamage);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Angled armor, local ERA wear, crew risk, fires, evacuation and ammunition cook-offs.");
    if (ImGui::Checkbox("Realistic Combat AI & Ballistics (single player)", &g_cfg.realisticCombatAI)) {
        CombatAIApplyTables();
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Fixes 1998 AI weapon-selection fallback (stops OPFOR MBTs/BMP-3s from firing 12.7mm MG\n"
                          "at tanks), adds 30/70 ATGM/sabot MBT doctrine, realistic 125mm penetration retention\n"
                          "(hull-down M1A2 turret stays strong), 2-shot helo bursts, and armor deflection feedback.");
    }
    if (ImGui::Checkbox("Show Lakes & Ponds on 2D Tactical Map", &g_cfg.showMapLakes)) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Fixes a 1998 map-renderer omission where water tiles (terrain == 7, ponds/lakes)\n"
                          "were never drawn on the 2D tactical map, leaving hidden water hazards.");
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.50f, 0.92f, 0.65f, 1.0f), "Live FCS Telemetry");
    ImGui::Text("Sight Control: %s  |  Zoom: %s",
                gt.sightActive ? "ACTIVE (Captured)" : "Idle",
                gt.zoom10x ? "10x" : "3x");
    ImGui::Text("Turret Slew:   %+.2f deg/s  (Smooth FCS: %+.2f deg/s)",
                gt.instOmegaDegS, gt.smoothOmegaDegS);
    ImGui::Text("Tank Speed:    %.1f m/s (%.0f km/h)", gt.tankSpeedMps, gt.tankSpeedMps * 3.6f);
    ImGui::Text("Last Shot:     Range %.0fm | FCS Lead %+.1f m/s (Stock would be %+.1f m/s)",
                gt.lastLasedRangeM, gt.lastLeadMps, gt.lastStockLeadMps);

    if (changed) SaveConfig();
    ImGui::End();
}

static void DrawCampaignModsWindow() {
    ImGui::SetNextWindowPos(ImVec2(470.0f, 420.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(430.0f, 250.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Campaign & Mods VFS", &g_showCampaign)) {
        ImGui::End();
        return;
    }

    bool changed = false;
    ImGui::TextColored(ImVec4(0.55f, 0.94f, 0.68f, 1.0f), "Dynamic Campaign Engine");
    changed |= ImGui::Checkbox("Individual campaign crews (next battle)", &g_cfg.individualCrew);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Use each crewman's rating and decorations. Survivors earn extra practice for their work.");
    if (ImGui::Checkbox("Fix 1998 AI-Front /10 Bug (0x42A395)", &g_cfg.fixCampaignFrontBug)) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Fixes the 1998 /10 permille bug at 0x42A395 AND softens stock's Day 1-2 (+50)\nOPFOR opening blitz & (+20/+10) retreat snowball so allied fronts don't all collapse at 100%% win rate.");
    }
    if (ImGui::Checkbox("Show Campaign Intel HUD (Map & Briefing Sidebar)", &g_cfg.campaignIntelHud)) {
        changed = true;
    }
    {
        const char* modes[] = {"Original (1998 Stock)", "Enhanced (Director v2)", "Dynamic Campaign (Beta)"};
        if (ImGui::Combo("Campaign Mode", &g_cfg.campaignMode, modes, 3)) {
            g_cfg.enhancedCampaignMissions = (g_cfg.campaignMode != CAMPAIGN_ORIGINAL);
            changed = true;
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Original: stock 1998 battles.\nEnhanced: Campaign Director v2 (default).\nDynamic: persistent formations drive enemy platoons, sectors, Rest & Refit, and enemy AI.");
    }
    if (g_cfg.enhancedCampaignMissions) {
        if (ImGui::Checkbox("Interactive Ops Tasking Board (Pre-Battle Mission Choice)", &g_cfg.interactiveOpsBoard)) {
            changed = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Displays 3-4 selectable Easy/Medium/Hard operations on the Pre-Battle Briefing screen\nwith live IADS (Air Support) & enemy logistics state.");
        }
    }
    if (ImGui::Checkbox("Expanded Towns & Villages (Street Grids + Dense Urban)", &g_cfg.expandedTowns)) {
        changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Replaces sparse 1998 TOWN 1/2/3 clusters with larger towns (~220-550m), paved street grids,\n"
                          "multi-story blocks, industrial edges, and shoreline/forest terrain safety (next battle).");
    }
    DirectorOpInfo curOp{};
    CampaignDirectorGetOp(curOp);
    if (curOp.active) {
        ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.42f, 1.0f), "Op [%s]: %s", curOp.posture, curOp.title);
        if (curOp.landmark[0]) ImGui::Text("Landmark: %s  |  Grid: %d %d", curOp.landmark, curOp.objGridX, curOp.objGridZ);
        if (curOp.hvts[0])     ImGui::TextWrapped("Targets: %s", curOp.hvts);
        if (curOp.allies[0])   ImGui::Text("Allies: %s", curOp.allies);
        ImGui::TextWrapped("%s", curOp.summary);
        if (g_stats.inGlide3D && curOp.opKind > 0 && ImGui::SmallButton("Flash Op Brief Banner")) {
            g_opToastUntilMs = SDL_GetTicks() + 10000;
        }
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.55f, 0.94f, 0.68f, 1.0f), "Native Modding VFS (mods/ folder)");
    if (ImGui::Checkbox("Enable mods/ VFS Override Loader", &g_cfg.enableMods)) {
        VfsModReload();
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload Mods")) {
        VfsModReload();
        SetStatusMsg("Reloaded mods/ VFS");
    }
    ImGui::Text("Active Mods: %d  |  Override Files: %d  |  Unit JSON Overrides: %d",
                g_stats.activeMods, g_stats.modFiles, g_stats.unitOverrides);
    ImGui::TextDisabled("Live VFS Hits This Session: %d", g_stats.vfsHits);
    if (ImGui::Button("Open mods/ Folder in Explorer")) {
        CreateDirectoryA("mods", nullptr);
        ShellExecuteA(nullptr, "open", "mods", nullptr, nullptr, SW_SHOWNORMAL);
    }

    if (changed) SaveConfig();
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
        ImGui::Text("TANKS:   Shift+F1..F4 = Jump to Tank #1..#4 | F9/F10 = Prev/Next Vehicle (Shift = Platoon)");
        ImGui::Text("GUNNERY: 1=Sabot 2=HEAT 3=MPAT 4=STAFF 5=Coax | Space=Lase | Enter/LMB=Fire | T=Thermal | Z=10x X=3x");
        ImGui::Text("DRIVE:   Arrows=Drive | A=AutoDrive | S=Stop | C/V/B=Speed | G=Gun->Hull | Shift+G=Hull->Gun");
        ImGui::Text("PLATOON: F=Fire at Will | H=Hold Fire | Shift+W/L/C/V=Wedge/Line/Col/Vee | Bksp=Smoke Gren | /=Smoke Gen");
    }

    ImGui::End();
}

static void DrawCoopSeatBoard(const NetLanStatus& st, bool compact) {
    auto adv = NetLanGetAdvert();
    if (adv.hasCampaign) {
        ImGui::TextColored(ImVec4(0.92f, 0.84f, 0.48f, 1.0f), "%s · %s · Day %u %02u:00 · W/L %u/%u",
                           netproto::CampaignModeLabel(adv.campaignMode),
                           adv.world[0] ? adv.world : "Theater",
                           unsigned(adv.day), unsigned(adv.hour), unsigned(adv.wins), unsigned(adv.losses));
    } else {
        ImGui::TextColored(ImVec4(0.92f, 0.84f, 0.48f, 1.0f), "%s Co-op  ·  %s",
                           netproto::CampaignModeLabel(adv.campaignMode),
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
                if (!st.isHost && i >= 1 && !st.locked) {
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
        ImGui::TextDisabled("F12 = chat  |  Insert = overlay");
    }
    ImGui::End();
}

static void DrawNetWindow() {
    ImGui::SetNextWindowPos(ImVec2(560.0f, 515.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(470.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("LAN Multiplayer", &g_showNet)) {
        ImGui::End();
        return;
    }
    NetLanStatus st;
    NetLanGetStatus(st);
    if (!st.active) {
        ImGui::TextDisabled("No session. Main Menu -> Multiplayer -> any connection type -> HOST / JOIN.");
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
    ImGui::TextDisabled("Settings (apply to the next session; LAN transport/sync need a restart)");
    if (ImGui::Checkbox("Native LAN multiplayer (replaces DirectPlay)", &g_cfg.lanMultiplayer)) SaveConfig();
    if (ImGui::Checkbox("Overhead player name tags in 3D", &g_cfg.lanPlayerTags)) SaveConfig();
    if (ImGui::InputTextWithHint("Username (host & guest)", "Leave empty for game.cfg name",
                                 g_cfg.netPlayerName, sizeof(g_cfg.netPlayerName))) SaveConfig();
    if (ImGui::InputInt("Port (TCP + UDP)", &g_cfg.netPort)) {
        if (g_cfg.netPort < 1024) g_cfg.netPort = 1024;
        if (g_cfg.netPort > 65535) g_cfg.netPort = 65535;
        SaveConfig();
    }
    if (ImGui::InputText("Extra host addresses", g_cfg.netJoinAddress, sizeof(g_cfg.netJoinAddress))) SaveConfig();
    ImGui::TextDisabled("e.g. 10.0.0.5, 192.168.2.20:47710  (VPN / other subnets)");
    if (ImGui::SliderInt("Vehicle sync interval (s)", &g_cfg.netSyncInterval, 0, 8,
                         g_cfg.netSyncInterval == 0 ? "stock 8-16 s" : "%d s")) SaveConfig();
    ImGui::TextDisabled("F12 = lobby chat while in a session; Insert opens this overlay.");
    ImGui::End();
}

static void DrawDebugWindow() {
    ImGui::SetNextWindowPos(ImVec2(24.0f, 515.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(520.0f, 420.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Stats & Diagnostics", &g_showDebug)) {
        ImGui::End();
        return;
    }

    if (ImGui::Checkbox("Show Top-Left FPS / Renderer Stats Pill", &g_cfg.showStatsHud)) {
        SaveConfig();
    }
    ImGui::Separator();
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
    if (ImGui::Checkbox("Reserve 48 Slots for Shells/Missiles/Vehicles", &g_cfg.reservePoolForShells)) {
        SaveConfig();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("M1TP2 has only 512 world-object slots. In heavy fights smoke/dust puffs fill them and\n"
                          "new shells silently fail to spawn (no tracer, no hit). With this on, cosmetic effects\n"
                          "stop at 464 so gameplay objects always get a slot.");
    }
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
    ImGui::TextDisabled("Details are written to m1tp2_recomp.log ([DIAG] lines).");

    ImGui::Separator();
    RadioStats rs;
    RadioGetStats(rs);
    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.34f, 1.0f), "Platoon Radio Calls");
    if (ImGui::Checkbox("Friendly Units Use the Radio", &g_cfg.radioChatter)) {
        SaveConfig();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Other friendly tanks report on the platoon net using radio lines the game shipped but\n"
                          "never used: CONTACT / SPOTREP, SHELLREP, CASREP, \"taking heavy fire\",\n"
                          "\"cease fire, you just shot a friendly\" and \"FRAGO received, wilco\" after your orders.\n"
                          "Calls wait until the crew and radio are quiet.");
    }
    if (ImGui::Checkbox("Show Radio Subtitles (last 5 calls, top-left)", &g_cfg.radioSubtitles)) {
        SaveConfig();
    }
    ImGui::Text("Calls this mission: %u  |  Dropped (radio busy): %u  |  Waiting: %u",
                rs.callsSent, rs.callsDropped, rs.queued);
    ImGui::Text("Last: %s", rs.lastCall[0] ? rs.lastCall : "-");
    if (ImGui::Button("Test Radio Call")) RadioRequestTestCall();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("A platoon mate sends a SPOTREP: \"<you> six, <callsign> <number>, SPOTREP, enemy armor ...\"");
    }
    ImGui::SameLine();
    if (ImGui::Button("List Platoons in Log")) RadioRequestUnitDump();
    ImGui::TextDisabled("Every call is logged to m1tp2_recomp.log ([RADIO] lines).");
    ImGui::End();
}

} // namespace

void OverlayInit(SDL_Window* window, SDL_GLContext glCtx) {
    if (g_inited || !window || !glCtx) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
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
        if (!g_prevInGlide3D && battleOp.active && battleOp.opKind > 0) {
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
    bool showHvtPill = g_stats.inGlide3D && hvtStatus.active && hvtStatus.total > 0;

    RadioSubtitle anySub[1];
    bool showRadioSubs = g_cfg.radioSubtitles && g_stats.inGlide3D && RadioGetSubtitles(anySub, 1) > 0;

    float quickToastAlpha = 0.0f;
    if (g_quickToastUntilMs > 0 && g_quickToastText[0]) {
        uint64_t nowMs = SDL_GetTicks();
        if (nowMs < g_quickToastUntilMs) {
            uint64_t rem = g_quickToastUntilMs - nowMs;
            quickToastAlpha = (rem < 450) ? (static_cast<float>(rem) / 450.0f) : 1.0f;
        }
    }

    bool showHitFx = g_stats.inGlide3D && HitFeedbackHasVisuals();
    bool showSight = RealisticSightActive();
    bool showUpdateModal = (g_updateModalState == 1);
    bool showCoopTags = coop::hasLabels();
    bool showCoopStrip = NetLanSessionActive() && !g_stats.inGlide3D && !showMissionModal &&
                         !showUpdateModal && !g_open && !campaign_worker::active();

    if (!g_open && !damage::warning() && !range::active() && !g_cfg.showStatsHud && !showCampHud && !showMissionModal && !showUpdateModal && !showSvcGuide && !showRadioSubs &&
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
    }
    if (showHitFx) {
        HitFeedbackDrawOverlay(winW, winH);
    }
    if (showUpdateModal) {
        dynamic::DynamicCampaignSlot slot{};
        if (dynamic::current(slot) && slot.worldInitialized) {
            dynamic::LastBattleReport rep{};
            bool hasRep = dynamic::lastReport(rep);
            const char* wname = (board.world[0]) ? board.world : "poland";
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
                if (ImGui::MenuItem("Launch War College (DSG)")) {
                    ShellExecuteA(nullptr, "open", "m1tp2_native.exe", "--war-college", nullptr, SW_SHOWNORMAL);
                    SetStatusMsg("Launching War College...");
                }
                if (ImGui::MenuItem("Open Official Manual (PDF)")) {
                    OpenExternalFile("M1_Tank_Platoon_II_Manual.pdf", "Official Manual PDF");
                }
                if (ImGui::MenuItem("Open v1.2 Patch Notes")) {
                    OpenExternalFile("M1TP2Readme.txt", "v1.2 Patch Notes");
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Show Launcher on Startup", nullptr, &g_cfg.showLauncherOnStartup)) {
                    SaveConfig();
                }
                if (ImGui::MenuItem("Skip Intro Videos on Launch", nullptr, &g_cfg.skipIntro)) {
                    SaveConfig();
                }
                if (ImGui::MenuItem("Save Settings Now (m1tp2_recomp.ini)")) {
                    SaveConfig();
                    SetStatusMsg("Saved m1tp2_recomp.ini!");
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

            ImGui::MenuItem("3D / Display",    nullptr, &g_showDisplay);
            ImGui::MenuItem("Audio Mixer",     nullptr, &g_showAudio);
            ImGui::MenuItem("Gunnery & FCS",   nullptr, &g_showGunnery);
            ImGui::MenuItem("Campaign & Mods", nullptr, &g_showCampaign);
            if (CampaignIsActive() && !NetLanSessionActive()) ImGui::MenuItem("Crew",nullptr,&g_showCrew);
            range::menuItem();
            ImGui::MenuItem("Quick Keys",      nullptr, &g_showKeys);
            ImGui::MenuItem("Stats / Debug",   nullptr, &g_showDebug);
            ImGui::MenuItem("LAN Multiplayer", nullptr, &g_showNet);
            if (ImGui::MenuItem("Screenshot")) {
                VideoRequestScreenshotToClipboard();
            }

            ImGui::Separator();
            if (!g_statusBanner.empty() && SDL_GetTicks() < g_statusUntilMs) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", g_statusBanner.c_str());
            } else {
                ImGui::TextDisabled("[PrtScr] Screenshot | [F11] 2D Filter | [Alt+Enter] Fullscreen | [F12 / Esc] Close");
            }
            ImGui::EndMainMenuBar();
        }

        if (g_showDisplay)  DrawDisplayWindow();
        if (g_showAudio)    DrawAudioWindow();
        if (g_showGunnery)  DrawGunneryWindow();
        if (g_showCampaign) DrawCampaignModsWindow();
        if (g_showCrew && CampaignIsActive() && !NetLanSessionActive()) {
            ImGui::SetNextWindowSize({std::min(640.f,winW-24.f),std::min(420.f,winH-50.f)},ImGuiCond_Appearing);
            if (ImGui::Begin("Platoon crews",&g_showCrew)) {
                dynamic::draw();
                deploy::draw();
                crew::draw(CampaignRoster());
            }
            ImGui::End();
        }
        if (g_showKeys)     DrawQuickKeysWindow(winW, winH);
        if (g_showDebug)    DrawDebugWindow();
        if (g_showNet)      DrawNetWindow();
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
        if (board.reqSpent > board.reqBudget) CampaignDirectorApplyRequisitionPreset(0);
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
    if (enteredLan && !NetLanIsHost()) return false;
    if (campaign_worker::active()) { dynamic::markReportShown(); return true; } // headless tests don't block on interactive update modal
    dynamic::DynamicCampaignSlot slot{};
    if (!dynamic::current(slot) || !slot.worldInitialized) return false;

    campaign_ui::reset();
    g_updateModalState = 1;
    ImGui::GetIO().MouseDrawCursor = true;
    SDL_HideCursor();

    using GameShutdownFn = int(__cdecl*)();
    using CrtExitFn      = void(__cdecl*)(int);

    bool sessionLost = false;
    while (g_updateModalState == 1) {
        NetLanPump();
        if (enteredLan && (!NetLanSessionActive() || !NetLanIsHost())) {
            sessionLost = true;
            break;
        }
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
    dynamic::markReportShown();
    return true;
}

} // namespace m1
