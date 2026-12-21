#pragma once
#include "launcher_data.h"
#include "launcher_gl3d.h"
#include "campaign_history.h"
#include <windows.h>
#include <shellapi.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace launcher {
inline constexpr ImVec4 sand{0.95f, 0.81f, 0.51f, 1.0f};
inline constexpr ImVec4 ink{0.79f, 0.84f, 0.76f, 1.0f};
inline constexpr ImVec4 bluCol{0.48f, 0.80f, 1.00f, 1.0f};
inline constexpr ImVec4 redCol{1.00f, 0.56f, 0.46f, 1.0f};
inline constexpr ImVec4 okCol{0.46f, 0.88f, 0.56f, 1.0f};
inline constexpr ImVec4 warnCol{0.96f, 0.76f, 0.34f, 1.0f};

inline void Banner(unsigned texture, ImVec2 size) {
    auto* draw = ImGui::GetWindowDrawList();
    auto p = ImGui::GetWindowPos();
    ImVec2 end(p.x + size.x, p.y + size.y);
    if (texture) {
        float span = 0.667f * size.y / size.x;
        draw->AddImage(texture, p, end, {0, 0.5f - span}, {1, 0.5f + span});
    }
    auto dark = IM_COL32(13, 21, 18, 247), shade = IM_COL32(13, 21, 18, 65);
    draw->AddRectFilledMultiColor(p, end, dark, shade, shade, dark);
    draw->AddRectFilledMultiColor(p, end, 0, 0, dark, dark);
}

// Qualitative armor / protection helpers (no raw HP/mm numbers shown to the player)
inline const char* ArmorTierLabel(int ke, int ce) {
    int eff = std::max(ke, ce / 2);
    if (eff >= 600) return "Composite Heavy";
    if (eff >= 350) return "Heavy Armor";
    if (eff >= 150) return "Medium Armor";
    if (eff >= 65)  return "Light Armor";
    if (eff >= 25)  return "Thin Armor";
    return "Soft-Skinned";
}

inline float ArmorTierBar(int ke, int ce) {
    int eff = std::max(ke, ce / 2);
    // Smooth logarithmic-style curve mapping 5..950 into 0.06..1.0
    float v = std::log2(float(std::max(eff, 5)) / 5.0f + 1.0f) / std::log2(950.0f / 5.0f + 1.0f);
    return std::clamp(v, 0.06f, 1.0f);
}

inline ImU32 ArmorBarCol(float frac) {
    if (frac >= 0.78f) return IM_COL32(238, 198, 108, 235);
    if (frac >= 0.55f) return IM_COL32(108, 194, 134, 235);
    if (frac >= 0.34f) return IM_COL32(118, 178, 216, 235);
    return IM_COL32(182, 118, 104, 225);
}

inline const char* KillDifficultyLabel(const Entry& e, const ArmorProfile* ap) {
    if (!ap) return "Unknown";
    int front = std::max(ap->zones[0].ke, ap->zones[3].ke);
    if (front >= 600 && e.brewupPct <= 50) return "Very Hard";
    if (front >= 350 || ap->maxEraCe() >= 40) return "Hard";
    if (front >= 90) return "Moderate";
    if (front >= 35) return "Light";
    return "Fragile";
}

inline const char* SurvivabilityLabel(unsigned brewupPct) {
    if (brewupPct <= 45) return "High (compartmentalized)";
    if (brewupPct <= 60) return "Moderate";
    if (brewupPct <= 85) return "Low (high brew-up risk)";
    return "Critical (catastrophic)";
}

inline const char* EraLabel(const ArmorProfile* ap) {
    if (!ap || !ap->hasEra()) return "None";
    if (ap->maxKeDefeat() >= 40) return "Heavy ERA (Kontakt-5 class)";
    if (ap->maxEraCe() >= 30)    return "Reactive Armor (Kontakt-1 class)";
    return "Light Reactive";
}

inline bool ContainsICase(const std::string& hay, const char* needle) {
    if (!needle || !needle[0]) return true;
    size_t nlen = std::strlen(needle);
    return std::search(hay.begin(), hay.end(), needle, needle + nlen,
        [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != hay.end();
}

// Evaluate relative effectiveness (0..1) of a weapon against a reference target armor zone
inline float RelativeEffAgainst(const WeaponEntry& w, int keArmor, int ceArmor, int heArmor,
                                int keDefeatPct, int eraCePct, int eraTdmPct) {
    float best = 0.0f;
    // KE channel (use mid-range penetration average)
    if (w.keClose > 0) {
        float pen = 0.65f * float(w.keClose) + 0.35f * float(w.keFar);
        float ratio = pen / float(keArmor + 1);
        ratio *= (1.0f - 0.55f * float(keDefeatPct) / 100.0f);
        best = std::max(best, ratio);
    }
    // CE / HEAT channel
    if (w.cePen > 0) {
        float ratio = float(w.cePen) / float(ceArmor + 1);
        if (w.cePen < 2000) {
            int era = w.tandem ? eraTdmPct : eraCePct;
            ratio *= (1.0f - 0.65f * float(era) / 100.0f);
        }
        best = std::max(best, ratio);
    }
    // Blast / HE channel
    if (w.blast > 0) {
        float ratio = float(w.blast) / float(heArmor + 1);
        best = std::max(best, ratio * 0.9f);
    }
    // Map ratio (0..1.4+) cleanly onto 0..1 bar
    return std::clamp(best / 1.25f, 0.0f, 1.0f);
}

inline const char* EffBandWord(float v) {
    if (v >= 0.82f) return "Decisive";
    if (v >= 0.62f) return "Effective";
    if (v >= 0.38f) return "Marginal";
    if (v >= 0.16f) return "Weak";
    return "Ineffective";
}

struct ModItem {
    std::string folder;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    int fileCount = 0;
    bool enabled = true;
};

struct Desk {
    bool open = false;
    int  tab  = 0;        // 0=Tactical Reference, 1=Campaign Report, 2=Mod Manager
    std::string gameDir;
    std::vector<ModItem> mods;
    std::string modStatus;

    // Tactical Reference state (FreeFalcon 6 style)
    int topTab = 0;       // 0=Ground, 1=Aircraft, 2=Weapons & Shells, 3=Damage Model
    int side = 0;         // 0=All, 1=BLUFOR, 2=OPFOR
    int subFilter = 0;    // Context-sensitive bottom bar sub-category
    bool showVariants = false;
    char query[64]{};

    int selUnitId = 0;    // Selected Entry.id
    int selWeaponId = 22; // Selected WeaponEntry.id (default 120mm APFSDS)

    // 3D viewport state
    float yaw = 2.42f;
    float pitch = 0.28f;
    float zoom = 1.0f;
    float rotorAngle = 0.0f;
    bool autoSpin = true;
    int renderMode = 0;   // 0=In-Game Textured, 1=Shaded, 2=FLIR Thermal, 3=Wireframe
    int cachedMeshUnitId = -1;
    Mesh3dz cachedMesh;
    Gl3dRenderer gl3d;

    GameDb db;
    m1::History history;

    static int countModFiles(const std::string& dir) {
        int total = 0;
        WIN32_FIND_DATAA fd{};
        HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            const char* n = fd.cFileName;
            if (std::strcmp(n, ".") == 0 || std::strcmp(n, "..") == 0) continue;
            std::string full = dir + "\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                total += countModFiles(full);
            } else {
                if (_stricmp(n, "mod.txt") != 0 && _stricmp(n, "readme.txt") != 0 && _stricmp(n, "readme_mods.txt") != 0)
                    ++total;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        return total;
    }

    static void parseModTxt(const std::string& modDir, ModItem& m) {
        m.name = m.folder;
        FILE* f = std::fopen((modDir + "\\mod.txt").c_str(), "r");
        if (!f) return;
        char line[512];
        while (std::fgets(line, sizeof line, f)) {
            char* eq = std::strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            auto trim = [](char* s) {
                while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
                size_t l = std::strlen(s);
                while (l && (s[l-1] == ' ' || s[l-1] == '\t' || s[l-1] == '\r' || s[l-1] == '\n')) s[--l] = 0;
                return std::string(s);
            };
            std::string k = trim(line), v = trim(eq + 1);
            if (_stricmp(k.c_str(), "name") == 0 && !v.empty()) m.name = v;
            else if (_stricmp(k.c_str(), "version") == 0) m.version = v;
            else if (_stricmp(k.c_str(), "author") == 0) m.author = v;
            else if (_stricmp(k.c_str(), "description") == 0) m.description = v;
        }
        std::fclose(f);
    }

    void refreshMods() {
        mods.clear();
        if (gameDir.empty()) return;
        std::string modsRoot = gameDir + "\\mods";
        std::vector<std::string> discovered;
        WIN32_FIND_DATAA fd{};
        HANDLE h = FindFirstFileA((modsRoot + "\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                const char* n = fd.cFileName;
                if (n[0] == '.' || n[0] == '_') continue;
                discovered.emplace_back(n);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        std::sort(discovered.begin(), discovered.end(), [](const std::string& a, const std::string& b) {
            if (_stricmp(a.c_str(), "override") == 0) return false;
            if (_stricmp(b.c_str(), "override") == 0) return true;
            return _stricmp(a.c_str(), b.c_str()) < 0;
        });

        // Read mods\loadorder.txt if present
        bool hasLoadOrder = false;
        std::vector<std::string> orderList;
        if (FILE* f = std::fopen((modsRoot + "\\loadorder.txt").c_str(), "r")) {
            hasLoadOrder = true;
            char line[260];
            while (std::fgets(line, sizeof line, f)) {
                char* p = line;
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
                if (*p == 0 || *p == '#' || *p == ';') continue;
                size_t l = std::strlen(p);
                while (l && (p[l-1] == ' ' || p[l-1] == '\t' || p[l-1] == '\r' || p[l-1] == '\n')) p[--l] = 0;
                if (l > 0) orderList.emplace_back(p);
            }
            std::fclose(f);
        }

        auto makeItem = [&](const std::string& folder, bool en) {
            ModItem m;
            m.folder = folder;
            m.enabled = en;
            std::string full = modsRoot + "\\" + folder;
            parseModTxt(full, m);
            m.fileCount = countModFiles(full);
            return m;
        };

        if (hasLoadOrder) {
            // Enabled mods first in loadorder.txt order
            for (const auto& nm : orderList) {
                auto it = std::find_if(discovered.begin(), discovered.end(),
                                       [&](const std::string& d) { return _stricmp(d.c_str(), nm.c_str()) == 0; });
                if (it != discovered.end()) {
                    mods.push_back(makeItem(*it, true));
                    discovered.erase(it);
                }
            }
            // Remaining discovered mods shown unchecked below
            for (const auto& rem : discovered) {
                mods.push_back(makeItem(rem, false));
            }
        } else {
            for (const auto& nm : discovered) {
                mods.push_back(makeItem(nm, true));
            }
        }
    }

    void saveLoadOrder() {
        if (gameDir.empty()) return;
        std::string modsRoot = gameDir + "\\mods";
        CreateDirectoryA(modsRoot.c_str(), nullptr);
        FILE* f = std::fopen((modsRoot + "\\loadorder.txt").c_str(), "w");
        if (!f) { modStatus = "Failed to save mods\\loadorder.txt"; return; }
        std::fprintf(f, "# Managed by M1TP2 Native Launcher Mod Manager\n");
        std::fprintf(f, "# Later entries override earlier entries. Unchecked mods are omitted.\n");
        int active = 0;
        for (const auto& m : mods) {
            if (m.enabled) {
                std::fprintf(f, "%s\n", m.folder.c_str());
                ++active;
            }
        }
        std::fclose(f);
        char buf[96];
        std::snprintf(buf, sizeof buf, "Saved mods\\loadorder.txt (%d active mod%s)", active, active == 1 ? "" : "s");
        modStatus = buf;
    }

    int activeModCount() const {
        int n = 0;
        for (const auto& m : mods) if (m.enabled) ++n;
        return n;
    }

    void load(const std::string& dir) {
        gameDir = dir;
        db = LoadGameDb(dir);
        history = m1::History::read((dir + "\\" + m1::reportName).c_str());
        cachedMeshUnitId = -1;
        cachedMesh = {};
        if (!db.roster.empty()) selUnitId = int(db.roster[0].id);
        if (db.weapons.size() > 22) selWeaponId = 22;
        refreshMods();
    }

    void shutdown() {
        gl3d.shutdown();
    }

    const Entry* findUnit(int id) const {
        for (const auto& e : db.roster) if (int(e.id) == id) return &e;
        return nullptr;
    }

    void ensureMesh(const Entry& e) {
        if (cachedMeshUnitId == int(e.id)) return;
        cachedMeshUnitId = int(e.id);
        cachedMesh = db.loadUnitMesh(e);
        gl3d.uploadMesh(cachedMesh);
        yaw = 2.42f;
        pitch = (e.kind == Ground) ? 0.28f : 0.22f;
        zoom = 1.0f;
    }

    void draw3dViewer(const Entry& e, float w, float h, float s, unsigned fallbackTex) {
        ensureMesh(e);
        ImGui::BeginChild("##Tac3DView", {w, h}, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImVec2 p0 = ImGui::GetWindowPos();
        ImVec2 sz = ImGui::GetWindowSize();
        ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
        auto* dl = ImGui::GetWindowDrawList();

        // Background: dark tactical radar/FLIR backdrop
        ImU32 bgTop = (renderMode == 2) ? IM_COL32(7, 19, 12, 255) : IM_COL32(10, 15, 14, 255);
        ImU32 bgBot = (renderMode == 2) ? IM_COL32(12, 32, 19, 255) : IM_COL32(16, 23, 20, 255);
        dl->AddRectFilledMultiColor(p0, p1, bgTop, bgTop, bgBot, bgBot);

        if (!cachedMesh.valid() && fallbackTex) {
            Banner(fallbackTex, sz);
        }

        // Interactive drag area (below header controls)
        float topBarH = 30.0f * s;
        ImVec2 vp0(p0.x + 6.0f * s, p0.y + topBarH);
        ImVec2 vp1(p1.x - 6.0f * s, p1.y - 26.0f * s);
        float vpW = std::max(40.0f, vp1.x - vp0.x);
        float vpH = std::max(40.0f, vp1.y - vp0.y);

        ImGui::SetCursorPos({6.0f * s, topBarH});
        ImGui::InvisibleButton("##Orbit3D", {vpW, vpH});
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            yaw += d.x * 0.012f;
            pitch = std::clamp(pitch + d.y * 0.010f, -0.45f, 1.25f);
            autoSpin = false;
        }
        if (ImGui::IsItemHovered()) {
            float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f) zoom = std::clamp(zoom * (1.0f + wheel * 0.12f), 0.55f, 2.2f);
        }
        float dt = ImGui::GetIO().DeltaTime;
        if (autoSpin) {
            yaw += dt * 0.42f;
            if (yaw > 6.283185f) yaw -= 6.283185f;
        }
        rotorAngle += dt * 4.5f;
        if (rotorAngle > 6.283185f) rotorAngle -= 6.283185f;

        if (cachedMesh.valid()) {
            // Preserve the exact viewport aspect ratio (never clamp width/height independently).
            const float fboScale = std::min({1.25f, 1536.f / std::max(1.f, vpW), 1024.f / std::max(1.f, vpH)});
            const int fboW = std::max(64, int(std::lround(vpW * fboScale)));
            const int fboH = std::max(64, int(std::lround(vpH * fboScale)));
            int effectiveMode = (renderMode == 0 && !cachedMesh.hasTextures) ? 1 : renderMode;
            GLuint tex = gl3d.render(fboW, fboH, yaw, pitch, zoom, rotorAngle,
                                     effectiveMode, e.kind == Ground, e.blue);
            if (tex) {
                // Flip V (0,1 -> 1,0) because OpenGL FBO origin is bottom-left
                dl->AddImage(static_cast<ImTextureID>(static_cast<uintptr_t>(tex)),
                             vp0, vp1, {0.0f, 1.0f}, {1.0f, 0.0f});
            }
        } else {
            ImGui::SetCursorPos({16.0f * s, h * 0.45f});
            ImGui::TextDisabled("3D model unavailable (Game\\3dz.cat not present in folder).");
        }

        // Corner brackets (military sight framing drawn over the 3D render)
        ImU32 frameCol = (renderMode == 2) ? IM_COL32(82, 224, 128, 130) : IM_COL32(198, 174, 112, 115);
        float br = 14.0f * s;
        dl->AddLine({vp0.x, vp0.y}, {vp0.x + br, vp0.y}, frameCol, 1.5f);
        dl->AddLine({vp0.x, vp0.y}, {vp0.x, vp0.y + br}, frameCol, 1.5f);
        dl->AddLine({vp1.x, vp0.y}, {vp1.x - br, vp0.y}, frameCol, 1.5f);
        dl->AddLine({vp1.x, vp0.y}, {vp1.x, vp0.y + br}, frameCol, 1.5f);
        dl->AddLine({vp0.x, vp1.y}, {vp0.x + br, vp1.y}, frameCol, 1.5f);
        dl->AddLine({vp0.x, vp1.y}, {vp0.x, vp1.y - br}, frameCol, 1.5f);
        dl->AddLine({vp1.x, vp1.y}, {vp1.x - br, vp1.y}, frameCol, 1.5f);
        dl->AddLine({vp1.x, vp1.y}, {vp1.x, vp1.y - br}, frameCol, 1.5f);

        // Top overlay bar inside viewport: Unit title + view mode toggles
        ImGui::SetCursorPos({10.0f * s, 5.0f * s});
        ImGui::TextColored(e.blue ? bluCol : redCol, "%s", e.blue ? "BLUFOR" : "OPFOR");
        ImGui::SameLine();
        ImGui::TextColored(sand, "/  %s", e.name.c_str());

        float ctrlW = 312.0f * s;
        ImGui::SetCursorPos({std::max(180.0f * s, w - ctrlW - 8.0f * s), 4.0f * s});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.0f * s, 2.0f * s});
        const char* modes[] = {"In-Game", "Shaded", "FLIR", "Wire"};
        for (int m = 0; m < 4; ++m) {
            if (m > 0) ImGui::SameLine(0, 3.0f * s);
            bool act = (renderMode == m);
            if (act) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.28f, 0.36f, 0.24f, 1.0f));
            if (ImGui::SmallButton(modes[m])) renderMode = m;
            if (act) ImGui::PopStyleColor();
        }
        ImGui::SameLine(0, 6.0f * s);
        if (autoSpin) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.28f, 0.36f, 0.24f, 1.0f));
        if (ImGui::SmallButton("Spin")) autoSpin = !autoSpin;
        if (autoSpin) ImGui::PopStyleColor();
        ImGui::SameLine(0, 3.0f * s);
        if (ImGui::SmallButton("Reset")) { yaw = 2.42f; pitch = (e.kind == Ground) ? 0.28f : 0.22f; zoom = 1.0f; autoSpin = true; }
        ImGui::PopStyleVar();

        // Bottom caption inside viewport
        ImGui::SetCursorPos({10.0f * s, h - 22.0f * s});
        if (cachedMesh.valid()) {
            ImGui::TextDisabled("Drag to orbit  /  Scroll to zoom  /  3D Mesh: %s%s%s (%d parts, %d polys)",
                                e.hull3dz.c_str(),
                                e.turret3dz.empty() ? "" : " + ", e.turret3dz.c_str(),
                                int(cachedMesh.parts.size()), cachedMesh.totalPolys);
        } else {
            ImGui::TextDisabled("Stock ID %02u  /  %s", e.id, e.roleLabel());
        }

        ImGui::EndChild();
    }

    void drawArmorBar(const char* label, int ke, int ce, float barW, float s) {
        float frac = ArmorTierBar(ke, ce);
        ImGui::TextUnformatted(label);
        ImGui::SameLine(92.0f * s);
        ImVec2 p = ImGui::GetCursorScreenPos();
        auto* dl = ImGui::GetWindowDrawList();
        float bh = 13.0f * s;
        dl->AddRectFilled(p, {p.x + barW, p.y + bh}, IM_COL32(28, 36, 31, 255), 2.0f);
        dl->AddRectFilled(p, {p.x + barW * frac, p.y + bh}, ArmorBarCol(frac), 2.0f);
        dl->AddRect(p, {p.x + barW, p.y + bh}, IM_COL32(72, 86, 74, 210), 2.0f);
        ImGui::Dummy({barW + 6.0f * s, bh});
        ImGui::SameLine();
        ImGui::TextColored(ink, "%s", ArmorTierLabel(ke, ce));
    }

    void drawUnitNotes(const Entry& e, const ArmorProfile* ap, float w, float h, float s) {
        ImGui::BeginChild("##TacNotes", {w, h}, ImGuiChildFlags_Borders);
        ImGui::TextColored(sand, "TACTICAL ASSESSMENT   /   %s", e.roleLabel());
        ImGui::Separator();

        // Build concise, factual tactical briefing strictly from verified game data
        std::string note;
        if (e.kind == Ground) {
            if (e.role == 1) {
                note = std::string(e.name) + " is a " + (e.blue ? "BLUFOR" : "OPFOR") +
                       " Main Battle Tank (" + std::to_string(e.mph) + " mph max). ";
                if (ap && ap->zones[3].ke >= 600) {
                    note += "Heavy composite front armor resists direct shaped-charge (HEAT/ATGM) fire very strongly; "
                            "only high-velocity Sabot at closer ranges, flanking shots, or top-attack rounds reliably defeat it. ";
                } else if (ap && ap->hasEra()) {
                    note += "Equipped with " + std::string(EraLabel(ap)) +
                            " on the front and flanks, giving a strong chance to defeat single-stage HEAT and non-tandem ATGMs";
                    if (ap->maxKeDefeat() >= 40)
                        note += " as well as deflecting a significant share of kinetic hits";
                    note += ". Prefer Sabot, tandem ATGMs, top-attack (STAFF/Javelin), or rear/flank engagements. ";
                } else if (ap) {
                    note += "Conventional steel tank armor without ERA - frontal turret resists light cannons and autocannons, "
                            "but modern 120mm Sabot, HEAT, and ATGMs penetrate reliably. ";
                }
                if (e.brewupPct <= 45)
                    note += "Compartmentalized ammo storage keeps catastrophic brew-up chance relatively low on a single penetration.";
                else if (e.brewupPct >= 80)
                    note += "Autoloader/hull ammo stowage gives a very high catastrophic kill chance once armor is penetrated.";
            } else if (e.role == 6 || e.role == 11) {
                note = std::string(e.name) + " is an armored " + e.roleLabel() + " (" + std::to_string(e.mph) +
                       " mph max). Protected against small arms and light fragmentation, but vulnerable to tank main guns, "
                       "heavy autocannon AP, and anti-tank missiles from all aspects.";
                bool hasAtgm = false;
                for (const auto& ls : e.loadout) {
                    if (const auto* w = db.findWeapon(ls.weaponId))
                        if (w->guidance > 0 && w->cePen >= 300) hasAtgm = true;
                }
                if (hasAtgm)
                    note += " High priority target: carries long-range guided ATGMs capable of threatening main battle tanks.";
            } else if (e.role == 31 || e.role == 56 || e.role == 66) {
                note = std::string(e.name) + " is an air-defense platform protecting nearby ground formations from attack helicopters "
                       "and close air support. Lightly armored - engage with HEAT/MPAT, autocannon, or artillery before committing air assets.";
            } else if (e.role == 26) {
                note = std::string(e.name) + " is a dedicated Tank Destroyer carrying long-range guided anti-tank missiles. "
                       "Soft-skinned or lightly armored - neutralize rapidly with HEAT, MPAT, or coax before it launches.";
            } else if (e.role == 41 || e.role == 46) {
                note = std::string(e.name) + " provides indirect fire support. Thin armor and high secondary explosion risk "
                       "make it fragile once spotted; HEAT or HE rounds destroy it cleanly.";
            } else {
                note = std::string(e.name) + " serves as a " + e.roleLabel() + ". Light or soft-skinned protection; "
                       "save Sabot rounds and use HEAT, MPAT, or machine-gun/autocannon fire.";
            }
        } else if (e.kind == Rotary) {
            note = std::string(e.name) + " is a " + (e.blue ? "BLUFOR" : "OPFOR") + " " + e.roleLabel() +
                   " (~" + std::to_string(e.mph) + " mph). ";
            if (e.role == 71)
                note += "Armored cockpit resists light coax hits, but SAMs, autocannons, and air-bursting 120mm MPAT rounds are lethal. "
                        "Carries guided anti-armor missiles and rockets that threaten entire platoons.";
            else
                note += "Lightly protected airframe vulnerable to air-defense guns, SAMs, and heavy machine guns.";
        } else {
            note = std::string(e.name) + " is a " + (e.blue ? "BLUFOR" : "OPFOR") + " " + e.roleLabel() +
                   " (~" + std::to_string(e.mph) + " mph). High-speed air asset; requires dedicated SAM or radar-guided AAA coverage to counter.";
        }

        ImGui::TextWrapped("%s", note.c_str());

        if (ap) {
            ImGui::Spacing();
            ImGui::TextColored(ink, "Vulnerability tip:");
            ImGui::SameLine();
            if (ap->zones[3].ke >= 350) {
                ImGui::TextWrapped("Roof and rear armor are far thinner than the frontal arc (%s roof vs %s turret front).",
                                   ArmorTierLabel(ap->zones[6].ke, ap->zones[6].ce),
                                   ArmorTierLabel(ap->zones[3].ke, ap->zones[3].ce));
            } else {
                ImGui::TextWrapped("No heavy composite arc; HEAT, MPAT, or autocannon AP rounds conserve kinetic Sabot.");
            }
        }
        ImGui::EndChild();
    }

    void drawWeaponRightPane(const WeaponEntry& w, float width, float height, float s) {
        ImGui::BeginGroup();
        float topH = height * 0.58f;
        float botH = std::max(100.0f * s, height - topH - 8.0f * s);

        // Top panel: Relative Effectiveness vs Target Classes (qualitative bars, no raw mm)
        ImGui::BeginChild("##WepEffPanel", {width, topH}, ImGuiChildFlags_Borders);
        ImGui::TextColored(sand, "RELATIVE EFFECTIVENESS   /   %s", w.name.c_str());
        ImGui::SameLine();
        if (w.usedBlue && w.usedRed) ImGui::TextColored(ink, "  (BLUFOR & OPFOR)");
        else if (w.usedBlue)         ImGui::TextColored(bluCol, "  (BLUFOR)");
        else if (w.usedRed)          ImGui::TextColored(redCol, "  (OPFOR)");
        ImGui::Separator();

        // Reference targets pulled from real ArmorTable:
        // 0=M1A2 front (AC0 Z3), T-80U front w/ ERA (AC13 Z3), T-72M1 front (AC15 Z3),
        // MBT Side/Top (AC13 Z6 if top-attack else AC15 Z1), IFV/APC (AC1 Z0), Soft/Inf (AC3 Z0)
        auto getZ = [&](unsigned ac, int z) -> ArmorZone {
            const auto* ap = db.findArmor(ac);
            return ap ? ap->zones[size_t(z)] : ArmorZone{100, 100, 70, 0, 0, 0, 0};
        };
        auto zM1  = getZ(0,  w.attackProfile ? 6 : 3);
        auto zT80 = getZ(13, w.attackProfile ? 6 : 3);
        auto zT72 = getZ(15, w.attackProfile ? 6 : 3);
        auto zFlk = getZ(15, 1);
        auto zIfv = getZ(1,  w.attackProfile ? 6 : 0);
        auto zSft = getZ(3,  0);

        struct TargetRow { const char* label; ArmorZone z; bool areaBlast; };
        TargetRow rows[] = {
            {"Western MBT Front (Abrams / Leo 2)", zM1,  false},
            {"ERA MBT Front (T-80U / T-90E)",      zT80, false},
            {"Standard MBT Front (T-72M1)",        zT72, false},
            {"MBT Flank / Rear / Roof",            zFlk, false},
            {"IFV & APC Armor (Bradley / BMP)",    zIfv, false},
            {"Infantry & Area Blast Effect",       zSft, true},
        };

        float barW = std::clamp(width * 0.34f, 120.0f * s, 260.0f * s);
        for (const auto& tr : rows) {
            float eff = tr.areaBlast
                ? std::clamp((float(w.blast) / 100.0f) * std::clamp(float(w.blastRadiusM) / 18.0f, 0.12f, 1.15f), 0.0f, 1.0f)
                : RelativeEffAgainst(w, tr.z.ke, tr.z.ce, tr.z.he,
                                     tr.z.keDefeatPct, tr.z.eraCePct, tr.z.eraTandemPct);
            ImGui::Text("%-34s", tr.label);
            ImGui::SameLine(240.0f * s);
            ImVec2 p = ImGui::GetCursorScreenPos();
            auto* dl = ImGui::GetWindowDrawList();
            float bh = 14.0f * s;
            dl->AddRectFilled(p, {p.x + barW, p.y + bh}, IM_COL32(28, 36, 31, 255), 2.0f);
            ImU32 col = eff >= 0.80f ? IM_COL32(94, 212, 128, 240)
                      : eff >= 0.50f ? IM_COL32(236, 194, 96, 240)
                      : eff >= 0.25f ? IM_COL32(226, 134, 82, 235)
                                     : IM_COL32(150, 74, 68, 215);
            if (eff > 0.01f) dl->AddRectFilled(p, {p.x + barW * eff, p.y + bh}, col, 2.0f);
            dl->AddRect(p, {p.x + barW, p.y + bh}, IM_COL32(72, 86, 74, 210), 2.0f);
            ImGui::Dummy({barW + 8.0f * s, bh});
            ImGui::SameLine();
            ImGui::TextColored(ink, "%s", EffBandWord(eff));
        }

        // Relative comparison against baseline HE / Sabot
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextColored(sand, "RELATIVE COMPARISON");
        if (w.keClose > 0 && w.cePen == 0) {
            float vsHeat = float(w.keClose) / 475.0f;
            float vsHe   = float(w.keClose) / 100.0f;
            if (w.keClose >= 500) {
                ImGui::TextWrapped("Kinetic armor-piercer: roughly %.1fx the close-range armor penetration of a standard "
                                   "120/125mm HEAT shell (and ~%.0fx HE/Frag) against heavy tank fronts, though penetration "
                                   "tapers over distance and splash radius is minimal.", vsHeat, vsHe);
            } else {
                ImGui::TextWrapped("Light kinetic armor-piercer: effective against IFVs, APCs, and thin flanks/rears, "
                                   "with minimal blast splash. Cannot pierce heavy MBT frontal armor.");
            }
        } else if (w.attackProfile != 0 && w.cePen >= 150) {
            ImGui::TextWrapped("Top-attack / lofted trajectory automatically strikes roof armor (zone 6), which is "
                               "roughly 5x-9x thinner than MBT frontal armor - defeating heavy tanks without needing extreme raw penetration.");
        } else if (w.cePen >= 600) {
            ImGui::TextWrapped("Heavy anti-tank missile: constant armor penetration regardless of range (no kinetic dropoff). %s",
                               w.tandem ? "Tandem warhead roughly halves enemy ERA defeat probability."
                                        : "Single-stage warhead can be disrupted by heavy ERA on T-80U / T-90E.");
        } else if (w.cePen >= 250) {
            ImGui::TextWrapped("Multi-purpose shaped-charge / HEAT round: maintains steady armor penetration at all ranges "
                               "plus substantial blast radius (~%dm) against light vehicles, ATGM teams, and helicopters.", w.blastRadiusM);
        } else if (w.cePen == 0 && w.blast > 0) {
            ImGui::TextWrapped("Obscurant / smoke munition: creates a wide visual/thermal screen (~%dm) rather than armor damage.", w.blastRadiusM);
        } else {
            ImGui::TextWrapped("High-explosive / fragmentation munition: relies on blast radius (~%dm) and concussion against "
                               "infantry, soft trucks, radar sites, and thin-skinned targets rather than heavy armor penetration.", w.blastRadiusM);
        }
        ImGui::EndChild();

        ImGui::Spacing();

        // Bottom panel: Platforms carrying this weapon (BLUFOR vs OPFOR, clickable!)
        ImGui::BeginChild("##WepPlatforms", {width, botH}, ImGuiChildFlags_Borders);
        ImGui::TextColored(sand, "CARRIED BY   (CLICK ANY VEHICLE TO INSPECT)");
        ImGui::Separator();

        float colW = (ImGui::GetContentRegionAvail().x - 12.0f * s) * 0.5f;
        ImGui::BeginChild("##WepBluList", {colW, std::max(40.0f * s, ImGui::GetContentRegionAvail().y)}, ImGuiChildFlags_None);
        ImGui::TextColored(bluCol, "BLUFOR PLATFORMS");
        int nBlu = 0;
        for (const auto& e : db.roster) {
            if (!e.blue || e.variant) continue;
            for (const auto& ls : e.loadout) {
                if (ls.weaponId == w.id) {
                    char buf[96];
                    if (ls.ammo > 0) std::snprintf(buf, sizeof buf, "%s  (%d rds)##wb_%u", e.name.c_str(), ls.ammo, e.id);
                    else std::snprintf(buf, sizeof buf, "%s  (aux)##wb_%u", e.name.c_str(), e.id);
                    if (ImGui::Selectable(buf, false)) {
                        selUnitId = int(e.id);
                        topTab = (e.kind == Ground) ? 0 : 1;
                        subFilter = 0;
                    }
                    ++nBlu;
                    break;
                }
            }
        }
        if (!nBlu) ImGui::TextDisabled("None (OPFOR / infantry / off-map only)");
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##WepRedList", {colW, std::max(40.0f * s, ImGui::GetContentRegionAvail().y)}, ImGuiChildFlags_None);
        ImGui::TextColored(redCol, "OPFOR PLATFORMS");
        int nRed = 0;
        for (const auto& e : db.roster) {
            if (e.blue || e.variant) continue;
            for (const auto& ls : e.loadout) {
                if (ls.weaponId == w.id) {
                    char buf[96];
                    if (ls.ammo > 0) std::snprintf(buf, sizeof buf, "%s  (%d rds)##wr_%u", e.name.c_str(), ls.ammo, e.id);
                    else std::snprintf(buf, sizeof buf, "%s  (aux)##wr_%u", e.name.c_str(), e.id);
                    if (ImGui::Selectable(buf, false)) {
                        selUnitId = int(e.id);
                        topTab = (e.kind == Ground) ? 0 : 1;
                        subFilter = 0;
                    }
                    ++nRed;
                    break;
                }
            }
        }
        if (!nRed) ImGui::TextDisabled("None (BLUFOR / infantry / off-map only)");
        ImGui::EndChild();

        ImGui::EndChild();
        ImGui::EndGroup();
    }

    void drawDamageGuide(float width, float height, float s) {
        auto bulletWrap = [](const char* text) {
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextWrapped("%s", text);
        };
        ImGui::BeginChild("##DamageGuide", {width, height}, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        float colW = (ImGui::GetContentRegionAvail().x - 16.0f * s) * 0.5f;
        float colH = std::max(120.0f * s, ImGui::GetContentRegionAvail().y);

        ImGui::BeginChild("##DmgLeft", {colW, colH}, ImGuiChildFlags_None);
        ImGui::TextColored(sand, "HOW HEALTH, ARMOR & SHELLS WORK IN M1TP2");
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextColored(okCol, "1. No Hit-Point Bar - Penetration vs. Armor");
        ImGui::TextWrapped("%s", "Vehicles in M1 Tank Platoon II do not have a traditional RPG health bar. "
                           "Every vehicle chassis has 7 separate armor zones: Hull Front, Hull Side, Hull Rear, "
                           "Turret Front, Turret Side, Turret Rear, and Top/Roof. Each zone has independent ratings "
                           "against Kinetic (KE), Chemical/Shaped-Charge (CE), and Blast/HE.");
        ImGui::Spacing();
        ImGui::TextColored(okCol, "2. Three Damage Channels");
        bulletWrap("Kinetic (Sabot / AP): Extreme armor defeat at close/medium range, but penetration drops linearly with distance.");
        bulletWrap("Chemical (HEAT / ATGM / MPAT / STAFF): Flat armor penetration at any range, but checked against Explosive Reactive Armor (ERA).");
        bulletWrap("High-Explosive (HE / Frag / Artillery): Scales down from blast center over its blast radius - deadly to soft targets, squads, and optics.");
        ImGui::Spacing();
        ImGui::TextColored(okCol, "3. Hit Outcome Thresholds");
        bulletWrap("Below 80% of armor: Deflected / non-penetration (glancing hit, minimal effect).");
        bulletWrap("81% - 100% of armor: Partial penetration - cripples subsystems (tracks/mobility, turret drive, gun, fire control, or crew) without instant destruction.");
        bulletWrap("Over 100% of armor: Full penetration - damages zone subsystems AND rolls the vehicle's catastrophic brew-up chance.");
        ImGui::Spacing();
        ImGui::TextColored(okCol, "4. Why Some Tanks Survive More Hits");
        ImGui::TextWrapped("%s", "Even after full penetration, Western MBTs (M1A2, Challenger II, Leopard 2A5) have a much lower "
                           "catastrophic kill probability (~40% per penetrating hit) than Russian MBTs (~80-85%), modeling "
                           "blowout ammo panels vs. hull carousel stowage. Conversely, T-80U and T-90E rely on Kontakt-5 ERA "
                           "to stop HEAT, non-tandem missiles, and even deflect a fraction of incoming Sabot hits.");
        ImGui::EndChild();

        ImGui::SameLine(0, 16.0f * s);

        ImGui::BeginChild("##DmgRight", {colW, colH}, ImGuiChildFlags_None);
        ImGui::TextColored(sand, "QUICK SHELL & MUNITION DOCTRINE");
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::BeginTable("##ShellGuideTbl", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_SizingStretchProp, {0, 260.0f * s})) {
            ImGui::TableSetupColumn("Round / Type", 0, 1.80f);
            ImGui::TableSetupColumn("MBT Front", 0, 1.10f);
            ImGui::TableSetupColumn("IFV / APC", 0, 0.85f);
            ImGui::TableSetupColumn("Soft / Inf", 0, 0.80f);
            ImGui::TableSetupColumn("Notes", 0, 2.05f);
            ImGui::TableHeadersRow();

            struct Row { const char *a, *b, *c, *d, *e; };
            Row rows[] = {
                {"120mm Sabot (APFSDS)", "Best (~2x)",      "Overkill",  "Poor",      "Primary anti-MBT; range falloff"},
                {"120mm HEAT",           "Moderate",        "Decisive",  "Strong",    "No range drop; wide blast; ERA weakens"},
                {"120mm MPAT",           "Weak",            "Decisive",  "Best",      "Proximity fuze kills helos & ATGM teams"},
                {"120mm STAFF",          "Top-Attack!",     "Decisive",  "Weak",      "Fires over hull-down; hits thin roof (>1km)"},
                {"Tandem ATGM",          "Strong",          "Decisive",  "Strong",    "TOW/Javelin/Hellfire halve ERA defense"},
                {"25/30mm AP",           "No (flank only)", "Effective", "Weak",      "IFV/helo gun; shreds BMPs & light armor"},
                {"HE / Frag / Arty",     "Tracks/Optics",   "Moderate",  "Decisive",  "Massive blast radius; indirect roof hits"},
            };
            for (const auto& r : rows) {
                ImGui::TableNextRow(0, 30.0f * s);
                ImGui::TableNextColumn(); ImGui::TextColored(sand, "%s", r.a);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(r.b);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(r.c);
                ImGui::TableNextColumn(); ImGui::TextUnformatted(r.d);
                ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.e);
            }
            ImGui::EndTable();
        }

        ImGui::Spacing();
        ImGui::TextColored(sand, "FIELD GUNNERY TIPS");
        bulletWrap("Use 1 (Sabot) for enemy tanks; switch to 2 (HEAT) or 3 (MPAT) for BMPs, BTRs, trucks, and helicopters.");
        bulletWrap("Use 4 (STAFF) against hull-down or Kontakt-5 protected T-80U/T-90E beyond 1,000m - it strikes the thin turret roof.");
        bulletWrap("Always keep your frontal arc toward enemy tanks: M1A2 turret front is over 8x stronger than its rear.");
        ImGui::EndChild();

        ImGui::EndChild();
    }

    void reference(float width, float s, unsigned fallbackTex) {
        if (!db.valid()) {
            ImGui::TextWrapped("Tactical Reference unavailable. Open the launcher beside a supported M1TP2 v1.2 executable.");
            return;
        }

        // --- TOP BAR (FreeFalcon 6 style: Category Tabs + Side Filter + Search) ---
        const char* topTabs[] = {"GROUND VEHICLES", "AIRCRAFT", "WEAPONS & SHELLS", "DAMAGE MODEL"};
        for (int t = 0; t < 4; ++t) {
            if (t > 0) ImGui::SameLine(0, 4.0f * s);
            bool active = (topTab == t);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.36f, 0.23f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, sand);
            }
            if (ImGui::Button(topTabs[t], {146.0f * s, 28.0f * s})) {
                if (topTab != t) { topTab = t; subFilter = 0; }
            }
            if (active) ImGui::PopStyleColor(2);
        }

        if (topTab < 3) {
            ImGui::SameLine(0, 12.0f * s);
            ImGui::PushID("tac_side");
            const char* sideLabels[] = {"ALL", "BLUFOR", "OPFOR"};
            for (int si = 0; si < 3; ++si) {
                if (si > 0) ImGui::SameLine(0, 3.0f * s);
                bool act = (side == si);
                if (act) ImGui::PushStyleColor(ImGuiCol_Button, si == 1 ? ImVec4(0.16f, 0.30f, 0.44f, 1.0f)
                                                               : si == 2 ? ImVec4(0.42f, 0.20f, 0.18f, 1.0f)
                                                                         : ImVec4(0.28f, 0.34f, 0.22f, 1.0f));
                if (ImGui::Button(sideLabels[si], {64.0f * s, 28.0f * s})) side = si;
                if (act) ImGui::PopStyleColor();
            }
            ImGui::PopID();
            ImGui::SameLine(0, 8.0f * s);
            float availX = ImGui::GetContentRegionAvail().x;
            ImGui::SetNextItemWidth(std::max(100.0f * s, availX - 56.0f * s));
            ImGui::InputTextWithHint("##find", "Filter...", query, sizeof query);
            ImGui::SameLine(0, 4.0f * s);
            if (ImGui::Button("Clr", {48.0f * s, 28.0f * s})) { query[0] = 0; side = 0; subFilter = 0; }
        }

        // --- SUB-CATEGORY BAR (directly below parent category tabs) ---
        if (topTab < 3) {
            ImGui::PushID("tac_sub");
            auto drawSubBar = [&](const char* const* labels, int count) {
                for (int i = 0; i < count; ++i) {
                    if (i > 0) ImGui::SameLine(0, 4.0f * s);
                    bool act = (subFilter == i);
                    if (act) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.36f, 0.23f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, sand);
                    }
                    if (ImGui::Button(labels[i], {0, 24.0f * s})) subFilter = i;
                    if (act) ImGui::PopStyleColor(2);
                }
            };
            if (topTab == 0) {
                static const char* const subs[] = {"ALL", "MBT", "IFV", "APC", "RECON / TD", "AIR DEF", "ARTILLERY", "SUPPORT"};
                drawSubBar(subs, 8);
            } else if (topTab == 1) {
                static const char* const subs[] = {"ALL AIRCRAFT", "ATTACK HELOS", "RECON / UTILITY HELOS", "FIXED WING / UAV"};
                drawSubBar(subs, 4);
            } else {
                static const char* const subs[] = {"ALL MUNITIONS", "TANK GUNS", "AUTOCANNON / MG", "ATGM / ROCKETS", "SAM", "ARTY / AIR"};
                drawSubBar(subs, 6);
            }
            ImGui::PopID();
        }

        ImGui::Spacing();
        const float bodyH = std::max(260.0f * s, ImGui::GetContentRegionAvail().y - 4.0f * s);

        if (topTab == 3) {
            drawDamageGuide(width - 16.0f * s, bodyH, s);
            return;
        }

        const float leftW = std::clamp((width - 24.0f * s) * 0.365f, 290.0f * s, 410.0f * s);
        const float rightW = std::max(280.0f * s, (width - 24.0f * s) - leftW - 10.0f * s);

        // ==================== GROUND VEHICLES & AIRCRAFT TABS ====================
        if (topTab == 0 || topTab == 1) {
            std::vector<const Entry*> filtered;
            for (const auto& e : db.roster) {
                if (e.variant && !showVariants) continue;
                if (topTab == 0 && e.kind != Ground) continue;
                if (topTab == 1 && e.kind == Ground) continue;
                if (side == 1 && !e.blue) continue;
                if (side == 2 && e.blue) continue;
                if (subFilter > 0) {
                    if (topTab == 0 && e.groundSubGroup() != subFilter) continue;
                    if (topTab == 1 && e.airSubGroup() != subFilter) continue;
                }
                if (!ContainsICase(e.name, query) && !ContainsICase(e.roleLabel(), query)) continue;
                filtered.push_back(&e);
            }

            // Ensure valid selection inside filtered list
            const Entry* cur = nullptr;
            for (const auto* p : filtered) if (int(p->id) == selUnitId) { cur = p; break; }
            if (!cur && !filtered.empty()) { cur = filtered[0]; selUnitId = int(cur->id); }

            // LEFT PANE: Selector List + FreeFalcon-style Specifications Tree
            ImGui::BeginChild("##TacLeft", {leftW, bodyH}, ImGuiChildFlags_Borders);
            float listH = std::clamp(bodyH * 0.36f, 125.0f * s, 210.0f * s);
            ImGui::TextColored(sand, "%s  (%d)", topTab == 0 ? "VEHICLES" : "AIRCRAFT", int(filtered.size()));
            ImGui::BeginChild("##UnitList", {0, listH}, ImGuiChildFlags_Borders);
            for (const auto* e : filtered) {
                bool sel = (cur == e);
                ImGui::PushStyleColor(ImGuiCol_Text, e->blue ? bluCol : redCol);
                char lbl[128];
                std::snprintf(lbl, sizeof lbl, "[%s]  %s##u_%u", e->blue ? "BLU" : "OPF", e->name.c_str(), e->id);
                if (ImGui::Selectable(lbl, sel)) selUnitId = int(e->id);
                ImGui::PopStyleColor();
            }
            if (filtered.empty()) ImGui::TextDisabled("No matching entries.");
            ImGui::EndChild();

            ImGui::Spacing();
            if (cur) {
                const ArmorProfile* ap = db.findArmor(cur->armorClass);
                ImGui::BeginChild("##UnitSpecs", {0, std::max(80.0f * s, ImGui::GetContentRegionAvail().y)}, ImGuiChildFlags_None);
                if (ImGui::CollapsingHeader("General Information", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Side:       "); ImGui::SameLine();
                    ImGui::TextColored(cur->blue ? bluCol : redCol, "%s", cur->blue ? "BLUFOR" : "OPFOR");
                    ImGui::Text("Role:       %s", cur->roleLabel());
                    ImGui::Text("Category:   %s", cur->category());
                    if (cur->mph) ImGui::Text("Max Speed:  ~%u mph", cur->mph);
                    else          ImGui::Text("Max Speed:  Stationary");
                }
                if (ap && ImGui::CollapsingHeader("Protection & Survivability", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Kill Difficulty: "); ImGui::SameLine();
                    ImGui::TextColored(sand, "%s", KillDifficultyLabel(*cur, ap));
                    ImGui::Text("ERA Armor:       "); ImGui::SameLine();
                    ImGui::TextColored(ap->hasEra() ? warnCol : ink, "%s", EraLabel(ap));
                    ImGui::Text("Post-Pen Surv.:  %s", SurvivabilityLabel(cur->brewupPct));
                    ImGui::Spacing();
                    float bw = std::clamp(leftW * 0.22f, 64.0f * s, 94.0f * s);
                    if (cur->kind == Ground) {
                        drawArmorBar("Turret Front", ap->zones[3].ke, ap->zones[3].ce, bw, s);
                        drawArmorBar("Hull Front",   ap->zones[0].ke, ap->zones[0].ce, bw, s);
                        drawArmorBar("Sides",        ap->zones[1].ke, ap->zones[1].ce, bw, s);
                        drawArmorBar("Rear",         ap->zones[2].ke, ap->zones[2].ce, bw, s);
                        drawArmorBar("Roof / Top",   ap->zones[6].ke, ap->zones[6].ce, bw, s);
                    } else {
                        drawArmorBar("Airframe",     ap->zones[0].ke, ap->zones[0].ce, bw, s);
                        drawArmorBar("Blast Res.",   ap->zones[0].he, ap->zones[0].he, bw, s);
                    }
                }
                if (ImGui::CollapsingHeader("Armament & Shells", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (cur->loadout.empty()) {
                        ImGui::TextDisabled("Unarmed / Support platform");
                    } else {
                        ImGui::TextDisabled("Click any weapon to inspect in Weapons & Shells:");
                        for (size_t i = 0; i < cur->loadout.size(); ++i) {
                            const auto& ls = cur->loadout[i];
                            const auto* w = db.findWeapon(ls.weaponId);
                            if (!w) continue;
                            char buf[128];
                            if (ls.ammo > 0)
                                std::snprintf(buf, sizeof buf, " %-15s  %4d rds  [%s]##w_%zu",
                                              w->name.c_str(), ls.ammo, w->warheadLabel(), i);
                            else
                                std::snprintf(buf, sizeof buf, " %-15s   aux    [%s]##w_%zu",
                                              w->name.c_str(), w->warheadLabel(), i);
                            if (ImGui::Selectable(buf, false)) {
                                selWeaponId = int(w->id);
                                topTab = 2;
                                subFilter = 0;
                            }
                        }
                    }
                }
                ImGui::EndChild();
            }
            ImGui::EndChild();

            // RIGHT PANE: Top = Interactive 3D Viewer, Bottom = Tactical Briefing
            ImGui::SameLine(0, 10.0f * s);
            ImGui::BeginGroup();
            if (cur) {
                float viewH = bodyH * 0.62f;
                float noteH = std::max(90.0f * s, bodyH - viewH - 8.0f * s);
                draw3dViewer(*cur, rightW, viewH, s, fallbackTex);
                ImGui::Spacing();
                drawUnitNotes(*cur, db.findArmor(cur->armorClass), rightW, noteH, s);
            } else {
                ImGui::BeginChild("##EmptyRight", {rightW, bodyH}, ImGuiChildFlags_Borders);
                ImGui::TextDisabled("Select an entry on the left to inspect its 3D model and specifications.");
                ImGui::EndChild();
            }
            ImGui::EndGroup();
        }
        // ==================== WEAPONS & SHELLS TAB ====================
        else if (topTab == 2) {
            std::vector<const WeaponEntry*> filtered;
            for (const auto& w : db.weapons) {
                if (side == 1 && !w.usedBlue) continue;
                if (side == 2 && !w.usedRed) continue;
                if (subFilter > 0 && int(w.group()) != (subFilter - 1)) continue;
                if (!ContainsICase(w.name, query) && !ContainsICase(w.warheadLabel(), query) &&
                    !ContainsICase(w.groupLabel(), query)) continue;
                filtered.push_back(&w);
            }
            const WeaponEntry* curW = nullptr;
            for (const auto* w : filtered) if (int(w->id) == selWeaponId) { curW = w; break; }
            if (!curW && !filtered.empty()) { curW = filtered[0]; selWeaponId = int(curW->id); }

            // LEFT PANE: Munition selector + Specs
            ImGui::BeginChild("##WepLeft", {leftW, bodyH}, ImGuiChildFlags_Borders);
            float listH = std::clamp(bodyH * 0.44f, 145.0f * s, 250.0f * s);
            ImGui::TextColored(sand, "WEAPONS & SHELLS  (%d)", int(filtered.size()));
            ImGui::BeginChild("##WepList", {0, listH}, ImGuiChildFlags_Borders);
            for (const auto* w : filtered) {
                bool sel = (curW == w);
                ImVec4 col = (w->usedBlue && !w->usedRed) ? bluCol
                           : (!w->usedBlue && w->usedRed) ? redCol : ink;
                ImGui::PushStyleColor(ImGuiCol_Text, col);
                const char* tag = (w->usedBlue && w->usedRed) ? "BOTH"
                                : w->usedBlue ? "BLU"
                                : w->usedRed  ? "OPF" : "INF";
                char lbl[128];
                std::snprintf(lbl, sizeof lbl, "[%s]  %s##wp_%u", tag, w->name.c_str(), w->id);
                if (ImGui::Selectable(lbl, sel)) selWeaponId = int(w->id);
                ImGui::PopStyleColor();
            }
            if (filtered.empty()) ImGui::TextDisabled("No matching weapons.");
            ImGui::EndChild();

            ImGui::Spacing();
            if (curW) {
                ImGui::BeginChild("##WepSpecs", {0, std::max(80.0f * s, ImGui::GetContentRegionAvail().y)}, ImGuiChildFlags_None);
                if (ImGui::CollapsingHeader("Munition Characteristics", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Class:      %s", curW->groupLabel());
                    ImGui::Text("Warhead:    %s", curW->warheadLabel());
                    ImGui::Text("Guidance:   %s", curW->guidanceLabel());
                    ImGui::Text("Profile:    %s", curW->profileLabel());
                    if (curW->minRangeM > 0)
                        ImGui::Text("Range:      %d - %d m", curW->minRangeM, curW->maxRangeM);
                    else
                        ImGui::Text("Max Range:  %d m", curW->maxRangeM);
                    const char* spdBand = curW->velocityMs >= 1300 ? "Hypervelocity (Sabot)"
                                        : curW->velocityMs >= 750  ? "High Velocity"
                                        : curW->velocityMs >= 300  ? "Medium Velocity"
                                                                   : "Subsonic / Guided";
                    ImGui::Text("Flight Spd: %s (~%d m/s)", spdBand, curW->velocityMs);
                    if (curW->blastRadiusM > 2)
                        ImGui::Text("Blast Area: ~%d m radius", curW->blastRadiusM);
                    else
                        ImGui::Text("Blast Area: Direct impact only");
                    ImGui::Text("vs. ERA:    %s",
                                curW->cePen >= 2000 ? "Overwhelms ERA"
                              : curW->tandem        ? "Tandem (halves ERA)"
                              : curW->keClose > 0   ? "Kinetic (heavy ERA only)"
                              : curW->cePen > 0     ? "Reduced by ERA"
                                                    : "N/A");
                }
                ImGui::EndChild();
            }
            ImGui::EndChild();

            // RIGHT PANE: Effectiveness & Platforms
            ImGui::SameLine(0, 10.0f * s);
            if (curW) {
                drawWeaponRightPane(*curW, rightW, bodyH, s);
            } else {
                ImGui::BeginChild("##EmptyWepRight", {rightW, bodyH}, ImGuiChildFlags_Borders);
                ImGui::TextDisabled("Select a weapon or shell on the left.");
                ImGui::EndChild();
            }
        }
    }

    void report(float width, float s, unsigned artTex) {
        // Themed header banner using game's CAMPGN.PCX
        float banH = 82.0f * s;
        ImGui::BeginChild("##CampBanner", {width - 16.0f * s, banH}, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        Banner(artTex, {width - 16.0f * s, banH});
        ImGui::SetCursorPos({14.0f * s, 10.0f * s});
        if (!history.count) {
            ImGui::TextColored(sand, "CAMPAIGN INTELLIGENCE REPORT");
            ImGui::SetCursorPos({14.0f * s, 36.0f * s});
            ImGui::TextColored(ink, "No campaign session recorded yet - enter a campaign map or briefing with Campaign Intel enabled.");
        } else {
            const auto& r = history.rows[history.count - 1];
            const char* levels[] = {"Hard", "Medium", "Easy"};
            const char* status = !r.battles() ? "OPENING PHASE"
                               : r.percent() >= r.target ? "WINNING"
                               : r.percent() <= r.floor  ? "LOSING" : "CONTESTED";
            ImGui::TextColored(ink, "LAST RECORDED SESSION   /   %s   /   %d HOURS ELAPSED (DAY %d)",
                               levels[history.difficulty], r.hours, r.hours / 24 + 1);
            ImGui::SetCursorPos({14.0f * s, 32.0f * s});
            ImGui::SetWindowFontScale(1.35f);
            ImGui::TextColored(sand, "%s     %dW - %dL (%d%%)", status, r.wins, r.losses, r.percent());
            ImGui::SetWindowFontScale(1.0f);
            ImGui::SetCursorPos({14.0f * s, 60.0f * s});
            ImGui::Text("Checkpoint %d   |   %d of %d battles   |   %d of %d hrs   |   Win line %d%%   |   Loss line %d%%",
                        r.checkpoint, r.battles(), r.goal, r.hours, r.limit, r.target, r.floor);
        }
        ImGui::EndChild();

        if (!history.count) {
            ImGui::Spacing();
            ImGui::TextWrapped("M1TP2 Native records battle-to-battle progress in a local campaign report (m1tp2_campaign.bin) "
                               "without modifying your stock campaign saves. Once you complete or open a campaign mission, "
                               "frontline shifts, win-rate trends, and session history appear here automatically.");
            return;
        }

        const auto& r = history.rows[history.count - 1];
        ImGui::Spacing();
        ImGui::TextColored(sand, "FRONT PROGRESS   /   CHANGE SINCE PREVIOUS REPORT");
        const char* names[] = {"RED", "GREEN", "YELLOW", "BLUE"};
        for (int i = 0; i < 4; ++i) {
            ImGui::Text("%s %s", i == r.player ? ">" : " ", names[i]);
            ImGui::SameLine(115.0f * s);
            if (r.fronts[i] < 0) { ImGui::TextDisabled("No reading"); continue; }
            ImGui::ProgressBar(r.fronts[i] / 100.f, {ImGui::GetContentRegionAvail().x * 0.74f, 18.0f * s});
            if (history.count > 1) {
                int prev = history.rows[history.count - 2].fronts[i];
                ImGui::SameLine();
                if (prev >= 0) {
                    int delta = r.fronts[i] - prev;
                    ImGui::TextColored(delta > 0 ? okCol : delta < 0 ? redCol : ink, "%+d pts", delta);
                } else {
                    ImGui::TextDisabled("New");
                }
            }
        }
        ImGui::Spacing();
        ImGui::TextColored(sand, "BATTLE HISTORY   /   WIN RATE TREND");
        float trend[32]; int n = 0;
        for (int i = 0; i < history.count; ++i)
            if (history.rows[i].battles()) trend[n++] = float(history.rows[i].percent());
        if (n >= 2) ImGui::PlotLines("##trend", trend, n, 0, nullptr, 0, 100, {-1, 82.0f * s});
        else ImGui::TextDisabled("The win-rate trend graph appears after two battle reports.");

        if (ImGui::BeginTable("##journal", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                              {0, std::max(110.0f * s, ImGui::GetContentRegionAvail().y - 6.0f * s)})) {
            ImGui::TableSetupScrollFreeze(0, 1);
            for (auto col : {"Battles", "Hours", "Wins", "Losses", "Win rate"}) ImGui::TableSetupColumn(col);
            ImGui::TableHeadersRow();
            for (int i = history.count - 1; i >= 0; --i) {
                const auto& a = history.rows[i];
                ImGui::TableNextRow();
                for (int v : {a.battles(), a.hours, a.wins, a.losses}) {
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", v);
                }
                ImGui::TableNextColumn();
                if (a.battles()) ImGui::Text("%d%%", a.percent());
                else ImGui::TextDisabled("--");
            }
            ImGui::EndTable();
        }
    }

    void modManager(float width, float s, bool& enableMods, bool& enhancedOps) {
        ImGui::Spacing();
        ImGui::TextColored(sand, "MOD MANAGER & DYNAMIC CAMPAIGN ENHANCEMENTS");
        ImGui::SameLine(std::max(380.0f * s, width - 310.0f * s));
        if (ImGui::Button("Rescan Mods", {116.0f * s, 26.0f * s})) {
            refreshMods();
            modStatus = "Rescanned mods\\ folder";
        }
        ImGui::SameLine(0, 6.0f * s);
        if (ImGui::Button("Open mods\\ Folder", {156.0f * s, 26.0f * s})) {
            std::string mp = gameDir + "\\mods";
            CreateDirectoryA(mp.c_str(), nullptr);
            ShellExecuteA(nullptr, "open", mp.c_str(), nullptr, gameDir.c_str(), SW_SHOWNORMAL);
            modStatus = "Opened mods\\ folder in Explorer";
        }
        ImGui::Separator();
        ImGui::Spacing();

        // Master switches row
        ImGui::Checkbox("Enable mods/ VFS Loader (Master Switch)", &enableMods);
        ImGui::SameLine(0, 26.0f * s);
        ImGui::Checkbox("Enhanced Campaign Ops (Mission Director: SA-3 / SRBM / Airfields / Coalition)", &enhancedOps);
        if (!modStatus.empty()) {
            ImGui::SameLine(0, 14.0f * s);
            ImGui::TextColored(okCol, "%s", modStatus.c_str());
        }
        ImGui::Spacing();

        const float innerW = ImGui::GetContentRegionAvail().x;
        float tableH = std::max(190.0f * s, ImGui::GetContentRegionAvail().y - 128.0f * s);
        if (mods.empty()) {
            ImGui::BeginChild("##NoMods", {innerW, tableH}, ImGuiChildFlags_Borders);
            ImGui::TextWrapped("%s", "No mod folders detected inside mods\\. Drop any mod folder into mods\\ and click Rescan Mods.");
            ImGui::EndChild();
        } else {
            if (!enableMods) ImGui::BeginDisabled();
            if (ImGui::BeginTable("##ModsTable", 5,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_SizingStretchProp,
                                  {innerW, tableH})) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("On",          ImGuiTableColumnFlags_WidthFixed, 42.0f * s);
                ImGui::TableSetupColumn("Order",       ImGuiTableColumnFlags_WidthFixed, 76.0f * s);
                ImGui::TableSetupColumn("Mod Name",    0, 1.55f);
                ImGui::TableSetupColumn("Files",       ImGuiTableColumnFlags_WidthFixed, 56.0f * s);
                ImGui::TableSetupColumn("Description", 0, 2.85f);
                ImGui::TableHeadersRow();

                int moveUp = -1, moveDn = -1;
                bool dirty = false;
                for (int i = 0; i < int(mods.size()); ++i) {
                    auto& m = mods[i];
                    ImGui::PushID(i);
                    ImGui::TableNextRow(0, 42.0f * s);

                    ImGui::TableNextColumn();
                    if (ImGui::Checkbox("##en", &m.enabled)) dirty = true;

                    ImGui::TableNextColumn();
                    if (i == 0) ImGui::BeginDisabled();
                    if (ImGui::SmallButton("Up")) moveUp = i;
                    if (i == 0) ImGui::EndDisabled();
                    ImGui::SameLine(0, 3.0f * s);
                    if (i + 1 == int(mods.size())) ImGui::BeginDisabled();
                    if (ImGui::SmallButton("Dn")) moveDn = i;
                    if (i + 1 == int(mods.size())) ImGui::EndDisabled();

                    ImGui::TableNextColumn();
                    ImGui::TextColored(m.enabled ? sand : ink, "%s", m.name.c_str());
                    if (!m.version.empty() || !m.author.empty()) {
                        ImGui::TextDisabled("v%s  (%s)",
                                            m.version.empty() ? "1.0" : m.version.c_str(),
                                            m.folder.c_str());
                    } else {
                        ImGui::TextDisabled("mods\\%s", m.folder.c_str());
                    }

                    ImGui::TableNextColumn();
                    ImGui::Text("%d", m.fileCount);

                    ImGui::TableNextColumn();
                    ImGui::TextWrapped("%s", m.description.empty()
                        ? "Virtual filesystem override mod (stock game files untouched)."
                        : m.description.c_str());

                    ImGui::PopID();
                }

                if (moveUp > 0) {
                    std::swap(mods[moveUp], mods[moveUp - 1]);
                    dirty = true;
                } else if (moveDn >= 0 && moveDn + 1 < int(mods.size())) {
                    std::swap(mods[moveDn], mods[moveDn + 1]);
                    dirty = true;
                }
                if (dirty) saveLoadOrder();
                ImGui::EndTable();
            }
            if (!enableMods) ImGui::EndDisabled();
        }

        ImGui::Spacing();
        ImGui::BeginChild("##ModGuide", {innerW, std::max(96.0f * s, ImGui::GetContentRegionAvail().y - 4.0f * s)},
                          ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::TextColored(sand, "HOW PLAYERS SEE & CONTROL CAMPAIGN ENHANCEMENTS IN-GAME");
        ImGui::TextWrapped("%s",
            "- Layer 1 (Populated Campaign Worlds v2): Toggle the checkbox above. Adds towns, desert oases, airfields, SAM sites, "
            "FOB depots, and T-junction roads to all 8 theaters via VFS without touching stock files.\n"
            "- Layer 2 (Enhanced Campaign Ops): Toggle above or in-game via F12 -> Campaign & Mods. Active special ops appear on the "
            "Campaign Intel Sidebar during briefings, flash a 14-second tactical banner when entering 3D battle, and populate the IVIS/Battleplanner map natively.");
        ImGui::EndChild();
    }

    void draw(float width, float s, unsigned artTex, bool& enableMods, bool& enhancedOps) {
        // Top navigation bar
        const char* navLabels[] = {"Tactical Reference", "Campaign Report", "Mod Manager"};
        ImGui::PushID("desk_nav");
        for (int i = 0; i < 3; ++i) {
            if (i > 0) ImGui::SameLine();
            bool act = (tab == i);
            if (act) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.36f, 0.23f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_Text, sand);
            }
            if (ImGui::Button(navLabels[i], {175.0f * s, 32.0f * s})) {
                tab = i;
                if (i == 2) refreshMods();
            }
            if (act) ImGui::PopStyleColor(2);
        }
        ImGui::PopID();

        ImGui::SameLine();
        float backW = 205.0f * s;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 10.0f * s, width - backW + 10.0f * s));
        if (ImGui::Button("Back to Launcher  (Esc)", {backW, 32.0f * s})) open = false;

        ImGui::BeginChild("##desk", {width, std::max(380.0f * s, ImGui::GetContentRegionAvail().y - 4.0f * s)},
                          ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (tab == 1)      report(width, s, artTex);
        else if (tab == 2) modManager(width, s, enableMods, enhancedOps);
        else               reference(width, s, artTex);
        ImGui::EndChild();
    }
};
} // namespace launcher
