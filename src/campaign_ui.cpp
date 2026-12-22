// Campaign planning screen. All dimensions below are relative to the body type.
#define NOMINMAX
#include "campaign_ui.h"
#include "campaign_map.h"
#include "launcher_desk.h"
#include "imgui.h"
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace m1::campaign_ui {
namespace {
using namespace dynamic;
using Color = ImU32;

constexpr Color rgb(unsigned hex, unsigned a = 255) {
    return IM_COL32(hex >> 16, (hex >> 8) & 255, hex & 255, a);
}
Color fade(Color c, int a) {
    return (c & 0xffffff) | (Color(a) << 24);
}
struct Palette {
    Color bg, panel, raised, line, ink, muted, accent, onAccent, blue, red, gold, land, water;
};
constexpr Palette palettes[] = {
    {rgb(0x0b1119), rgb(0x121d29), rgb(0x1b2a39), rgb(0x334658), rgb(0xf1f5f7), rgb(0xabbfd0), rgb(0xffbe61),
     rgb(0x161b21), rgb(0x75c8ff), rgb(0xff8179), rgb(0xffcd70), rgb(0x223747), rgb(0x3882a4)},
    {rgb(0xe4ddc9), rgb(0xf6f1e4), rgb(0xece6d4), rgb(0xbeb8a2), rgb(0x202e28), rgb(0x515b52), rgb(0x205a48),
     rgb(0xfffaea), rgb(0x144f89), rgb(0xa52b1d), rgb(0x8b550e), rgb(0xdad3b7), rgb(0x85b4c3)},
    {rgb(0x050e0a), rgb(0x091b14), rgb(0x102c20), rgb(0x28593f), rgb(0xc4ffcf), rgb(0x8bc79e), rgb(0x72ff9c),
     rgb(0x03160b), rgb(0x68e5df), rgb(0xff9376), rgb(0xffdc73), rgb(0x0b2a1c), rgb(0x226659)}};
constexpr Palette classicPalette = {rgb(0x111510), rgb(0x1a2117), rgb(0x263021), rgb(0x536044), rgb(0xf2e9c7),
                                    rgb(0xa9b394), rgb(0xffe45e), rgb(0x141911), rgb(0x4ea6ff), rgb(0xf2554e),
                                    rgb(0xffcb47), rgb(0x545d3a), rgb(0x247ee8)};
struct Typeface {
    ImFont *body, *title;
};
Typeface faces[StyleCount];
map::View mapView;
map::View tacticalView;
enum Page { Operations, Briefing, TaskForce, Intel }; // the map styles go from Operations straight to TaskForce
Page page = Operations;
enum Measure { Fuel, Vehicles, Supply, Sectors } measure = Fuel;
bool scrollToMap = false;
bool showTacticalRef = false;
launcher::Desk tacDesk{};
std::string tacDeskDir;

std::string findGameRoot(const char* worldDir) {
    auto hasExe = [](const std::filesystem::path& p) {
        std::error_code ec;
        return std::filesystem::is_regular_file(p / "M1TP2_bin.exe", ec) ||
               std::filesystem::is_regular_file(p / "Game" / "3dz.cat", ec);
    };
    if (worldDir && worldDir[0]) {
        std::error_code ec;
        std::filesystem::path cur(worldDir);
        for (int i = 0; i < 5 && !cur.empty(); ++i) {
            if (hasExe(cur)) return cur.string();
            auto parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }
    char cwd[MAX_PATH]{};
    if (GetCurrentDirectoryA(MAX_PATH, cwd) && hasExe(cwd)) return cwd;
    return "";
}

std::string fmt(const char* pattern, ...) {
    char buf[512];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(buf, sizeof buf, pattern, args);
    va_end(args);
    return buf;
}

ImFont* font(const char* file, float size, ImFont* fallback) {
    char dir[MAX_PATH]{};
    GetWindowsDirectoryA(dir, MAX_PATH);
    auto path = fmt("%s\\Fonts\\%s.ttf", dir, file);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.OversampleV = 2;
        cfg.RasterizerMultiply = 1.20f;
        if (auto f = ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), size, &cfg)) return f;
    }
    return fallback;
}

// A single cached relief texture. Bake the current world's elevation, forest
// and water at load/style change only. No extra assets in the game directory.
struct Relief {
    GLuint texture = 0;
    std::string path;
    int style = -1;
    template <class T> bool read(const char* name, std::vector<T>& out) {
        FILE* f = std::fopen((path + name).c_str(), "rb");
        if (!f) return false;
        bool ok = std::fread(out.data(), sizeof(T), out.size(), f) == out.size();
        std::fclose(f);
        return ok;
    }
    void load(const char* dir, int theme) {
        if (style == theme && path == dir) return;
        style = theme;
        path = dir;
        if (texture) glDeleteTextures(1, &texture);
        texture = 0;
        std::vector<uint32_t> heights(65536);
        std::vector<uint16_t> tiles(65536);
        if (!read("height.dat", heights) || !read("terrain.dat", tiles)) return;
        constexpr int n = 1024;
        const auto& p = palettes[theme];
        std::vector<Color> pixels(n * n);
        unsigned seed = 123;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                int i = std::min(y / 4, 254) * 256 + std::min(x / 4, 254);
                float u = (x % 4) * .25f, v = (y % 4) * .25f;
                float a = heights[i], b = heights[i + 1], c = heights[i + 256], d = heights[i + 257];
                float h = std::lerp(std::lerp(a, b, u), std::lerp(c, d, u), v);
                float slope = std::lerp(b - a, d - c, v) + std::lerp(c - a, d - b, u);
                int terrain = tiles[i] & 15;
                bool forest = terrain == 6;
                bool contour = std::fmod(h, 50.f) < 3.f;
                seed = seed * 1664525u + 1013904223u;
                int noise = int(seed >> 28) - 8;
                int shade = int(std::clamp(slope * .24f, -14.f, 14.f)) + noise / 3;
                int green = 0;
                if (theme == 2)
                    shade = (contour ? 22 : 0) + (forest ? 6 : 0) - (y % 3 == 0 ? 6 : 0);
                else if (theme == 1) {
                    shade += (contour ? -24 : 0) - (forest ? 25 : 0) + noise / 2;
                    if (forest) green = 16;
                } else
                    shade += (contour ? 9 : 0) - (forest ? 10 : 0);
                Color base = terrain == 7 ? p.water : p.land;
                auto channel = [&](int shift, int extra = 0) {
                    return std::clamp(int((base >> shift) & 255) + shade + extra, 0, 255);
                };
                pixels[y * n + x] = IM_COL32(channel(0), channel(8, green), channel(16), 255);
            }
        GLint old = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &old);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindTexture(GL_TEXTURE_2D, old);
    }
} relief;

struct Box {
    float x, y, w, h;
    ImVec2 pos() const { return {x, y}; }
    ImVec2 end() const { return {x + w, y + h}; }
    ImVec2 mid() const { return {x + w * .5f, y + h * .5f}; }
};

struct Screen {
    const Input& in;
    const DirectorBoardState& board;
    const DynamicCampaignSlot* s;
    const Palette& p;
    Typeface face;
    int theme;
    float em;
    Action act{};
    int selected = -1;
    ImDrawList* dl = nullptr;

    void fill(Box b, Color color, float radius = 0) {
        bool sharp = theme == Terminal || theme == Classic1998;
        dl->AddRectFilled(b.pos(), b.end(), color, sharp ? 0 : radius * em);
    }
    void outline(Box b, Color color, float thickness = 1) {
        bool sharp = theme == Terminal || theme == Classic1998;
        dl->AddRect(b.pos(), b.end(), color, sharp ? 0 : .16f * em, 0, thickness);
    }
    void label(Box b, const std::string& str, Color color, float scale = 1, bool title = false, float align = 0) {
        if (b.w <= 0 || str.empty()) return;
        ImFont* f = title ? face.title : face.body;
        bool mono = theme == Terminal || theme == Classic1998;
        float size = std::round(em * scale * (mono ? 1.f : 1.08f));
        float width = f->CalcTextSizeA(size, FLT_MAX, 0, str.c_str()).x;
        if (width > b.w) {
            size *= std::max(.82f, b.w / width);
            width = f->CalcTextSizeA(size, FLT_MAX, 0, str.c_str()).x;
        }
        // Preserve a readable minimum. The briefing provides the complete
        // fields when a narrow cell cannot accommodate a long order.
        std::string shortText;
        const char* display = str.c_str();
        if (width > b.w + 1) {
            float dots = f->CalcTextSizeA(size, FLT_MAX, 0, "...").x;
            const char* end = display;
            f->CalcTextSizeA(size, std::max(0.f, b.w - dots), 0, display, nullptr, &end);
            shortText.assign(display, end);
            shortText += "...";
            display = shortText.c_str();
        }
        ImVec4 clip(b.x, b.y, b.x + b.w + 1, b.y + b.h + 1);
        dl->AddText(f, size,
                    {std::round(b.x + std::max(0.f, b.w - width) * align), std::round(b.y + (b.h - size) * .5f)},
                    color, display, nullptr, 0, &clip);
    }
    bool hit(Box b, const char* id) {
        ImGui::SetCursorScreenPos(b.pos());
        bool click = ImGui::InvisibleButton(id, {b.w, b.h});
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return click;
    }
    bool button(Box b, const char* id, const std::string& text, bool on = false, bool primary = false) {
        bool click = hit(b, id);
        bool over = ImGui::IsItemHovered();
        fill(b, primary ? p.accent : on ? fade(p.accent, 38) : over ? fade(p.accent, 24) : p.raised, .18f);
        if (theme == Classic1998 && !primary && b.w > 4 && b.h > 4) {
            dl->AddLine({b.x + 1, b.y + 1}, {b.x + b.w - 1, b.y + 1}, fade(p.ink, 45), 1);
            dl->AddLine({b.x + 1, b.y + 1}, {b.x + 1, b.y + b.h - 1}, fade(p.ink, 35), 1);
        }
        outline(b, over ? p.ink : on || primary ? p.accent : p.line);
        label({b.x + .24f * em, b.y, b.w - .48f * em, b.h}, text,
              primary ? p.onAccent
              : on    ? p.accent
                      : p.ink,
              1, true, .5f);
        return click;
    }
    void tooltip(const std::string& text) {
        if (!ImGui::IsItemHovered()) return;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {.68f * em, .5f * em});
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(25 * em, ImGui::GetIO().DisplaySize.x * .8f));
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
        ImGui::PopStyleVar();
    }

    // Original side-profile tank mark, also used on the crew switches.
    void tank(ImVec2 at, float w, Color color, Color cut) {
        auto pt = [&](float x, float y) { return ImVec2(at.x + x * w / 100, at.y + y * w / 100); };
        const ImVec2 hull[] = {pt(0, 21), pt(6, 16), pt(66, 16), pt(80, 22), pt(73, 27), pt(4, 27)};
        const ImVec2 turret[] = {pt(11, 5), pt(42, 2), pt(55, 6), pt(60, 13), pt(48, 16), pt(15, 16)};
        dl->AddConvexPolyFilled(hull, 6, color);
        dl->AddConvexPolyFilled(turret, 6, color);
        dl->AddRectFilled(pt(55, 7), pt(100, 10), color);
        dl->AddRectFilled(pt(24, 0), pt(36, 4), color);
        dl->AddRectFilled(pt(6, 25), pt(71, 36), color, w * .05f);
        for (int i = 0; i < 7; i++)
            dl->AddCircleFilled(pt(13 + i * 8.5f, 30), w * .031f, cut, 10);
    }
    // The war's state belongs in the top bar. It moves next to the operations when that has no room.
    bool statsInHeader = false;
    std::string resources() const {
        const auto& eco = s->economy;
        return fmt(statsInHeader ? "%d CP   %d salvage   %d%% intel   %d%% threat"
                                 : "%d CP   /   %d salvage   /   %d%% intel   /   %d%% threat", eco.commandPoints, eco.salvage,
                   eco.intelAccuracy, eco.aiPressure);
    }
    void resourceLine(Box b, Color color, float scale, float align) {
        label(b, resources(), color, scale, false, align);
        hit(b, "resources");
        tooltip(in.coopLan
                    ? "Host co-op planning: CP pays for Recon (2 CP). Extra requisition, battle support, rush repairs and custom ammo are disabled in LAN co-op.\n"
                      "Intel sharpens enemy estimates.\nThreat is how hard the enemy is pushing."
                    : "CP buys extra allied platoons, artillery, air cover and recon.\nSalvage pays for rushed tank repairs.\n"
                      "Intel sharpens enemy estimates and reveals strongpoints.\nThreat is how hard the enemy is pushing.");
    }
    void lastBattle(Box b, int rows) {
        const char* text = board.theater.lastAfterAction;
        if (!text[0]) return;
        const std::string all = std::string("Last battle: ") + text;
        if (rows < 2) label(b, all, p.muted, .94f);
        else {
            const bool mono = theme == Terminal || theme == Classic1998;
            const float size = std::round(em * .94f * (mono ? 1.f : 1.08f));
            ImVec4 clip(b.x, b.y, b.x + b.w, b.y + b.h);
            dl->AddText(face.body, size, {std::round(b.x), std::round(b.y + .1f * em)}, p.muted, all.c_str(), nullptr, b.w, &clip);
        }
        hit(b, "lastbattle");
        tooltip(text);
    }
    void header(Box b, int& style, int& zoom);
    void map(Box b);
    void missions(Box b);
    void crew(Box b);
    void details(Box b);
    void planning(Box b);
    void intel(Box b);
    void body(Box b);
    void footer(Box b);
};

void Screen::header(Box b, int& style, int& zoom) {
    float e = em;
    bool compact = b.w < 60 * e;
    bool tiny = b.w < 36 * e;
    int styleCols = s ? 4 : 3;
    float step = (compact ? (s ? 2.1f : 2.35f) : (s ? 6.75f : 7.8f)) * e;
    float zx = b.x + b.w - 8.2f * e;
    float sx = zx - styleCols * step - .75f * e;
    float y = b.mid().y - 1.06f * e;
    float x = b.x;
    if (!tiny) {
        tank({x, b.mid().y - .74f * e}, 4.1f * e, p.accent, p.bg);
        x += 4.8f * e;
    }
    std::string world = board.world;
    for (auto& c : world)
        if (c >= 'a' && c <= 'z') c -= 32;
    if (tiny && s && sx - x > 10 * e)
        label({x + 6 * e, b.y, sx - x - 6.4f * e, b.h}, fmt("Day %d   %02d:00", s->clock.day(), s->clock.hourOfDay()),
              p.accent, .97f, true, 1);
    if (!tiny)
        label(
            {x, b.y + .28f * e, sx - x - e, 1.22f * e},
            s ? (sx - x > 22 * e ? (in.coopLan ? "DYNAMIC CO-OP" : "DYNAMIC CAMPAIGN")
                                 : fmt("Day %d   %02d:00", s->clock.day(), s->clock.hourOfDay()))
              : (in.coopLan ? "CO-OP COMMAND" : "CAMPAIGN COMMAND"),
            p.accent, .89f, true);
    label({x, b.y + (tiny ? 0 : 1.32f * e), std::min(sx - x - .35f * e, tiny ? 6 * e : 10.f * e),
           b.h - (tiny ? 0 : 1.6f * e)},
          world, p.ink, tiny ? 1.12f : 1.9f, true);
    if (s && sx - x > 22 * e) {
        float dx =
            x + std::max(10.2f * e, face.title->CalcTextSizeA(1.9f * e, FLT_MAX, 0, world.c_str()).x + 1.4f * e);
        fill({dx - .85f * e, b.y + .7f * e, 1, b.h - 1.4f * e}, p.line);
        label({dx, b.y + .44f * e, sx - dx - .6f * e, 1.6f * e},
              fmt("Day %02d   /   %02d:00", s->clock.day(), s->clock.hourOfDay()), p.ink, 1.18f, true);
        label({dx, b.y + 2.04f * e, sx - dx - .6f * e, 1.4f * e}, fmt("Next update in %dh", s->clock.hoursToNextTick()),
              p.muted);
    }
    if (s && sx - x > 22 * e) {
        const float dx =
            x + std::max(10.2f * e, face.title->CalcTextSizeA(1.9f * e, FLT_MAX, 0, world.c_str()).x + 1.4f * e);
        const float midStart = dx + 8.6f * e;
        const float midEnd = sx - .55f * e;
        const float refW = 5.4f * e;
        if (midEnd - midStart >= refW) {
            const auto& th = board.theater;
            const Color iadsCol = (th.iadsStatus == 2 && th.iadsTurns > 0) ? p.blue
                                : (th.iadsStatus == 1 && th.iadsTurns > 0) ? p.gold : p.red;
            std::string iadsCopy;
            if (th.iadsStatus == 2 && th.iadsTurns > 0) iadsCopy = fmt("SAMs down (%d left)", th.iadsTurns);
            else if (th.iadsStatus == 1 && th.iadsTurns > 0) iadsCopy = fmt("SAMs weak (%d left)", th.iadsTurns);
            else iadsCopy = "SAMs active";
            // Distinct blue-slate utility button for "Tac Ref" + live IADS pill below it.
            {
                const Color refFill = showTacticalRef ? fade(p.blue, 90) : fade(p.blue, 34);
                const Color refLine = showTacticalRef ? p.blue : fade(p.blue, 175);
                Box rb{midEnd - refW, b.y + .18f * e, refW, 1.78f * e};
                if (hit(rb, "tacref")) showTacticalRef = !showTacticalRef;
                bool rHov = ImGui::IsItemHovered();
                fill(rb, rHov ? fade(p.blue, 68) : refFill, theme == Classic1998 ? 0.f : .14f);
                outline(rb, rHov ? p.ink : refLine, showTacticalRef ? .09f * e : 1.f);
                label(rb, "Tac Ref", rHov || showTacticalRef ? p.ink : p.blue, .86f, true, .5f);
                tooltip("Armor, weapons and ammo of every vehicle");
            }
            label({midEnd - refW, b.y + 2.12f * e, refW, 1.48f * e}, iadsCopy, iadsCol, .78f, true, .5f);
            const std::string clock = fmt("Day %02d   /   %02d:00", s->clock.day(), s->clock.hourOfDay());
            const float clockW = face.title->CalcTextSizeA(1.28f * e, FLT_MAX, 0, clock.c_str()).x;
            const float statStart = std::max(midStart, dx + clockW + 1.2f * e);
            const float stW = midEnd - refW - statStart - .55f * e;
            if (stW >= 8.2f * e) {
                statsInHeader = true;
                statsInHeader = face.body->CalcTextSizeA(.86f * e * (theme == Terminal || theme == Classic1998 ? 1 : 1.08f),
                                                         FLT_MAX, 0, resources().c_str()).x <= stW;
                std::string airWing = fmt(stW >= 13.f * e ? "Enemy air   %d helos, %d jets" : "%d helos, %d jets",
                                          board.air.wing.helicopters, board.air.wing.jets);
                if (board.air.runwayShort && stW >= 19.f * e) airWing += " (delayed)";
                if (board.air.natoPatrols && stW >= 19.f * e) airWing += "   ·   NATO patrols up";
                if (statsInHeader) resourceLine({statStart, b.y + .44f * e, stW, 1.55f * e}, p.ink, .92f, 1);
                label({statStart, b.y + (statsInHeader ? 2.04f : .44f) * e, stW, 1.5f * e}, airWing, p.muted, .84f, false, 1);
                if (board.air.runwayShort && stW < 19.f * e)
                    label({statStart, b.y + 2.02f * e, stW, 1.45f * e}, "Jets delayed", p.blue, .80f, false, 1);
            }
        }
    }
    for (int i = 0; i < (s ? StyleCount : FieldMap); ++i) {
        if (button({sx + (i % styleCols) * step, s ? b.y + (.15f + 1.99f * (i / styleCols)) * e : b.mid().y - .9f * e,
                    step - .2f * e, 1.8f * e},
                   styleNames[i], compact ? std::string(1, 'A' + i) : styleNames[i], i == theme) ||
            ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_A + i), false))
            style = i;
        if (compact) tooltip(styleNames[i]);
    }
    if (button({zx, y, 2 * e, 2.12f * e}, "minus", "-") || ImGui::IsKeyPressed(ImGuiKey_Minus, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false))
        zoom = std::max(80, zoom - 10);
    if (button({zx + 2.13f * e, y, 3.94f * e, 2.12f * e}, "reset", fmt("%d%%", zoom))) zoom = 100;
    tooltip("Reset text size");
    if (button({zx + 6.2f * e, y, 2 * e, 2.12f * e}, "plus", "+") || ImGui::IsKeyPressed(ImGuiKey_Equal, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false))
        zoom = std::min(150, zoom + 10);
}

void Screen::map(Box b) {
    float e = em;
    relief.load(in.worldDir, theme);
    dl->PushClipRect(b.pos(), b.end(), true);
    if (relief.texture)
        dl->AddImage(ImTextureID(relief.texture), b.pos(), b.end());
    else
        fill(b, p.land);
    const auto& sectors = s->sectors;
    auto point = [&](const Sector& sec) { return ImVec2(b.x + b.w * sec.gx / 1920.f, b.y + b.h * sec.gz / 1920.f); };
    float line = std::max(1.f, .065f * e);
    for (int i = 1; i < 16; ++i) {
        float x = b.x + i * b.w / 16, y = b.y + i * b.h / 16;
        Color col = fade(p.ink, i % 4 ? 25 : 52);
        dl->AddLine({x, b.y}, {x, b.y + b.h}, col);
        dl->AddLine({b.x, y}, {b.x + b.w, y}, col);
        dl->AddLine({x, b.y}, {x, b.y + .27f * e}, p.muted, line);
        dl->AddLine({b.x, y}, {b.x + .27f * e, y}, p.muted, line);
    }
    // Connect the current contact sectors and trace the four approach routes.
    ImVec2 prev{};
    for (int front = 0; front < 4; ++front) {
        int idx = activeSectorForFront(sectors, front);
        if (idx < 0) continue;
        ImVec2 cur = point(sectors[idx]);
        if (!front) prev = {cur.x - .6f * e, b.y};
        auto dash = [&](ImVec2 a, ImVec2 z) {
            int n = std::max(1, int(std::hypot(z.x - a.x, z.y - a.y) / (.62f * e)));
            for (int j = 0; j < n; ++j) {
                auto at = [&](float t) { return ImVec2(std::lerp(a.x, z.x, t / n), std::lerp(a.y, z.y, t / n)); };
                dl->AddLine(at(j), at(j + .6f), fade(p.gold, 210), line * 1.6f);
            }
        };
        dash(prev, cur);
        prev = cur;
        if (front == 3) dash(cur, {cur.x + .6f * e, b.y + b.h});
        for (int d = 0; d < 4; ++d) {
            const auto& a = sectors[front * 5 + d];
            const auto& z = sectors[front * 5 + d + 1];
            if (!a.valid || !z.valid) continue;
            Color c = a.owner == 0 ? p.blue : z.owner == 1 ? p.red : p.gold;
            dl->AddLine(point(a), point(z), fade(p.bg, 174), line * 3.3f);
            dl->AddLine(point(a), point(z), fade(c, 198), line * 1.35f);
        }
    }
    // Compass rose.
    ImVec2 o{b.x + 1.62f * e, b.y + 2.32f * e};
    label({o.x - e, b.y + .29f * e, 2 * e, 1.2f * e}, "N", p.ink, .9f, true, .5f);
    dl->AddCircle(o, .57f * e, p.ink, 24, line);
    dl->AddTriangleFilled({o.x, o.y - .85f * e}, {o.x + .35f * e, o.y + .52f * e}, {o.x, o.y + .28f * e}, p.bg);
    dl->AddTriangleFilled({o.x, o.y - .85f * e}, {o.x, o.y + .28f * e}, {o.x - .35f * e, o.y + .52f * e}, p.ink);
    // Use shorter place names on narrow maps. At the smallest
    // sizes, keep full names on hover and leave the numbered objectives.
    struct Tag { Box box; std::string name; float r; bool active, mission; };
    std::vector<Tag> tags;
    for (int i = 0; i < kMaxSectors; ++i) {
        const auto& sec = sectors[i];
        if (!sec.valid) continue;
        ImVec2 at = point(sec);
        int mission = -1, corridor = -1;
        for (int j = 0; j < kMaxMissions; ++j) {
            const auto& m = s->missions[j];
            if (!m.valid) continue;
            if (m.front == sec.front) corridor = j;
            if (m.sectorIdx == i) mission = j;
        }
        bool active = mission >= 0 && mission == selected;
        Color color = sec.owner == 0 ? p.blue : sec.owner == 1 ? p.red : p.gold;
        float r = (mission >= 0 ? .67f : .36f) * e;
        ImGui::PushID(i);
        bool click = hit({at.x - e, at.y - e, 2 * e, 2 * e}, "sector");
        bool hover = ImGui::IsItemHovered();
        if (click && corridor >= 0) act.mission = corridor;
        if (hover || active) {
            dl->AddCircle(at, r + .24f * e, active ? p.accent : p.ink, 32, line * 1.5f);
            dl->AddCircle(at, r + .44f * e, fade(p.ink, 140), 32, line);
        }
        if (mission >= 0) {
            dl->AddCircleFilled(at, r + .1f * e, p.bg, 32);
            dl->AddCircleFilled(at, r, color, 32);
            label({at.x - r, at.y - r, 2 * r, 2 * r}, fmt("%d", mission + 1), p.bg, 1, true, .5f);
        } else if (sec.owner == 1) {
            ImVec2 pts[] = {{at.x, at.y - r * 1.32f},
                            {at.x + r * 1.32f, at.y},
                            {at.x, at.y + r * 1.32f},
                            {at.x - r * 1.32f, at.y}};
            dl->AddConvexPolyFilled(pts, 4, color);
            dl->AddPolyline(pts, 4, p.bg, ImDrawFlags_Closed, line * 1.35f);
        } else {
            Box node{at.x - r, at.y - r, 2 * r, 2 * r};
            fill(node, color);
            outline(node, p.bg, line * 1.35f);
        }
        if (b.w > 29 * e || mission >= 0) {
            std::string name = sec.name;
            float maxw = b.w * .131f;
            float size = (theme == 2 ? 1.f : 1.08f) * e;
            auto width = [&] { return face.body->CalcTextSizeA(size, FLT_MAX, 0, name.c_str()).x; };
            if (width() > maxw && (s->theaterId == 1 || s->theaterId == 4)) name = name.substr(0, name.find(' '));
            float w = std::min(width() + .48f * e, maxw + .48f * e);
            tags.push_back({{at.x - w * .5f, at.y + r + .21f * e, w, 1.17f * e}, name, r, active, mission >= 0});
        }
        if (sec.owner != 0) map::fortMark(dl, at, r + (active ? .5f : .26f) * e, sec.fortified, e, p.red, p.bg);
        if (hover) {
            std::string tip = fmt("%s   /   %s\n%s    NATO control %d%%", sec.name, sectorKindName(sec.kind),
                                  sectorOwnerName(sec.owner), sec.control);
            if (sec.fortified) tip += fmt("\nDug in %d/3", sec.fortified);
            if (sec.damage) tip += fmt("\nInfrastructure damage %d%%", sec.damage);
            for (Side side : {Side::Blue, Side::Red}) {
                int f = pickMissionFormation(s->formations, side, sec.front);
                if (f >= 0) {
                    const auto& unit = s->formations[f];
                    tip += fmt("\n%s   %d/%d", unit.name, unit.totalAlive(), unit.totalMax());
                }
            }
            if (corridor >= 0) tip += fmt("\nSelect %s", s->missions[corridor].title);
            tooltip(tip);
        }
        ImGui::PopID();
    }
    // Name the objectives first. Other names move aside rather than cover them.
    std::stable_sort(tags.begin(), tags.end(), [](const Tag& x, const Tag& y) {
        return x.active * 2 + x.mission > y.active * 2 + y.mission;
    });
    std::vector<Box> taken;
    for (const auto& tag : tags) { // the markers themselves stay visible
        const float cy = tag.box.y - tag.r - .21f * e, cx = tag.box.x + tag.box.w * .5f, half = tag.r * .85f;
        taken.push_back({cx - half, cy - half, 2 * half, 2 * half});
    }
    auto overlaps = [](const Box& x, const Box& y) {
        return x.x < y.x + y.w && y.x < x.x + x.w && x.y < y.y + y.h && y.y < x.y + x.h;
    };
    for (auto& tag : tags) {
        const float cx = tag.box.x + tag.box.w * .5f, cy = tag.box.y - tag.r - .21f * e;
        const float side = tag.r + .3f * e;
        const ImVec2 spots[] = {{tag.box.x, tag.box.y},
                                {tag.box.x, cy - tag.r - .21f * e - tag.box.h},
                                {cx + side, cy - tag.box.h * .5f},
                                {cx - side - tag.box.w, cy - tag.box.h * .5f},
                                {tag.box.x, tag.box.y + tag.box.h * 1.1f}};
        for (auto spot : spots) {
            Box box{spot.x, spot.y, tag.box.w, tag.box.h};
            if (box.x < b.x || box.y < b.y || box.x + box.w > b.x + b.w || box.y + box.h > b.y + b.h) continue;
            bool clear = true;
            for (const auto& other : taken) clear &= !overlaps(box, other);
            if (!clear) continue;
            tag.box = box;
            break;
        }
        taken.push_back(tag.box);
        fill(tag.box, tag.active ? p.accent : fade(p.panel, 226), .09f);
        label(tag.box, tag.name, tag.active ? p.onAccent : p.ink, 1.f, false, .5f);
    }
    dl->PopClipRect();
    outline(b, p.line);
}

const char* difficultyName(const DirectorOpOffer& o) {
    return o.difficulty == OP_DIFF_HARD ? "Hard" : o.difficulty == OP_DIFF_MEDIUM ? "Medium" : "Easy";
}

static const char* raidBenefit(int kind) {
    switch (kind) {
        case 1: return "Suppress SAMs";
        case 2: return "Silence artillery";
        case 7: return "Cut fuel supplies";
        default: return "Gain intel";
    }
}

void Screen::missions(Box b) {
    float e = em;
    int count = 0;
    if (s) {
        for (auto& m : s->missions)
            count += !!m.valid;
    } else
        count = board.offerCount;
    label({b.x, b.y, b.w, 2.35f * e}, "Operations", p.ink, 1.35f, true);
    if (s && !count) {
        int blue, red;
        evaluateTheaterOutcome(s->sectors, s->formations, blue, red);
        const War war = s->war();
        bool won = war == War::Won;
        bool over = won || war == War::Lost;
        Color color = over ? (won ? p.blue : p.red) : p.gold;
        Box card{b.x, b.y + 2.7f * e, b.w, (over ? 12.f : 8.7f) * e};
        fill(card, p.panel, .16f);
        outline(card, color);
        float x = b.x + e, y = card.y + .5f * e, w = b.w - 2 * e;
        label({x, y, w, 2 * e}, over ? (won ? "The war is won" : "The war is lost") : "Forces regrouping",
              color, 1.28f, true);
        label({x, y + 2.2f * e, w, 1.7f * e}, fmt("Sectors held    NATO %d    /    OPFOR %d", blue, red), p.ink);
        if (over) {
            label({x, y + 4.1f * e, w, 1.7f * e},
                  fmt("Day %d.  %d %s won, %d lost.", s->clock.day(), s->lastWins, s->lastWins == 1 ? "battle" : "battles", s->lastLosses), p.ink);
            const float bw = (w - .6f * e) * .5f, by = y + 6.5f * e;
            if (button({x, by, bw, 2.4f * e}, "freeplay", won ? "Free play" : "Fight on", false, true)) act.war = WarChoice::FreePlay;
            tooltip("Keep this map and this platoon. The war no longer ends.");
            if (button({x + bw + .6f * e, by, bw, 2.4f * e}, "newcampaign", "New campaign")) act.war = WarChoice::NewCampaign;
            tooltip("Start the map over with the same platoon. Crews keep their experience.");
            label({x, by + 2.6f * e, w, 1.7f * e}, "Use Back to leave the board.", p.muted);
        } else {
            bool noRed = pickMissionFormation(s->formations, Side::Red, s->playerFront) < 0;
            label({x, y + 4.1f * e, w, 1.7f * e}, noRed ? "OPFOR cannot field a full platoon."
                                                         : "No NATO formation is available.", p.ink);
            label({x, y + 5.9f * e, w, 1.7f * e}, "Use Rest & refit to allow resupply.", p.muted);
        }
        return;
    }
    label({b.x + b.w * .5f, b.y, b.w * .5f, 2.35f * e}, fmt("%d available", count), p.muted, .9f, true, 1);
    float gap = .4f * e;
    float h = (b.h - 2.7f * e - (count - 1) * gap) / std::max(1, count);
    float y = b.y + 2.7f * e;
    for (int i = 0; i < (s ? kMaxMissions : count); ++i) {
        if (s && !s->missions[i].valid) continue;
        bool on = i == selected;
        Box card{b.x, y, b.w, h};
        ImGui::PushID(i);
        bool clicked = hit(card, "operation");
        bool hover = ImGui::IsItemHovered();
        bool twice = hover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        if (clicked || twice || ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + i), false)) act.mission = i;
        if (twice) {
            if (s != nullptr && theme >= FieldMap && page == Operations) page = TaskForce;
            else act.accept = true;
        }
        fill(card, p.panel, .16f);
        if (on || hover) fill(card, fade(p.accent, on ? 24 : 12), .16f);
        outline(card, on ? p.accent : hover ? p.muted : p.line, on ? .09f * e : 1);
        if (on) fill({card.x, y, .21f * e, h}, p.accent);
        float x = b.x + .83f * e, w = b.w - 1.66f * e;
        const auto& o = board.offers[i % board.offerCount];
        int rank = s ? s->missions[i].priority : std::clamp(o.difficulty, 0, 2);
        const char* priority = s ? (rank == 2 ? "CRITICAL"
                                    : rank    ? "PRIORITY"
                                              : "ROUTINE")
                                 : (rank == 2 ? "HARD"
                                    : rank    ? "MEDIUM"
                                              : "EASY");
        Color tint = rank == 2 ? p.red : rank ? p.gold : p.blue;
        float row = std::min(h * .28f, 2.2f * e), top = y + (h - 3.14f * row) * .5f;
        // Dug-in ground only matters when attacking. A held sector shields the player.
        const int dugIn = s && s->missions[i].opKind != 2 && s->missions[i].sectorIdx < kMaxSectors
                              ? int(s->sectors[s->missions[i].sectorIdx].fortified) : 0;
        label({x, top, w * .62f, row},
              s ? fmt("%02d   %s  /  %s%s", i + 1, priority, missionPostureLabel(s->missions[i].opKind),
                      dugIn ? fmt("  /  DUG IN %d/3", dugIn).c_str() : "")
                : fmt("%02d   %s", i + 1, priority),
              tint, .92f, true);
        if (s) {
            const auto& m = s->missions[i];
            int remaining = std::max(0, m.expiresAtTick * StrategicClock::kTickHours - s->clock.totalHours());
            const bool finale = isFinale(m);
            label({x + w * .62f, top, w * .38f, row}, finale ? std::string("Ends the war") : fmt("%dh left    +%d CP", remaining, m.rewardCp),
                  finale ? p.gold : remaining <= 6 ? p.red : p.muted, .95f, true, 1);
            bool showUnits = theme >= FieldMap && w > 25 * e && m.redFormation < kMaxFormations &&
                             m.blueFormation < kMaxFormations;
            float titleW = showUnits ? w * .58f : w;
            label({x, top + row, titleW, row * 1.14f}, m.title, on ? p.accent : p.ink, 1.28f, true);
            int secCtrl = (m.sectorIdx < kMaxSectors) ? int(s->sectors[m.sectorIdx].control) : 50;
            char estBuf[72]{};
            if (m.redFormation < kMaxFormations && s->formations[m.redFormation].valid)
                formatForceEstimate(s->formations[m.redFormation], m.intelConfidence, estBuf, sizeof estBuf, true);
            label({x, top + row * 2.14f, titleW, row},
                  estBuf[0] ? showUnits ? std::string(estBuf) : fmt("%s  /  %d%% NATO", estBuf, secCtrl)
                            : fmt("Est. %d veh  /  %d%% NATO  /  %d%% intel", m.estimatedEnemy, secCtrl, m.intelConfidence),
                  p.muted);
            if (showUnits) {
                label({x + w * .58f, top + row, w * .42f, row * 1.14f}, s->formations[m.blueFormation].name, p.blue,
                      .94f, true, 1);
                label({x + w * .58f, top + row * 2.14f, w * .42f, row}, s->formations[m.redFormation].name, p.red,
                      .94f, false, 1);
            }
            if (hover) {
                const int match = matchDirectorOffer(board, m);
                const auto& offer = board.offers[match];
                std::string tip = fmt("%s\n%s\n%s operation   /   Enemy air - %s", m.title, m.consequence,
                                      difficultyName(offer), board.air.plan(offer.difficulty, m.sectorIdx, m.opKind == 2).name());
                if (m.redFormation < kMaxFormations && s->formations[m.redFormation].valid) {
                    const auto& rf = s->formations[m.redFormation];
                    char fullEst[96]{};
                    formatForceEstimate(rf, m.intelConfidence, fullEst, sizeof fullEst, false);
                    tip += fmt("\nEst. OPFOR (%s, %d%% intel): %s", formationThreatBadge(rf), m.intelConfidence, fullEst);
                }
                if (m.opKind == 1) tip += fmt("\n%s\n%s", offer.title, offer.rewardNote);
                if (m.redFormation < kMaxFormations && !s->formations[m.redFormation].combatCapable())
                    tip += "\nA rearguard can respond to several fronts. You fight it only where you deploy.";
                tooltip(tip + "\nDouble-click for orders");
            }
        } else {
            label({x + w * .51f, top, w * .49f, row}, o.posture, p.muted, .95f, true, 1);
            label({x, top + row, w, row * 1.14f}, o.title, on ? p.accent : p.ink, 1.18f, true);
            label({x, top + row * 2.14f, w, row}, o.landmark, p.muted);
            if (hover) tooltip(fmt("%s\n%s\n%s", o.title, o.supportNote, o.rewardNote));
        }
        ImGui::PopID();
        y += h + gap;
    }
}

void Screen::crew(Box b) {
    if (s && selected < 0) {
        const War war = s->war();
        if (war == War::Won || war == War::Lost) return;
    }
    float e = em;
    bool stack = b.w < 33 * e;
    bool compact = theme >= FieldMap;
    float left = stack || compact ? b.w : b.w * .64f;
    float gap = .38f * e, w = (left - 3 * gap) / 4;
    label({b.x, b.y, left, 1.92f * e}, "Platoon", p.ink, 1.2f, true);
    int cnt = 0;
    for (int i = 0; i < 4; i++)
        if (in.coopLan || (in.crews & (1u << i))) ++cnt;
    label({b.x + left * .45f, b.y, left * .55f, 1.92f * e},
          in.coopLan ? "4 / 4 deploying (co-op)" : fmt("%d / 4 deploying", cnt),
          in.coopLan ? p.accent : p.muted, .98f, false, 1);
    for (int i = 0; i < 4; ++i) {
        unsigned bit = 1u << i;
        bool on = in.coopLan || (in.crews & bit) != 0;
        ImGui::PushID(i);
        Box card{b.x + (w + gap) * i, b.y + 2.04f * e, w, 3.82f * e};
        bool hover = false;
        if (in.coopLan) {
            ImGui::SetCursorScreenPos(card.pos());
            ImGui::InvisibleButton("crew", {card.w, card.h});
            hover = ImGui::IsItemHovered();
        } else {
            if (hit(card, "crew") && i) act.crews = in.crews ^ bit;
            hover = ImGui::IsItemHovered();
        }
        fill(card, on ? p.raised : p.panel, .16f);
        outline(card, (!in.coopLan && hover) ? p.accent : p.line);
        auto col = on ? p.ink : p.muted;
        if (w > 6 * e)
            tank({card.x + .45f * e, card.y + .72f * e}, 1.85f * e, on ? p.accent : p.muted, on ? p.raised : p.panel);
        float dx = w > 6 * e ? 2.55f * e : .35f * e;
        label({card.x + dx, card.y + .24f * e, w - dx - .2f * e, 1.53f * e}, fmt("Crew %d", i + 1), col, 1, true);
        if (in.coopLan) {
            const auto& cs = in.coopSeats[i];
            const bool occ = cs.occupied != 0 && cs.occupant[0];
            std::string stLbl = cs.status == 2 ? fmt("REPAIR %dh", cs.repairHours)
                              : cs.status == 1 ? std::string("DAMAGED")
                              : cs.status == 3 ? std::string("DOWN")
                              : std::string("OK");
            std::string occLbl = occ
                               ? (cs.pingMs >= 0 ? fmt("%s %dms", cs.occupant, cs.pingMs) : std::string(cs.occupant))
                               : std::string("OPEN (AI)");
            Color subCol = cs.status == 2 || cs.status == 1 ? p.gold : (occ ? p.accent : p.muted);
            label({card.x + .24f * e, card.y + 1.93f * e, w - .48f * e, 1.38f * e},
                  occ ? occLbl : stLbl, subCol, .92f, false, .5f);
            tooltip(fmt("Tank %d   /   %s   /   Crew %d/4\nOccupant: %s\n%s",
                        i + 1, stLbl.c_str(), int(cs.crewAlive), occ ? occLbl.c_str() : "AI (open for guest)",
                        "All 4 tanks deploy in LAN co-op. Guests pick healthy open tanks."));
        } else {
            int hours = in.repairHours[i];
            int hullIdx = in.hull[i];
            label({card.x + .24f * e, card.y + 1.93f * e, w - .48f * e, 1.38f * e},
                  !on     ? "Reserve"
                  : hours ? fmt("Repair %dh", hours)
                          : fmt("Tank %d", hullIdx + 1),
                  hours ? p.gold : p.muted, .98f, false, .5f);
            tooltip(fmt("Crew %d   /   Tank %d   /   %s\n%s", i + 1, in.hull[i] + 1,
                        hours ? fmt("Repairs in %dh", hours).c_str() : "Ready",
                        !i   ? "Your command crew always deploys."
                        : on ? "Click to hold in reserve."
                             : "Click to deploy."));
        }
        ImGui::PopID();
    }
    // Time does not pass once an operation is committed.
    if (compact && page == TaskForce) return;
    const char* restTip = in.coopLan
                              ? "Host only: advances campaign time and resupplies formations. Enemy forces advance and operations can expire."
                              : "Repairs tanks and resupplies formations. Enemy forces advance and operations can expire.";
    if (compact) {
        float y = b.y + 6.31f * e;
        label({b.x, y, b.w * .38f, 2 * e}, in.coopLan ? "Host rest & refit" : "Rest & refit", p.ink, 1.07f, true);
        for (int i = 0; i < 2; ++i) {
            int hours = i ? 24 : 12;
            if (button({b.x + b.w * (.39f + i * .31f), y, b.w * .30f, 2 * e}, i ? "rest24" : "rest12",
                       fmt("+%dh", hours)))
                act.rest = hours;
            tooltip(restTip);
        }
        return;
    }
    float x = stack ? b.x : b.x + left + e, y = stack ? b.y + 6.3f * e : b.y;
    w = b.x + b.w - x;
    label({x, y, w, 1.92f * e}, in.coopLan ? "Host rest & refit" : "Rest & refit", p.ink, 1.2f, true);
    for (int i = 0; i < 2; ++i) {
        float bw = (w - gap) * .5f;
        int hours = i ? 24 : 12;
        if (button({x + i * (bw + gap), y + 2.04f * e, bw, 2.05f * e}, i ? "rest24" : "rest12", fmt("+%dh", hours)))
            act.rest = hours;
        tooltip(restTip);
    }
    label({x, y + 4.31f * e, w, 1.55f * e}, "Advances the war clock", p.muted, .95f);
}

void Screen::details(Box b) {
    const auto& o = board.offers[board.selectedIdx];
    const auto& t = board.theater;
    ImGui::SetCursorScreenPos(b.pos());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {.72f * em, .59f * em});
    ImGui::BeginChild(page == TaskForce ? "##requisition" : "##intel", {b.w, b.h}, ImGuiChildFlags_Borders);
    if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
    ImGui::PushTextWrapPos(0);
    // The numbered steps have no other room for the briefing on ordinary screens.
    const bool briefing = page == TaskForce && s && selected >= 0 && theme >= FieldMap;
    auto text = [&](Color c, const std::string& str) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(c), "%s", str.c_str());
    };
    auto ammo = [&] {
        if (in.coopLan) {
            text(p.muted, "Main gun ammo: stock 40-round load (custom loadout disabled in LAN co-op).");
            return;
        }
        text(p.accent, fmt("Main gun ammo   %d rounds per tank", loadout::racks));
        // Suggest only from what this page already shows about the enemy.
        int tanks = 0, vehicles = 0;
        if (s && selected >= 0 && s->missions[selected].redFormation < kMaxFormations) {
            const auto& f = s->formations[s->missions[selected].redFormation];
            for (int i = 0; i < f.poolCount && i < kMaxFormationTypes; ++i) {
                vehicles += f.pools[i].unitType == kUnitUnused ? 0 : f.pools[i].count;
                tanks += f.pools[i].unitType >= 27 && f.pools[i].unitType <= 30 ? f.pools[i].count : 0;
            }
        }
        const int bunkers = in.preview && in.preview->valid && !in.preview->defending ? in.preview->line.bunkers() : 0;
        const auto fit = loadout::suggest(tanks, vehicles, bunkers);
        const int current = loadout::presetOf(in.load);
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        float words = 0;
        for (const auto& p : loadout::presets) words += ImGui::CalcTextSize(p.name).x;
        const float pad = std::clamp((ImGui::GetContentRegionAvail().x - 2 * gap - words) / 3 - 1, 0.f, 2.f * em);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, ImGui::GetStyle().FramePadding.y});
        for (int i = 0; i < loadout::Presets; ++i) {
            if (i) ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, current == i ? fade(p.accent, 65) : p.raised);
            if (ImGui::Button(loadout::presets[i].name, {ImGui::CalcTextSize(loadout::presets[i].name).x + pad, 1.9f * em})) {
                act.load = loadout::presets[i].load;
                act.reload = true;
            }
            ImGui::PopStyleColor();
        }
        ImGui::PopStyleVar();
        const char* why = fit == loadout::TankKiller ? "mostly tanks" : fit == loadout::BunkerBuster ? "bunkers ahead" : "mixed enemy";
        text(current == fit ? p.muted : p.gold, fmt("Suggested: %s, %s", loadout::presets[fit].name, why));
        for (int r = 0; r < loadout::Rounds; ++r) {
            ImGui::PushID(r);
            auto step = [&](const char* sign, int by) {
                auto next = in.load;
                const bool can = next.change(r, by);
                ImGui::BeginDisabled(!can);
                ImGui::PushStyleColor(ImGuiCol_Button, p.raised);
                ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
                if (ImGui::Button(sign, {2.1f * em, 1.7f * em}) && can) {
                    act.load = next;
                    act.reload = true;
                }
                ImGui::PopItemFlag();
                ImGui::PopStyleColor();
                ImGui::EndDisabled();
            };
            const float x = ImGui::GetCursorPosX(), y = ImGui::GetCursorPosY();
            const float mid = y + (1.7f * em - ImGui::GetTextLineHeight()) * .5f;
            auto at = [&](float dx, Color c, const std::string& str) {
                ImGui::SameLine();
                ImGui::SetCursorPos({x + dx * em, mid});
                text(c, str);
            };
            step("-", -1);
            at(2.7f, p.ink, fmt("%2d", in.load.n[r]));
            ImGui::SameLine();
            ImGui::SetCursorPos({x + 4.3f * em, y});
            step("+", 1);
            at(7.f, p.ink, loadout::names[r]);
            at(10.3f, p.muted, loadout::uses[r]);
            ImGui::PopID();
        }
    };
    auto requisition = [&] {
        const int supportCp = in.coopLan ? 0 : spending::supportCost(board.support);
        const int extra = (s && !in.coopLan) ? spending::extraBudget(s->economy.commandPoints - supportCp) : 0;
        const int used = (s && !in.coopLan) ? std::max(0, board.reqSpent - board.reqBudget) : 0;
        if (board.useStockAllies) text(p.accent, "Random attachments");
        else if (s && !in.coopLan)
            text(p.accent, fmt("Task force   %d / %d pts (%d free)   %d / 3 platoons",
                               board.reqSpent, board.reqBudget + extra, board.reqBudget, board.reqCount));
        else
            text(p.accent, fmt("Task force     %d / %d %s     %d / 3 platoons", board.reqSpent,
                               board.reqBudget, board.reqBudget == 1 ? "point" : "points", board.reqCount));
        if (in.coopLan) {
            text(p.gold, "LAN co-op host: included task force budget, all 4 tanks, stock ammo, host recon & rest.");
            text(p.muted, "Disabled in co-op: extra CP requisition, barrage, air cover, ammo truck, rush repairs, short-handed platoon.");
        }
        const char* presets[] = {"Balanced", "Armor", "AA / AT", "Random"};
        for (int i = 0; i < 4; ++i) {
            if (i && ImGui::GetContentRegionAvail().x > 0 &&
                ImGui::GetItemRectMax().x + em * 6.5f < ImGui::GetWindowPos().x + ImGui::GetWindowWidth())
                ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, board.reqPresetIdx == i ? fade(p.accent, 65) : p.raised);
            if (ImGui::Button(presets[i], {5.4f * em, 1.9f * em})) act.preset = i;
            ImGui::PopStyleColor();
        }
        if (s && in.damaged && !in.coopLan) {
            bool rush = in.rushRepairs;
            ImGui::BeginDisabled(s->economy.salvage < spending::kRepairCost);
            if (ImGui::Checkbox(fmt("Rush repairs   /   %d salvage", spending::kRepairCost).c_str(), &rush))
                act.toggleRepairs = true;
            ImGui::EndDisabled();
            text(p.muted, fmt("%dh of repairs for all tanks. No time passes.", spending::kRepairHours));
        }
        if (board.useStockAllies)
            text(p.muted, "The game assigns up to two supporting platoons from your service branch.");
        else {
            text(p.muted, in.coopLan ? "Included budget only in LAN co-op. Click to add, right-click to remove."
                            : s ? fmt("Up to %d extra points at %d CP each. Right-click to remove.",
                                      spending::kMaxExtra, spending::kCpPerPoint)
                                : "Click to add a platoon. Right-click to remove one.");
            int cols = std::max(1, int(ImGui::GetContentRegionAvail().x / (15.5f * em)));
            if (ImGui::BeginTable("catalog", cols, ImGuiTableFlags_SizingStretchSame)) {
                for (int i = 0; i < in.units; ++i) {
                    const auto& unit = in.catalog[i];
                    int n = std::count(board.reqPids, board.reqPids + board.reqCount, unit.pid);
                    const int over = std::max(0, board.reqSpent + unit.cost - board.reqBudget);
                    const int cp = in.coopLan ? 0 : (over - used) * spending::kCpPerPoint;
                    bool add = board.reqCount < 3 && over <= extra;
                    ImGui::TableNextColumn();
                    ImGui::PushID(unit.pid);
                    ImGui::PushStyleColor(ImGuiCol_Text, add && cp ? p.gold : n ? p.accent : add ? p.ink : p.muted);
                    ImGui::PushStyleColor(ImGuiCol_Button, n ? fade(p.accent, 30) : p.raised);
                    auto name = fmt("%s  %dp%s", unit.label, unit.cost, n ? fmt("  x%d", n).c_str() : "");
                    if (add && cp) name = fmt("%d CP  ", cp) + name;
                    // Keep the (2x)/(4x) platoon distinction in narrow columns.
                    if (ImGui::CalcTextSize(name.c_str()).x + 2 * ImGui::GetStyle().FramePadding.x >
                        ImGui::GetContentRegionAvail().x) {
                        name = fmt("%s %dp%s", unit.label, unit.cost, n ? fmt(" x%d", n).c_str() : "");
                        if (add && cp) name = fmt("%dCP ", cp) + name;
                    }
                    if (ImGui::Button(name.c_str(), {-1, 1.86f * em}) && add) {
                        act.pid = unit.pid;
                        act.delta = 1;
                    }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && n) {
                        act.pid = unit.pid;
                        act.delta = -1;
                    }
                    auto tip = fmt("%s   /   %s\n%d %s, %d attached", unit.label, unit.role, unit.cost,
                                   unit.cost == 1 ? "point" : "points", n);
                    if (in.coopLan && board.reqCount < 3 && over > 0)
                        tip += "\nExceeds included budget (extra CP requisition disabled in LAN co-op).";
                    else if (s && !in.coopLan && board.reqCount < 3 && cp)
                        tip += over > spending::kMaxExtra ? "\nExceeds the extra budget limit."
                             : fmt("\nAdding costs %d CP (%d CP total).", cp, over * spending::kCpPerPoint);
                    tooltip(tip);
                    ImGui::PopStyleColor(2);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }
        ammo();
        if (s && selected >= 0 && s->missions[selected].valid) {
            const auto& m = s->missions[selected];
            const int left = s->economy.commandPoints - supportCp - used * spending::kCpPerPoint;
            const float bw = 9.2f * em;
            auto offer = [&](const char* name, int cost, bool on, const char* blocked, const std::string& note) {
                const bool can = on || (!blocked && left >= cost);
                ImGui::PushID(name);
                ImGui::BeginDisabled(!can);
                ImGui::PushStyleColor(ImGuiCol_Button, on ? fade(p.accent, 65) : p.raised);
                ImGui::PushStyleColor(ImGuiCol_Text, on ? p.accent : p.ink);
                const bool hit = ImGui::Button(fmt("%s  %s", name, on ? "ON" : fmt("%d CP", cost).c_str()).c_str(), {bw, 1.86f * em});
                ImGui::PopStyleColor(2);
                ImGui::EndDisabled();
                ImGui::PopID();
                ImGui::SameLine();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (1.86f * em - ImGui::GetTextLineHeight()) * .5f);
                text(on ? p.ink : p.muted, blocked && !on ? blocked : !can ? "Not enough CP" : note);
                return hit && can;
            };
            if (in.coopLan) {
                text(p.accent, "Host recon");
                const bool known = m.intelConfidence >= spending::kReconIntel;
                if (offer("Recon", spending::kReconCp, known, nullptr,
                          known ? "Exact enemy numbers, UAV over the battle"
                                : "Exact enemy numbers and a UAV. Paid now (host)") && !known)
                    act.recon = true;
                text(p.muted, "Barrage, air cover and ammo truck are disabled in LAN co-op.");
            } else {
                text(p.accent, "Battle support");
                if (offer("Barrage", spending::kBarrageCp, board.support & spending::Barrage, nullptr,
                          board.support & spending::Barrage ? "Guns fire early on. Hold until they lift"
                                                           : "155 mm guns shell the enemy early on"))
                    act.support = spending::Barrage;
                const int adds = board.coverAdds(o.difficulty);
                const auto threat = board.air.plan(o.difficulty, m.sectorIdx, m.opKind == 2);
                std::string cover = threat.pid ? fmt("Keeps %s away", threat.name()) : "";
                if (adds) cover += fmt(threat.pid ? ", %s join you" : "Attack %s join you", adds == 1 ? "helicopters" : "jets");
                if (offer("Air cover", spending::kAirCoverCp, board.support & spending::AirCover,
                          cover.empty() ? board.air.weather == FlightWeather::Storm ? "Storm. Nothing can fly"
                                        : o.difficulty >= OP_DIFF_HARD ? "No enemy air here. SAMs decide if NATO air can fly"
                                                                       : "No enemy air here, and NATO air is already coming"
                                        : nullptr, cover))
                    act.support = spending::AirCover;
                const bool known = m.intelConfidence >= spending::kReconIntel;
                if (offer("Recon", spending::kReconCp, known, nullptr,
                          known ? "Exact enemy numbers, UAV over the battle" : "Exact enemy numbers and a UAV. Paid now") && !known)
                    act.recon = true;
            }
        }
        if (s) {
            if (in.coopLan) {
                text(p.gold, fmt("Command points   %d CP (Host recon: %d CP)", int(s->economy.commandPoints), spending::kReconCp));
            } else {
                if (!in.damaged)
                    text(p.muted, fmt("Rush repairs cost %d salvage when tanks need work.", spending::kRepairCost));
                text(p.gold, fmt("Cost after battle   %d of %d CP   /   %d salvage",
                                 used * spending::kCpPerPoint + supportCp, int(s->economy.commandPoints), in.rushRepairs ? spending::kRepairCost : 0));
            }
            auto plural = [](int n, const char* one, const char* many) { return n == 1 ? one : many; };
            auto tb = computeTheaterBonuses(s->sectors, Side::Blue);
            if (!briefing) text(p.gold, fmt("Held assets: %d %s (+%d req %s, +%d CP/d)  |  %d %s (+%d%% intel)  |  %d %s",
                             tb.cities, plural(tb.cities, "City", "Cities"),
                             tb.reqBudgetBonus(), plural(tb.reqBudgetBonus(), "pt", "pts"), tb.dailyCpBonus(),
                             tb.airfields, plural(tb.airfields, "Airbase", "Airbases"), tb.intelBonus(),
                             tb.depots, plural(tb.depots, "Depot", "Depots")));
        }
        if (briefing) ImGui::Dummy({1, .3f * em});
    };
    if (page == TaskForce && !briefing) requisition();
    else {
        auto plural = [](int n, const char* one, const char* many) { return n == 1 ? one : many; };
        auto* cdl = ImGui::GetWindowDrawList();
        const float cw = std::max(12.f * em, ImGui::GetContentRegionAvail().x);
        const bool sharp = (theme == Terminal || theme == Classic1998);
        const float rad = sharp ? 0.f : .14f * em;
        const float sp = .48f * em;
        const Color cardBg = (theme == Classic1998) ? rgb(0x20271b) : p.raised;
        const Color innerBg = p.bg;
        const Color greenCol = (theme == Atlas) ? rgb(0x2d7a42) : rgb(0x78d980);
        const Color subLine = fade(p.line, 190);
        const Color softLine = fade(p.line, 130);
        auto drawCard = [&](float h) -> ImVec2 {
            ImVec2 pos = ImGui::GetCursorScreenPos();
            cdl->AddRectFilled(pos, {pos.x + cw, pos.y + h}, cardBg, rad);
            cdl->AddRect(pos, {pos.x + cw, pos.y + h}, subLine, rad, 0, 1.f);
            ImGui::Dummy({cw, h});
            return pos;
        };
        auto drawPill = [&](ImVec2 rightTop, const char* txt, Color fg, float fsScale = .68f, float maxW = 0.f) -> float {
            float fs = fsScale * em;
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, txt);
            if (maxW > 1.f * em && ts.x + .62f * em > maxW) {
                fs *= std::max(.72f, (maxW - .62f * em) / ts.x);
                ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, txt);
            }
            float pw = ts.x + .62f * em, ph = ts.y + .24f * em;
            ImVec2 p0{rightTop.x - pw, rightTop.y}, p1{rightTop.x, rightTop.y + ph};
            cdl->AddRectFilled(p0, p1, fade(fg, theme == Atlas ? 34 : 42), sharp ? 0.f : .1f * em);
            cdl->AddRect(p0, p1, fade(fg, 165), sharp ? 0.f : .1f * em, 0, 1.f);
            cdl->AddText(ImGui::GetFont(), fs, {p0.x + .31f * em, p0.y + .12f * em}, fg, txt);
            return pw;
        };
        auto drawTxt = [&](ImVec2 at, float fs, Color col, const char* txt, ImFont* f = nullptr) {
            cdl->AddText(f ? f : ImGui::GetFont(), fs, at, col, txt);
        };
        auto fitTxt = [&](ImVec2 at, float maxW, float fs, Color col, const char* txt, ImFont* f = nullptr) {
            ImFont* useF = f ? f : ImGui::GetFont();
            float tw = useF->CalcTextSizeA(fs, FLT_MAX, 0, txt).x;
            float useS = (tw > maxW && maxW > 8.f) ? fs * std::max(.74f, maxW / tw) : fs;
            std::string cut = txt;
            if (tw * useS / fs > maxW + 1 && maxW > 8.f) {
                while (cut.size() > 4 && useF->CalcTextSizeA(useS, FLT_MAX, 0, (cut + "...").c_str()).x > maxW) cut.pop_back();
                cut += "...";
            }
            cdl->AddText(useF, useS, at, col, cut.c_str());
        };
        auto txtW = [&](float fs, const char* txt, ImFont* f = nullptr) {
            return (f ? f : ImGui::GetFont())->CalcTextSizeA(fs, FLT_MAX, 0, txt).x;
        };
        auto addGap = [&](float g) { ImGui::Dummy({1, g}); };

        auto overview = [&] {
        if (s && selected >= 0) {
            const auto& m = s->missions[selected];
            const auto& sec = s->sectors[m.sectorIdx];
            const char* posture = missionPostureLabel(m.opKind);
            const int natoPct = std::clamp(int(sec.control), 0, 100);
            const int opforPct = 100 - natoPct;

            // --- Card 1: Objective, Landmark & Control Bar ---
            const bool reloc = (m.front != s->playerFront);
            const bool finale = isFinale(m);
            const bool hasLm = (in.preview && in.preview->landmarkTier > 0 && in.preview->landmarkName[0]);
            float c1H = (4.15f + (reloc ? 1.04f : 0.f) + (finale ? 1.08f : 0.f)) * em;
            ImVec2 c1 = drawCard(c1H);
            float cy = c1.y + .36f * em;

            Color postCol = (m.opKind == 2) ? p.blue : (m.opKind == 1) ? p.red : p.gold;
            const char* diffLbl = (o.difficulty == 2) ? "HARD" : (o.difficulty == 1) ? "MEDIUM" : "EASY";
            Color diffCol = (o.difficulty == 2) ? p.red : (o.difficulty == 1) ? p.gold : p.blue;
            float pillW = drawPill({c1.x + cw - sp, cy}, posture, postCol, .72f);
            float diffW = drawPill({c1.x + cw - sp - pillW - .32f * em, cy}, diffLbl, diffCol, .72f);
            fitTxt({c1.x + sp, cy - .04f * em}, cw - sp * 2.6f - pillW - diffW - .32f * em, 1.04f * em, p.accent, m.title, face.title);
            cy += 1.32f * em;

            std::string gridStr = fmt("Grid %04d %04d", sec.gx, sec.gz);
            float gw = txtW(.76f * em, gridStr.c_str());
            std::string subStr = hasLm
                ? fmt("%s  ·  %s", sectorKindName(sec.kind),
                      in.preview->landmarkBonus[0] ? in.preview->landmarkBonus : in.preview->landmarkName)
                : fmt("%s  ·  %s sector", sectorKindName(sec.kind), sec.name);
            const float subMaxW = std::max(4.f * em, cw - sp * 2.f - gw - 1.25f * em);
            // Clip + truncate cleanly so long landmark notes never collide into Grid XXXX XXXX.
            std::string subFit = subStr;
            if (txtW(.76f * em, subFit.c_str()) > subMaxW) {
                while (subFit.size() > 6 && txtW(.76f * em, (subFit + "...").c_str()) > subMaxW)
                    subFit.pop_back();
                subFit += "...";
            }
            drawTxt({c1.x + sp, cy}, .76f * em, hasLm && in.preview->landmarkTier >= 3 ? p.gold : p.muted, subFit.c_str());
            drawTxt({c1.x + cw - sp - gw, cy}, .76f * em, p.muted, gridStr.c_str());
            cy += 1.00f * em;

            if (reloc) {
                int fromIdx = activeSectorForFront(s->sectors, s->playerFront);
                const char* fromName = (fromIdx >= 0 && s->sectors[fromIdx].valid) ? s->sectors[fromIdx].name : nullptr;
                const char* unitName = (m.blueFormation < kMaxFormations && s->formations[m.blueFormation].valid)
                                           ? s->formations[m.blueFormation].name
                                           : nullptr;
                std::string relTxt = fromName
                    ? (unitName ? fmt("Redeploys your platoon: %s -> %s (with %s)", fromName, sec.name, unitName)
                                : fmt("Redeploys your platoon: %s -> %s", fromName, sec.name))
                    : (unitName ? fmt("Redeploys your platoon to %s (with %s)", sec.name, unitName)
                                : fmt("Redeploys your platoon to %s", sec.name));
                fitTxt({c1.x + sp, cy}, cw - sp * 2.f, .76f * em, p.gold, relTxt.c_str());
                cy += 1.04f * em;
            }
            if (finale) {
                fitTxt({c1.x + sp, cy}, cw - sp * 2.f, .78f * em, p.gold, "Win here and the war is over. The platoon must survive");
                cy += 1.08f * em;
            }

            std::string nLbl = fmt("NATO %d%%", natoPct), rLbl = fmt("OPFOR %d%%", opforPct);
            drawTxt({c1.x + sp, cy}, .72f * em, p.blue, nLbl.c_str());
            drawTxt({c1.x + cw - sp - txtW(.72f * em, rLbl.c_str()), cy}, .72f * em, p.red, rLbl.c_str());
            cy += .84f * em;
            float bx0 = c1.x + sp, bx1 = c1.x + cw - sp, by0 = cy, by1 = cy + .38f * em;
            cdl->AddRectFilled({bx0, by0}, {bx1, by1}, fade(p.red, 215));
            if (natoPct > 0) cdl->AddRectFilled({bx0, by0}, {bx0 + (bx1 - bx0) * (natoPct / 100.f), by1}, fade(p.blue, 240));
            cdl->AddRect({bx0, by0}, {bx1, by1}, softLine, 0.f, 0, 1.f);
            addGap(.18f * em);

            // --- Card 2: Forces VS Grid ---
            const float c2H = 3.40f * em;
            ImVec2 c2 = drawCard(c2H);
            const float vsGap = 1.65f * em;
            const float boxW = (cw - sp * 2.f - vsGap) * .5f;
            const float boxH = c2H - .62f * em;
            ImVec2 l0{c2.x + sp, c2.y + .31f * em}, l1{l0.x + boxW, l0.y + boxH};
            ImVec2 r0{l1.x + vsGap, l0.y}, r1{r0.x + boxW, l1.y};
            cdl->AddRectFilled(l0, l1, innerBg, rad);
            cdl->AddRect(l0, l1, softLine, rad, 0, 1.f);
            cdl->AddRectFilled(l0, {l0.x + 2.8f, l1.y}, p.blue);
            cdl->AddRectFilled(r0, r1, innerBg, rad);
            cdl->AddRect(r0, r1, softLine, rad, 0, 1.f);
            cdl->AddRectFilled(r0, {r0.x + 2.8f, r1.y}, p.red);
            float vsW = txtW(.70f * em, "VS");
            drawTxt({l1.x + (vsGap - vsW) * .5f, l0.y + (boxH - .70f * em) * .5f}, .70f * em, p.muted, "VS");

            drawTxt({l0.x + .45f * em, l0.y + .22f * em}, .66f * em, p.muted, "NATO");
            if (m.blueFormation < kMaxFormations) {
                const auto& bf = s->formations[m.blueFormation];
                fitTxt({l0.x + .45f * em, l0.y + .98f * em}, boxW - .75f * em, .86f * em, p.blue, bf.name, face.title);
                char bEst[72]{};
                formatForceEstimate(bf, 100, bEst, sizeof bEst, true);
                fitTxt({l0.x + .45f * em, l0.y + 2.02f * em}, boxW - .75f * em, .72f * em, p.muted, bEst);
            } else {
                drawTxt({l0.x + .45f * em, l0.y + .98f * em}, .86f * em, p.blue, "NATO Force", face.title);
                drawTxt({l0.x + .45f * em, l0.y + 2.02f * em}, .74f * em, p.muted, "Standby");
            }
            if (m.redFormation < kMaxFormations) {
                const auto& rf = s->formations[m.redFormation];
                std::string rHdr = fmt("OPFOR (%s · %d%% INTEL)", formationThreatBadge(rf), m.intelConfidence);
                fitTxt({r0.x + .45f * em, r0.y + .22f * em}, boxW - .75f * em, .64f * em, p.muted, rHdr.c_str());
                fitTxt({r0.x + .45f * em, r0.y + .98f * em}, boxW - .75f * em, .86f * em, p.red, rf.name, face.title);
                char rEst[72]{};
                formatForceEstimate(rf, m.intelConfidence, rEst, sizeof rEst, true);
                fitTxt({r0.x + .45f * em, r0.y + 2.02f * em}, boxW - .75f * em, .72f * em, p.muted, rEst);
            } else {
                std::string rHdr = fmt("OPFOR · %d%% INTEL", m.intelConfidence);
                fitTxt({r0.x + .45f * em, r0.y + .22f * em}, boxW - .75f * em, .66f * em, p.muted, rHdr.c_str());
                drawTxt({r0.x + .45f * em, r0.y + .98f * em}, .86f * em, p.red, "OPFOR", face.title);
                drawTxt({r0.x + .45f * em, r0.y + 2.02f * em}, .74f * em, p.muted, "Unknown");
            }
            addGap(.18f * em);

            // --- Card 3: Stakes (Win / Ignore) & Held Asset Tiles ---
            auto tb = computeTheaterBonuses(s->sectors, Side::Blue);
            const float c3H = 6.33f * em;
            ImVec2 c3 = drawCard(c3H);
            const float stGap = .42f * em;
            const float stW = (cw - sp * 2.f - stGap) * .5f;
            const float stH = 2.18f * em;
            ImVec2 w0{c3.x + sp, c3.y + .32f * em}, w1{w0.x + stW, w0.y + stH};
            ImVec2 m0{w1.x + stGap, w0.y}, m1{m0.x + stW, w1.y};
            cdl->AddRectFilled(w0, w1, fade(greenCol, theme == Atlas ? 22 : 24), rad);
            cdl->AddRect(w0, w1, softLine, rad, 0, 1.f);
            cdl->AddRectFilled(w0, {w0.x + 2.8f, w1.y}, greenCol);
            drawTxt({w0.x + .45f * em, w0.y + .26f * em}, .68f * em, greenCol, "WIN");
            std::string winStr = (m.opKind == 2) ? fmt("+%d CP · Hold sector", m.rewardCp)
                               : (m.opKind == 1) ? fmt("+%d CP · %s", m.rewardCp, raidBenefit(o.opKind))
                                                 : fmt("+%d CP · Push front", m.rewardCp);
            fitTxt({w0.x + .45f * em, w0.y + 1.16f * em}, stW - .75f * em, .78f * em, p.ink, winStr.c_str());

            cdl->AddRectFilled(m0, m1, fade(p.red, theme == Atlas ? 18 : 22), rad);
            cdl->AddRect(m0, m1, softLine, rad, 0, 1.f);
            cdl->AddRectFilled(m0, {m0.x + 2.8f, m1.y}, p.red);
            drawTxt({m0.x + .45f * em, m0.y + .26f * em}, .68f * em, p.red, "IGNORE");
            std::string igStr = m.consequence;
            if (igStr.rfind("Ignore: ", 0) == 0) igStr.erase(0, 8);
            fitTxt({m0.x + .45f * em, m0.y + 1.16f * em}, stW - .75f * em, .78f * em, p.ink, igStr.c_str());

            // 3 Held-Asset stat tiles
            const float tileGap = .36f * em;
            const float tileW = (cw - sp * 2.f - tileGap * 2.f) / 3.f;
            drawTxt({c3.x + sp, w1.y + .30f * em}, .66f * em, p.muted, "SECTORS NATO HOLDS ACROSS THE MAP");
            const float tileY = w1.y + 1.23f * em;
            const float tileH = 2.28f * em;
            struct Tile { std::string v, k; };
            Tile tiles[3] = {
                {fmt("%d %s", tb.cities, plural(tb.cities, "City", "Cities")),
                 fmt("+%d req %s · +%d CP/d", tb.reqBudgetBonus(), plural(tb.reqBudgetBonus(), "pt", "pts"), tb.dailyCpBonus())},
                {fmt("%d %s", tb.airfields, plural(tb.airfields, "Airbase", "Airbases")),
                 tb.airfields > 0 ? fmt("+%d%% intel", tb.intelBonus()) : "No bonus"},
                {fmt("%d %s", tb.depots, plural(tb.depots, "Depot", "Depots")),
                 tb.depots > 0 ? "In supply" : "Low supply"},
            };
            for (int ti = 0; ti < 3; ++ti) {
                ImVec2 t0{c3.x + sp + ti * (tileW + tileGap), tileY}, t1{t0.x + tileW, t0.y + tileH};
                cdl->AddRectFilled(t0, t1, innerBg, rad);
                cdl->AddRect(t0, t1, softLine, rad, 0, 1.f);
                float vw = txtW(.86f * em, tiles[ti].v.c_str(), face.title);
                drawTxt({t0.x + std::max(.2f * em, (tileW - vw) * .5f), t0.y + .32f * em}, .86f * em, p.ink,
                        tiles[ti].v.c_str(), face.title);
                float kw = txtW(.68f * em, tiles[ti].k.c_str());
                fitTxt({t0.x + std::max(.2f * em, (tileW - kw) * .5f), t0.y + 1.32f * em}, tileW - .4f * em, .68f * em,
                       p.muted, tiles[ti].k.c_str());
            }
            addGap(.18f * em);
        } else {
            // Non-dynamic stock director offer card
            float c1H = 6.2f * em;
            ImVec2 c1 = drawCard(c1H);
            float cy = c1.y + .42f * em;
            Color postCol = board.isDefense ? p.blue : p.gold;
            float pillW = drawPill({c1.x + cw - sp, cy}, board.isDefense ? "DEFENSE" : "OFFENSE", postCol, .70f);
            fitTxt({c1.x + sp, cy - .04f * em}, cw - sp * 2.4f - pillW, 1.04f * em, p.accent, o.title, face.title);
            cy += 1.38f * em;
            if (board.postureReason[0]) {
                fitTxt({c1.x + sp, cy}, cw - sp * 2.f, .76f * em, p.muted, board.postureReason);
                cy += 1.05f * em;
            }
            std::string tStr = fmt("Objective: %s", o.landmark);
            std::string gStr = fmt("Grid %d %d", o.objGridX, o.objGridZ);
            float gw = txtW(.74f * em, gStr.c_str());
            fitTxt({c1.x + sp, cy}, cw - sp * 2.4f - gw, .76f * em, p.ink, tStr.c_str());
            drawTxt({c1.x + cw - sp - gw, cy}, .74f * em, p.muted, gStr.c_str());
            cy += 1.05f * em;
            if (o.hvts[0]) { fitTxt({c1.x + sp, cy}, cw - sp * 2.f, .74f * em, p.red, fmt("Targets: %s", o.hvts).c_str()); cy += 1.0f * em; }
            if (o.rewardNote[0]) fitTxt({c1.x + sp, cy}, cw - sp * 2.f, .74f * em, greenCol, fmt("Reward: %s", o.rewardNote).c_str());
            addGap(.38f * em);
        }

        };

        // --- Card 4: what the commander needs, grouped (no global IADS / Last op dupes) ---
        auto orders = [&] {
        enum Group { Goals, Enemy, Support, Situation, Groups };
        struct Ev { Group group; Color col; std::string msg, note; };
        std::vector<Ev> events;
        auto add = [&](Group g, Color col, std::string msg, std::string note = "") { events.push_back({g, col, std::move(msg), std::move(note)}); };
        auto battles = [&](int n) { return fmt("%d %s", n, plural(n, "battle", "battles")); };
        const bool holdFallback = (s && selected >= 0 && s->missions[selected].opKind == 2 && o.opKind != 6 && o.opKind != 9);
        const bool finalBattle = s && selected >= 0 && isFinale(s->missions[selected]) && o.difficulty == OP_DIFF_HARD;
        const bool storm = board.air.weather == FlightWeather::Storm;
        const char* supTxt = holdFallback ? "M109A6 artillery"
                           : finalBattle ? finalBattleSupport(finalBattleAir(o.airPolicy, storm), storm)
                           : (t.iadsStatus == 2 && t.iadsTurns > 0) ? "Air and artillery"
                           : (o.difficulty == OP_DIFF_HARD) ? "No air, SAMs active"
                           : (o.supportNote[0] ? o.supportNote : "Assigned fire support");
        Color supCol = finalBattle ? greenCol
                     : (t.iadsStatus == 2 && t.iadsTurns > 0) ? greenCol
                     : (t.iadsStatus == 1 && t.iadsTurns > 0) ? p.gold
                     : (o.difficulty == OP_DIFF_HARD && !(t.iadsStatus == 2 && t.iadsTurns > 0)) ? p.red
                                                                                                : p.ink;
        add(Support, supCol, supTxt);
        const auto& air = board.air;
        const bool cover = !in.coopLan && (board.support & spending::AirCover);
        const auto flight = air.plan(o.difficulty, s && selected >= 0 ? s->missions[selected].sectorIdx : o.opKind,
                                     s && selected >= 0 && s->missions[selected].opKind == 2, cover);
        // The Task force buttons show what is bought. Extra lines here would move them on every click.
        if (!briefing && !in.coopLan && board.support & spending::Barrage) add(Support, p.blue, "Opening barrage. Hold until it lifts");
        if (!briefing && !in.coopLan && cover && board.coverAdds(o.difficulty))
            add(Support, p.blue, board.coverAdds(o.difficulty) == 1 ? "Attack helicopters" : "Attack jets");
        if (!briefing && s && selected >= 0 && s->missions[selected].intelConfidence >= spending::kReconIntel)
            add(Support, p.blue, "Recon UAV overhead");
        if (air.weather == FlightWeather::Storm) add(Situation, p.gold, "Storm: all aircraft grounded");
        else if (air.weather == FlightWeather::Overcast) add(Situation, p.gold, "Low cloud: jets grounded, fewer enemy helicopters");
        std::string reserves;
        bool reservesReady = false;
        if (s && selected >= 0 && s->missions[selected].sectorIdx < kMaxSectors) {
            const auto& sec = s->sectors[s->missions[selected].sectorIdx];
            const bool attack = s->missions[selected].opKind != 2;
            const auto* plan = in.preview && in.preview->valid && in.preview->defending != attack ? in.preview : nullptr;
            char line[96] = "";
            if (attack && plan) {
                for (int i = 0; i < plan->goals.count; ++i) {
                    const auto& g = plan->goals.goals[i];
                    const std::string ground = plan->goals.sites() ? fmt("%d%% of ground", objectives::share(plan->goals, i)) : std::string();
                    const char* more = objectives::gain(g.type);
                    if (g.kind == objectives::Kind::Main) add(Goals, p.gold, fmt("Objective %d: %s", i + 1, g.name), ground);
                    else if (g.kind == objectives::Kind::Bunkers)
                        add(Goals, p.gold, fmt("Objective %d (optional): Bunkers", i + 1), sec.fortified ? "weakens sector" : "");
                    else add(Goals, p.gold, fmt("Objective %d (optional): %s", i + 1, g.name), more[0] ? ground + ", " + more : ground);
                }
                if (!in.coopLan && plan->goals.sites())
                    add(Support, p.blue, fmt("Ammo truck after objective %d", plan->goals.main() + 1), fmt("Ctrl+A, %d CP", spending::kResupplyCp));
                if (!plan->goals.count) add(Goals, p.gold, fmt("Objective: %s", sec.name));
                plan->line.describe(line, sizeof line, plan->intel());
                add(Enemy, plan->line.count ? p.red : p.muted, line);
                plan->line.describeCover(line, sizeof line, plan->intel());
                if (line[0]) add(Enemy, p.red, line);
            } else if (attack) {
                if (sec.fortified) add(Enemy, p.red, fmt("Dug in %d/3", sec.fortified));
            } else {
                add(Goals, p.gold, fmt("Hold %s", sec.name));
                if (plan) plan->line.describe(line, sizeof line, plan->intel());
                if (line[0]) add(Support, p.blue, std::string("Your line: ") + line);
                if (o.difficulty > OP_DIFF_EASY) {
                    if (!t.artyDisruptedTurns) add(Enemy, p.red, "Artillery on your line. Shoot and move");
                    add(Enemy, p.red, "BTRs on a flank, then a second wave");
                }
            }
            if (sec.damage) add(Situation, p.muted, fmt("Sector damage: %d%%", sec.damage));
            // OPFOR reserves behind the line.
            for (int r = 0; r < kMaxFormations; ++r) {
                const auto& rf = s->formations[r];
                if (!rf.valid || rf.side != uint8_t(Side::Red) || rf.front != kFrontReserve || rf.totalAlive() <= 0)
                    continue;
                if (!reserves.empty()) reserves += ", ";
                reserves += rf.name;
                reservesReady |= rf.canAttack();
            }
        }
        add(Enemy, flight.pid ? p.red : flight.intercepted ? greenCol : p.muted,
            fmt("Air: %s", flight.intercepted && cover ? "held off by your air cover" : flight.name()));
        if (!reserves.empty()) add(Enemy, reservesReady ? p.red : p.muted, "Reserves: " + reserves);
        if (t.artyDisruptedTurns) add(Enemy, greenCol, "Artillery down", battles(t.artyDisruptedTurns));
        if (t.fuelDegradedTurns) add(Enemy, greenCol, "Short of fuel", battles(t.fuelDegradedTurns));
        else if (s && s->fuelShort(Side::Red)) add(Enemy, greenCol, "Short of fuel", "stock is low");
        if (s && s->fuelShort(Side::Blue)) add(Support, p.gold, "NATO is short of fuel", "1 point less");
        if (t.airbaseControlTurns) add(Support, p.blue, "Airbase support", battles(t.airbaseControlTurns));
        if (t.reconIntelTurns) add(Support, p.blue, "Recon UAV available", battles(t.reconIntelTurns));
        if (s && s->economy.lastEventText[0]) add(Situation, p.muted, s->economy.lastEventText);

        const char* heads[Groups] = {"OBJECTIVES", "ENEMY", "SUPPORT", "SITUATION"};
        int used = 0;
        for (int g = 0; g < Groups; ++g)
            used += std::any_of(events.begin(), events.end(), [&](const Ev& e) { return e.group == g; });
        const float evRowH = 1.10f * em, headH = 1.05f * em, groupGap = .34f * em;
        ImVec2 c4 = drawCard(.60f * em + used * headH + (used - 1) * groupGap + events.size() * evRowH);
        float ey = c4.y + .30f * em;
        for (int g = 0; g < Groups; ++g) {
            bool any = false;
            for (const auto& ev : events) {
                if (ev.group != g) continue;
                if (!any) { drawTxt({c4.x + sp, ey + .08f * em}, .70f * em, p.muted, heads[g]); ey += headH; any = true; }
                cdl->AddRectFilled({c4.x + sp, ey}, {c4.x + cw - sp, ey + evRowH}, innerBg);
                const float x = c4.x + sp + .42f * em, nw = ev.note.empty() ? 0 : txtW(.70f * em, ev.note.c_str());
                fitTxt({x, ey + .15f * em}, cw - sp * 2.f - .84f * em - (nw ? nw + .6f * em : 0), .76f * em, ev.col, ev.msg.c_str());
                if (nw) drawTxt({c4.x + cw - sp - .42f * em - nw, ey + .18f * em}, .70f * em, p.muted, ev.note.c_str());
                ey += evRowH;
            }
            if (any) ey += groupGap;
        }
        };
        // Orders lead the Task force page, then what to bring, then the background.
        if (briefing) {
            orders();
            ImGui::Dummy({1, .3f * em});
            requisition();
            overview();
        } else {
            overview();
            orders();
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

// NATO against the enemy over the whole war, one measure at a time. The enemy's figures are
// estimates, except for the sectors, which anyone can count on the map.
void Screen::intel(Box b) {
    const float e = em;
    fill(b, p.panel);
    outline(b, p.line);
    const float pad = .8f * e;
    b = {b.x + pad, b.y + .6f * e, b.w - 2 * pad, b.h - 1.1f * e};
    static const char* const names[] = {"Fuel", "Vehicles", "Supply", "Sectors"};
    const float tw = std::min(6.4f * e, b.w / 4);
    for (int i = 0; i < 4; ++i)
        if (button({b.x + i * tw, b.y, tw - .21f * e, 1.95f * e}, names[i], names[i], int(measure) == i)) measure = Measure(i);
    if (b.w - 4 * tw > 9 * e)
        label({b.x + 4 * tw, b.y, b.w - 4 * tw, 1.95f * e}, fmt("Intel %d%%", s->economy.intelAccuracy), p.muted, .95f, false, 1);
    tooltip("Click a measure to graph it. Better intel narrows the shaded estimate of the enemy.");

    const auto& ledger = s->ledger;
    const uint32_t key = s->campaignKey ^ (0x51ed27u * uint32_t(measure + 1));
    // The record up to the last update, and the situation as it is now.
    std::vector<WarSample> rows(ledger.samples, ledger.samples + ledger.count);
    const auto now = s->sample();
    if (!rows.empty() && rows.back().tick >= now.tick) rows.pop_back();
    rows.push_back(now);
    auto value = [&](const WarSample& r, int side) {
        return float(measure == Fuel ? r.fuel[side] : measure == Vehicles ? r.vehicles[side]
                     : measure == Supply ? r.supply[side] : r.sectors[side]);
    };
    float most = 0;
    for (const auto& r : rows) most = std::max({most, value(r, 0), value(r, 1)});
    const float top = measure == Vehicles ? std::max(40.f, std::ceil(most * 1.12f / 40) * 40) : measure == Sectors ? 20.f : 100.f;
    auto enemy = [&](const WarSample& r) {
        const float v = value(r, 1);
        return measure == Sectors ? Estimate{v, v, v} : estimate(v, measure == Vehicles ? most : top, r.intel, key, r.tick);
    };
    const char* unit = measure == Fuel || measure == Supply ? "%" : "";
    auto range = [&](const Estimate& v) {
        const int lo = int(std::lround(v.lo)), hi = int(std::lround(v.hi));
        return lo == hi ? fmt("%d%s", lo, unit) : fmt("%d to %d%s", lo, hi, unit);
    };

    // What it means, first.
    float y = b.y + 2.25f * e;
    auto line = [&](Color c, const std::string& text, float scale = 1) {
        label({b.x, y, b.w, 1.4f * e}, text, c, scale);
        y += 1.4f * e;
    };
    const Color warn = p.gold;
    if (measure == Fuel) {
        const int daily = fuel::flow(s->sectors, s->formations, s->theaterId, Side::Red).net() * 4 / 10;
        const int turns = s->theater.fuelDegradedTurns;
        if (turns) line(p.ink, fmt("Your raid leaves the enemy short of fuel for %d more %s.", turns, turns == 1 ? "battle" : "battles"));
        else if (s->fuelShort(Side::Red)) line(p.ink, "The enemy is short of fuel.");
        else if (daily <= -3) line(p.ink, fmt("The enemy burns about %d%% a day more than it gets.", (1 - daily) / 3 * 3));
        else line(p.ink, "The enemy gets the fuel it needs. Take its fuel sites or raid them.");
        if (s->fuelShort(Side::Blue)) line(warn, "NATO is short too: slow refits, and 1 point less for allies.");
        else line(p.muted, "Short means slow refits, and for the enemy older tanks and fewer aircraft.", .94f);
    } else if (measure == Vehicles) line(p.muted, "All tanks and carriers left, reserves included.");
    else if (measure == Supply) line(p.muted, "Units under 55% get no replacement vehicles.");
    else line(p.muted, "NATO needs 15 to fight for the capital. At 15 the enemy wins.");
    y += .8f * e;

    // Rows under the graph.
    struct Row { std::string name, note; };
    std::vector<Row> cols[3];
    const char* heads[3] = {"NATO", "Contested", "Enemy"};
    const Color tint[3] = {p.blue, p.gold, p.red};
    auto columnOf = [](const Sector& sec) { return sec.owner == uint8_t(SectorOwner::Blue) ? 0 : sec.owner == uint8_t(SectorOwner::Red) ? 2 : 1; };
    if (measure == Fuel) {
        for (int i = 0; i < kMaxSectors; ++i) {
            const auto from = fuel::source(s->sectors[i], s->theaterId, i);
            if (from == fuel::Source::None) continue;
            cols[columnOf(s->sectors[i])].push_back({s->sectors[i].name, from == fuel::Source::Refinery ? "double" : ""});
        }
        for (auto& c : cols) if (c.empty()) c.push_back({"No fuel sites", ""});
    } else if (measure == Sectors) {
        static const SectorKind kinds[] = {SectorKind::City, SectorKind::Airfield, SectorKind::Depot, SectorKind::Crossing, SectorKind::Ridge, SectorKind::Town};
        static const char* const plural[] = {"Cities", "Airfields", "Depots", "Junctions", "Ridges", "Towns"};
        for (int k = 0; k < 6; ++k) {
            int n[3]{};
            for (const auto& sec : s->sectors) if (sec.valid && sec.kind == uint8_t(kinds[k])) ++n[columnOf(sec)];
            for (int c = 0; c < 3; ++c) if (n[0] + n[1] + n[2]) cols[c].push_back({plural[k], fmt("%d", n[c])});
        }
    } else {
        for (int i = 0; i < kMaxFormations; ++i) {
            const auto& f = s->formations[i];
            if (!f.valid || f.side > 1) continue;
            const bool red = f.side == uint8_t(Side::Red);
            const int full = measure == Vehicles ? f.totalMax() : 100;
            int n = measure == Vehicles ? f.totalAlive() : f.supply;
            std::string note = !f.totalAlive() ? "destroyed" : measure == Vehicles ? fmt("%d of %d", n, full) : fmt("%d%%", n);
            if (red && f.totalAlive()) {
                n = std::max(1, int(std::lround(estimate(float(n), float(full), s->economy.intelAccuracy, key + 97u * uint32_t(i + 1), now.tick).mid)));
                note = s->economy.intelAccuracy >= 98 ? note : measure == Vehicles ? fmt("about %d of %d", n, full) : fmt("about %d%%", n);
            }
            cols[red ? 2 : 0].push_back({f.name, note});
        }
    }
    const bool three = !cols[1].empty();
    size_t deep = 0;
    for (const auto& c : cols) deep = std::max(deep, c.size());
    const float rowH = 1.22f * e, bottom = b.y + b.h;
    const float under = std::min((float(deep) + 1.25f) * rowH, (bottom - y) * .52f);

    // The graph. One axis, days along the bottom.
    const float axis = 2.5f * e, side = std::min(9.2f * e, b.w * .27f);
    const Box g{b.x + axis, y + .3f * e, b.w - axis - side, bottom - y - under - 2.3f * e};
    if (g.h < 3 * e || g.w < 6 * e) return;
    const int first = rows.front().tick, last = std::max(int(now.tick), first + 4);
    auto X = [&](float tick) { return g.x + g.w * (tick - first) / float(last - first); };
    auto Y = [&](float v) { return g.y + g.h * (1 - std::clamp(v / top, 0.f, 1.f)); };
    const int steps = measure == Sectors ? 4 : g.h > 8 * e ? 4 : 2;
    for (int i = 0; i <= steps; ++i) {
        const float v = top * i / steps;
        dl->AddLine({g.x, Y(v)}, {g.x + g.w, Y(v)}, i ? fade(p.line, 120) : p.muted, 1);
        label({b.x, Y(v) - .6f * e, axis - .45f * e, 1.2f * e}, fmt("%.0f%s", v, unit), p.muted, .8f, false, 1);
    }
    const int days = (last - first) / 4, every = std::max(1, int(std::ceil(days * 4.2f * e / g.w)));
    for (int t = (first + 3) / 4 * 4; t <= last; t += 4 * every)
        label({X(float(t)) - 2 * e, g.y + g.h + .15f * e, 4 * e, 1.2f * e}, fmt("Day %d", t / 4 + 1), p.muted, .8f, false, .5f);
    auto mark = [&](float v, const char* text) {
        for (float x = g.x; x < g.x + g.w; x += .9f * e) dl->AddLine({x, Y(v)}, {std::min(x + .5f * e, g.x + g.w), Y(v)}, p.gold, std::max(1.f, .07f * e));
        label({g.x + .3f * e, Y(v) + .05f * e, g.w * .5f, 1.1f * e}, text, p.muted, .8f);
    };
    if (measure == Fuel) mark(fuel::kShort / 10.f, "Short of fuel");
    if (measure == Sectors) mark(15, "15 sectors");
    const float thick = std::max(2.f, .13f * e);
    for (size_t i = 1; i < rows.size(); ++i) {
        const auto a = enemy(rows[i - 1]), z = enemy(rows[i]);
        const float x0 = X(rows[i - 1].tick), x1 = X(rows[i].tick);
        if (z.hi > z.lo || a.hi > a.lo) dl->AddQuadFilled({x0, Y(a.hi)}, {x1, Y(z.hi)}, {x1, Y(z.lo)}, {x0, Y(a.lo)}, fade(p.red, 50));
    }
    for (size_t i = 1; i < rows.size(); ++i) {
        const float x0 = X(rows[i - 1].tick), x1 = X(rows[i].tick);
        dl->AddLine({x0, Y(enemy(rows[i - 1]).mid)}, {x1, Y(enemy(rows[i]).mid)}, p.red, thick);
        dl->AddLine({x0, Y(value(rows[i - 1], 0))}, {x1, Y(value(rows[i], 0))}, p.blue, thick);
    }
    const auto guess = enemy(now);
    const float xe = X(now.tick);
    if (guess.hi > guess.lo) dl->AddLine({xe, Y(guess.lo)}, {xe, Y(guess.hi)}, p.red, std::max(1.f, .07f * e));
    for (auto [v, c] : {std::pair{guess.mid, p.red}, std::pair{value(now, 0), p.blue}}) {
        dl->AddCircleFilled({xe, Y(v)}, .36f * e, p.panel, 16);
        dl->AddCircleFilled({xe, Y(v)}, .27f * e, c, 16);
    }
    // Names at the ends of the lines, kept apart when the lines meet.
    float yb = Y(value(now, 0)), yr = Y(guess.mid);
    const float need = 2.5f * e;
    if (std::abs(yb - yr) < need) {
        const float mid = std::clamp((yb + yr) * .5f, g.y + need * .5f, g.y + g.h - need * .5f), up = yb <= yr ? -.5f : .5f;
        yb = mid + up * need;
        yr = mid - up * need;
    }
    const float xl = g.x + g.w + .8f * e;
    auto name = [&](float at, Color c, const char* who, const std::string& what) {
        fill({xl, at - 1.05f * e, .22f * e, 2.1f * e}, c);
        label({xl + .5f * e, at - 1.2f * e, side - 1.4f * e, 1.2f * e}, who, p.muted, .85f);
        label({xl + .5f * e, at - .1f * e, side - 1.4f * e, 1.3f * e}, what, p.ink, 1, true);
    };
    name(yb, p.blue, "NATO", fmt("%.0f%s", value(now, 0), unit));
    name(yr, p.red, guess.hi > guess.lo ? "Enemy, estimated" : "Enemy", range(guess));
    if (rows.size() < 3) label({g.x, g.y + .3f * e, g.w, 1.3f * e}, "The graph fills in as the war goes on.", p.muted, .9f, false, .5f);

    // Read off any day.
    ImGui::SetCursorScreenPos(g.pos());
    ImGui::InvisibleButton("graph", {g.w, g.h});
    if (ImGui::IsItemHovered()) {
        const float mx = ImGui::GetMousePos().x;
        size_t at = 0;
        for (size_t i = 1; i < rows.size(); ++i) if (std::abs(X(rows[i].tick) - mx) < std::abs(X(rows[at].tick) - mx)) at = i;
        const auto& r = rows[at];
        const float x = X(r.tick);
        dl->AddLine({x, g.y}, {x, g.y + g.h}, fade(p.ink, 130), 1);
        for (auto [v, c] : {std::pair{enemy(r).mid, p.red}, std::pair{value(r, 0), p.blue}}) {
            dl->AddCircleFilled({x, Y(v)}, .36f * e, p.panel, 16);
            dl->AddCircleFilled({x, Y(v)}, .27f * e, c, 16);
        }
        tooltip(fmt("Day %d, %02d:00\nNATO   %.0f%s\nEnemy   %s%s", r.tick / 4 + 1, r.tick % 4 * 6, value(r, 0), unit, range(enemy(r)).c_str(),
                    measure == Sectors ? "" : fmt("   (%d%% intel)", r.intel).c_str()));
    }

    // Where it comes from.
    y = bottom - under;
    const int n = three ? 3 : 2;
    const float cw = b.w / n;
    for (int c = 0, slot = 0; c < 3; ++c) {
        if (c == 1 && !three) continue;
        const float x = b.x + cw * slot++, w = cw - (slot < n ? 1.1f * e : 0);
        fill({x, y + .3f * rowH, .5f * e, .5f * e}, tint[c]);
        label({x + .85f * e, y, w - .85f * e, rowH}, measure == Fuel ? fmt("%s fuel sites", heads[c]) : heads[c], p.ink, .95f, true);
        fill({x, y + rowH * 1.08f, w, 1}, p.line);
        const int room = int((bottom - y - rowH * 1.2f) / rowH + .01f), count = int(cols[c].size());
        for (int i = 0; i < std::min(room, count); ++i) {
            const auto& r = cols[c][i];
            const float ry = y + rowH * (1.2f + i);
            const bool cut = count > room && i == room - 1;
            label({x, ry, w * (r.note.empty() || cut ? 1.f : .62f), rowH}, cut ? fmt("and %d more", count - room + 1) : r.name, cut ? p.muted : p.ink, .9f);
            if (!cut) label({x + w * .62f, ry, w * .38f, rowH}, r.note, p.muted, .9f, false, 1);
        }
    }
}

void Screen::planning(Box b) {
    float e = em;
    bool narrow = b.w < 54 * e;
    float gap = .95f * e;
    float total = std::max(b.h, 31.5f * e);
    float mapHeight = total - 5.05f * e;
    float left = narrow ? b.w : std::min(b.w - 24 * e - gap, mapHeight * 1.27f);
    if (narrow)
        mapHeight = left * .91f;
    else
        mapHeight = std::min(mapHeight, left * 1.27f);
    float tab = std::min(5.6f * e, left * .158f);
    float x = b.x, y = b.y;
    for (int i = 0; i < 3; ++i) {
        if (i == 1 && selected < 0) continue;
        const char* titles[] = {"1. Map", "2. Task force", "Intel"};
        const Page target = i == 2 ? Intel : i ? TaskForce : Operations;
        float tw = tab * (i == 2 ? .74f : i ? 1.45f : 1.f);
        if (button({x, y, tw - .21f * e, 2.15f * e}, titles[i], titles[i], page == target)) page = target;
        x += tw;
    }
    auto& v = mapView;
    auto zoomButtons = [&](map::View& v, float zx, float bw, const char* whole) {
        if (button({zx, y, bw, 2.15f * e}, "out", "-")) v.magnify(.8f);
        if (button({zx + 1.1f * bw, y, 2.25f * bw, 2.15f * e}, "fit", v.zoom == 1 ? "Fit" : fmt("%.1fx", v.zoom))) v.fit();
        tooltip(whole);
        if (button({zx + 3.45f * bw, y, bw, 2.15f * e}, "in", "+")) v.magnify(1.25f);
    };
    if (page == TaskForce && in.preview && in.preview->valid) {
        const float bw = std::min(1.9f * e, (b.x + left - x) / 4.45f);
        zoomButtons(tacticalView, b.x + left - 4.45f * bw, bw,
                    "Fit the battle area. Drag to pan, scroll to zoom (Ctrl + scroll on small windows).");
    }
    if (page == TaskForce) {
        // The operation is settled by now, so its forces take the place of the list.
        // In a narrow window they come first and the map follows.
        Box side = narrow ? Box{b.x, b.y + 2.58f * e, left, 30 * e}
                          : Box{b.x + left + gap, b.y, b.w - left - gap, total - .25f * e};
        const float platoon = 6.2f * e;
        details({side.x, side.y, side.w, side.h - platoon - .27f * e});
        fill({side.x, side.y + side.h - platoon - .1f * e, side.w, 1}, p.line);
        crew({side.x, side.y + side.h - platoon, side.w, platoon});
        if (narrow) b.y += side.h + .5f * e;
    }
    if (page == Operations) {
        float available = b.x + left - x;
        float bw = std::min(1.9f * e, available / 4.45f);
        float zx = b.x + left - 4.45f * bw;
        if (zx - x > 6.4f * e) {
            float w = (zx - x) * .5f;
            if (button({x, y, w - .23f * e, 2.15f * e}, "units", "Units", v.units)) v.units = !v.units;
            tooltip("Show units at the front and in reserve");
            if (button({x + w, y, w - .23f * e, 2.15f * e}, "roads", "Roads", v.roads)) v.roads = !v.roads;
            tooltip("Roads and settlements");
        }
        zoomButtons(v, zx, bw, "Fit all sectors. Drag to pan, scroll to zoom (Ctrl + scroll on small windows), right-click to measure.");
        act.mission = map::draw(in, theme, v, {b.x, y + 2.58f * e}, {left, mapHeight}, e);
        y += mapHeight + 2.7f * e;
        int blue, red, cont;
        countSectorControl(s->sectors, blue, red, cont);
        label({b.x, y, left * .24f, 2.02f * e}, fmt(left >= 34 * e ? "NATO  %d sectors" : "NATO  %d", blue), p.blue, 1, true);
        label({b.x + left * .24f, y, left * .52f, 2.02f * e}, fmt("Contested  %d", cont), p.gold, 1, true, .5f);
        label({b.x + left * .76f, y, left * .24f, 2.02f * e}, fmt(left >= 34 * e ? "OPFOR  %d sectors" : "OPFOR  %d", red), p.red, 1, true, 1);
    } else if (page == Intel) {
        intel({b.x, b.y + 2.58f * e, left, mapHeight + 2.04f * e});
    } else if (in.preview && in.preview->valid) {
        // 1:1 locked 1:50,000 NATO tactical battle-box preview (matches exact F3 map box!).
        map::drawTactical(in, *in.preview, theme, tacticalView, {b.x, b.y + 2.58f * e}, {left, mapHeight}, e);
        y = b.y + mapHeight + 2.7f * e;
        const auto& L = *in.preview;
        label({b.x, y, left * .34f, 2.02f * e}, fmt("START  %04d %04d", L.blueGridX, L.blueGridZ), p.blue, .96f, true);
        label({b.x + left * .34f, y, left * .32f, 2.02f * e}, L.defending ? "HOLD THIS LINE" : L.goals.count ? fmt("%d OBJECTIVES", L.goals.count) : "ATTACK", p.gold, .96f, true, .5f);
        label({b.x + left * .66f, y, left * .34f, 2.02f * e}, fmt("OBJ  %04d %04d", L.objGridX, L.objGridZ), p.gold, .96f, true, 1);
    } else if (page == TaskForce) {
        map::draw(in, theme, v, {b.x, b.y + 2.58f * e}, {left, mapHeight}, e);
    } else
        details({b.x, b.y + 2.58f * e, left, mapHeight + 2.04f * e});
    float right = narrow ? b.w : b.w - left - gap;
    x = narrow ? b.x : b.x + left + gap;
    y = narrow ? b.y + mapHeight + 5.1f * e : b.y;
    if (page == TaskForce) {
        ImGui::SetCursorScreenPos({b.x, narrow ? b.y + mapHeight + 5 * e : b.y + total - .1f * e});
        ImGui::Dummy({1, 1});
        return;
    }
    bool briefed = false;
    if (selected >= 0 && !narrow && right >= 53 * e) {
        float listWidth = std::max(29 * e, right * .51f);
        float briefingX = x + listWidth + gap, briefingW = right - listWidth - gap;
        label({briefingX, y, briefingW, 2.35f * e}, "Briefing", p.ink, 1.35f, true);
        details({briefingX, y + 2.7f * e, briefingW, total - 2.95f * e});
        right = listWidth;
        briefed = true;
    }
    // The briefing beside the list already says what ignoring the operation costs.
    const bool showIgnored = selected >= 0 && !briefed;
    const bool showStats = !statsInHeader;
    const int newsRows = !board.theater.lastAfterAction[0] ? 0 : std::max(0, 2 - int(showIgnored) - int(showStats));
    const float under = (showIgnored + showStats + newsRows) * 1.52f * e;
    float missionH = total - 8.91f * e - under;
    int before = act.mission;
    missions({x, y, right, missionH});
    if (act.mission >= 0) v.measuring = false;
    if (act.mission >= 0 && act.mission != before && v.zoom > 1) {
        auto& sector = s->sectors[s->missions[act.mission].sectorIdx];
        v.center = {sector.gx * .1f, sector.gz * .1f};
    }
    y += missionH + .12f * e;
    if (showIgnored) {
        auto& m = s->missions[selected];
        label({x, y, right, 1.5f * e},
              m.expiryPenalty ? fmt("If ignored, NATO loses %d%% control", m.expiryPenalty)
                              : isFinale(m) ? "Win here and the war is over" : "Allied units can hold this sector",
              p.gold, .99f);
        y += 1.52f * e;
    }
    if (newsRows) lastBattle({x, y, right, newsRows * 1.5f * e}, newsRows);
    y += newsRows * 1.52f * e;
    if (showStats) {
        resourceLine({x, y, right, 1.43f * e}, p.muted, .98f, 0);
        y += 1.52f * e;
    }
    y += .15f * e;
    fill({x, y, right, 1}, p.line);
    crew({x, y, right, 8.4f * e});
    ImGui::SetCursorScreenPos({b.x, y + 8.38f * e});
    ImGui::Dummy({1, 1});
}

void Screen::body(Box b) {
    if (theme >= FieldMap && s) return planning(b);
    float e = em;
    bool stack = b.w < 55 * e;
    float left = stack ? b.w : std::floor(b.w * .615f);
    float right = stack ? b.w : b.w - left - .92f * e;
    float height = std::max(23.8f * e, b.h - (s ? 7.05f * e : .35f * e));
    if (stack) height = 23.8f * e;
    float y = b.y;
    float w = std::min(7.45f * e, (left - .85f * e) / (s ? 4 : 2));
    float x = b.x;
    if (s) {
        if (button({x, y, w, 2.17f * e}, "map", "Map", page == Operations)) page = Operations;
        x += w + .25f * e;
    }
    if (selected >= 0 && button({x, y, w, 2.17f * e}, "brief", "Briefing", page == Briefing)) page = Briefing;
    x += w + .25f * e;
    if (selected >= 0 && button({x, y, w, 2.17f * e}, "force", "Task force", page == TaskForce)) page = TaskForce;
    x += w + .25f * e;
    if (s) {
        if (button({x, y, w, 2.17f * e}, "intel", "Intel", page == Intel)) page = Intel;
        x += w + .25f * e;
    }
    if (selected >= 0 && b.x + left - x >= 11.5f * e)
        label({x, y, b.x + left - x, 2.17f * e},
              board.useStockAllies ? "Random allies"
                                   : fmt("%d / %d pts    %d platoon%s", board.reqSpent,
                                         board.reqBudget + (s && !in.coopLan ? spending::extraBudget(s->economy.commandPoints - spending::supportCost(board.support)) : 0),
                                         board.reqCount, board.reqCount == 1 ? "" : "s"),
              p.muted, 1, false, 1);
    Box main{b.x, y + 2.7f * e, left, height - 2.7f * e};
    if (page == Operations && s) {
        main.h -= 2.28f * e;
        map(main);
        int blue, red, cont;
        countSectorControl(s->sectors, blue, red, cont);
        float yy = main.end().y;
        label({b.x, yy, left * .28f, 2.28f * e}, fmt(left >= 34 * e ? "NATO  %d sectors" : "NATO  %d", blue), p.blue, .98f, true);
        label({b.x + left * .28f, yy, left * .44f, 2.28f * e}, fmt("Contested  %d", cont), p.gold, .98f, true, .5f);
        label({b.x + left * .72f, yy, left * .28f, 2.28f * e}, fmt(left >= 34 * e ? "OPFOR  %d sectors" : "OPFOR  %d", red), p.red, .98f, true, 1);
    } else if (page == Intel && s)
        intel(main);
    else
        details(main);
    float mx = stack ? b.x : b.x + left + .92f * e;
    float my = stack ? y + height + .42f * e : y;
    missions({mx, my, right, height});
    y = my + height + .43f * e;
    if (s) {
        fill({b.x, y, b.w, 1}, p.line);
        y += .19f * e;
        crew({b.x, y, left, 6 * e});
        if (stack) y += (left < 33 * e ? 12.9f : 6.5f) * e;
        label({mx, y, right, 1.92f * e}, "Situation", p.ink, 1.2f, true);
        if (selected >= 0) {
            const auto& m = s->missions[selected];
            label({mx, y + 2.04f * e, right, 1.58f * e},
                  isFinale(m) ? std::string("Win here and the war is over")
                  : m.expiryPenalty ? fmt("If ignored, NATO loses %d%% control", m.expiryPenalty)
                                  : "Allied units can hold this sector",
                  p.gold, .99f);
        }
        if (statsInHeader) lastBattle({mx, y + 3.4f * e, right, 2.5f * e}, 2);
        else resourceLine({mx, y + 3.73f * e, right, 1.76f * e}, p.muted, .98f, 0);
    }
    ImGui::SetCursorScreenPos({b.x, y + (s ? 5.97f * e : 0)});
    ImGui::Dummy({1, 1});
}

void Screen::footer(Box b) {
    float e = em;
    fill(b, p.panel);
    fill({b.x, b.y, b.w, 1}, p.line);
    float pad = std::min(b.w * .03f, 1.1f * e);
    float w = std::min(b.w * .31f, 8.8f * e), h = 2.36f * e, y = b.mid().y - h * .5f;
    float primary = std::min(b.w * .56f, 14.4f * e);
    bool stepFlow = (s != nullptr && theme >= FieldMap);
    const char* backText = !stepFlow ? (w < 6 * e ? "Back" : "Back   Esc")
                         : (page == Operations) ? "Back   Esc"
                         :                        "<-  Map";
    const char* nextText = !stepFlow ? (primary < 11 * e ? "View orders" : "View orders    Enter")
                         : (page != TaskForce)  ? "Task force  ->"
                         :                        "Launch op    Enter";
    if (button({b.x + pad, y, w, h}, "back", backText)) {
        if (!stepFlow || page == Operations) act.cancel = true;
        else page = Operations;
    }
    if (s && selected < 0) return;
    std::string acceptText = nextText;
    if (s && !in.coopLan && (!stepFlow || page == TaskForce)) {
        const int cp = std::max(0, board.reqSpent - board.reqBudget) * spending::kCpPerPoint +
                       spending::supportCost(board.support);
        if (cp || in.rushRepairs) {
            acceptText = cp ? fmt("%d CP", cp) : "";
            if (in.rushRepairs) acceptText += fmt("%s%d salvage", cp ? " + " : "", spending::kRepairCost);
            if (primary >= 12 * e) acceptText = (stepFlow ? "Launch  " : "Orders  ") + acceptText;
        }
    }
    if (button({b.x + b.w - pad - primary, y, primary, h}, "accept", acceptText, false, true) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        if (!stepFlow || page == TaskForce) act.accept = true;
        else page = TaskForce;
    }
    float room = b.w - 2 * pad - w - primary - 2 * e, x = b.x + pad + w + e;
    const auto& o = board.offers[board.selectedIdx];
    int footGx = o.objGridX, footGz = o.objGridZ;
    const char* footTitle = o.title;
    const char* footPosture = board.isDefense ? "Defense" : "Offense";
    const char* footSupport = o.supportNote;
    if (s && selected >= 0 && s->missions[selected].valid && s->missions[selected].sectorIdx < kMaxSectors) {
        const auto& m = s->missions[selected];
        const auto& sec = s->sectors[m.sectorIdx];
        if (sec.valid && sec.gx > 0 && sec.gz > 0) { footGx = sec.gx; footGz = sec.gz; }
        footTitle = m.title;
    }
    if (s && theme >= FieldMap && room > 10.3f * e && footGx > 0 && footGz > 0) {
        room -= 10.3f * e;
        if (button({x + room + .4f * e, y, 9.9f * e, h}, "locate", "Show on map")) {
            page = Operations;
            mapView.center = {footGx * .1f, footGz * .1f};
            mapView.zoom = 3.f;
            mapView.measuring = false;
            scrollToMap = true;
        }
        tooltip(fmt("Centers the map on the objective at grid %04d %04d.", footGx, footGz));
    }
    if (room > 12 * e) {
        if (s) {
            // Only the operation the buttons act on. Its details are in the list and the briefing.
            label({x, y - .12f * e, room, 1.25f * e}, "SELECTED OPERATION", p.muted, .78f, true);
            label({x, y + 1.05f * e, room, 1.45f * e}, footTitle, p.accent, 1.12f, true);
        } else {
            label({x, y - .12f * e, room, 1.38f * e}, footTitle, p.ink, 1.08f, true);
            label({x, y + 1.25f * e, room, 1.21f * e}, fmt("%s   /   %s", footPosture, footSupport), p.muted, .94f);
        }
    }
}
} // namespace

void init() {
    auto fallback = ImGui::GetIO().Fonts->AddFontDefault();
    auto body = font("seguisb", 36, fallback);
    auto strong = font("segoeuib", 42, body);
    faces[0] = {body, strong};
    for (int i = FieldMap; i < StyleCount; ++i)
        faces[i] = faces[NightOps];
    faces[1] = {body, font("georgiab", 42, strong)};
    faces[2] = {font("consola", 36, body), font("consolab", 42, strong)};
    faces[Classic1998] = faces[Terminal];
}
void shutdown() {
    tacDesk.shutdown();
    tacDeskDir.clear();
    map::shutdown();
    if (relief.texture) glDeleteTextures(1, &relief.texture);
    relief = {};
}
void reset() {
    page = Operations;
    showTacticalRef = false;
    mapView.fit();
    tacticalView.fit();
}

int selectedMission(const DynamicCampaignSlot& slot) {
    if (slot.selectedMission < kMaxMissions && slot.missions[slot.selectedMission].valid) return slot.selectedMission;
    for (int i = 0; i < kMaxMissions; ++i)
        if (slot.missions[i].valid) return i;
    return -1;
}

Action draw(const Input& in, int& style, int& zoom) {
    ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 1 || size.y < 1 || in.board.offerCount <= 0 || in.board.offerCount > 4 || in.board.selectedIdx < 0 ||
        in.board.selectedIdx >= in.board.offerCount)
        return {};
    style = std::clamp(style, 0, StyleCount - 1);
    zoom = std::clamp(zoom, 80, 150);
    float base = std::clamp(std::min(size.x / 73.f, size.y / 40.f), 17.f, 60.f);
    float e = std::max(14.f, std::round(base * zoom / 100.f));
    e = std::min(e, std::min(size.x / 19.f, size.y / 10.f));
    const Palette& p = (style == Classic1998 && in.strategic) ? classicPalette
                                                              : palettes[style >= FieldMap ? NightOps : style];
    const int theme = !in.strategic && style >= FieldMap ? NightOps : style;
    Screen ui{in, in.board, in.strategic, p, faces[theme], theme, e};
    ui.selected = in.board.selectedIdx;
    if (auto s = in.strategic) {
        ui.selected = selectedMission(*s);
        if (ui.selected < 0) { if (page != Intel) page = Operations; }
        else if (page == Briefing && theme >= FieldMap) page = TaskForce;
    } else if (page == Operations || page == Intel)
        page = Briefing;
    auto font = ui.face.body;
    float saved = font->Scale;
    font->Scale = e / font->FontSize;
    ImGui::PushFont(font);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.bg);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_Border, p.line);
    ImGui::PushStyleColor(ImGuiCol_Text, p.ink);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, fade(p.accent, 66));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, fade(p.accent, 98));
    ImGui::PushStyleColor(ImGuiCol_Separator, p.line);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {.37f * e, .32f * e});
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, .73f * e);
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##CampaignCommand", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ui.dl = ImGui::GetWindowDrawList();
    float pad = std::min(size.x * .03f, 1.1f * e), top = 4.1f * e, bottom = 3.65f * e;
    ui.header({pad, 0, size.x - 2 * pad, top}, style, zoom);
    ui.footer({0, size.y - bottom, size.x, bottom});
    ImGui::SetCursorScreenPos({0, top});
    float h = size.y - top - bottom;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.bg);
    ImGui::BeginChild("##planning", {size.x, h});
    ImGui::PopStyleColor();
    if (ImGui::IsWindowAppearing() || scrollToMap) ImGui::SetScrollY(0);
    scrollToMap = false;
    ui.dl = ImGui::GetWindowDrawList();
    auto start = ImGui::GetCursorScreenPos();
    ui.body({start.x + pad, start.y + .25f * e, ImGui::GetContentRegionAvail().x - 2 * pad, h - .5f * e});
    ImGui::EndChild();
    if (showTacticalRef) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) showTacticalRef = false;
        // Full-screen dim backdrop rendered strictly BEHIND the modal.
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 165));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::Begin("##TacRefBackdrop", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) showTacticalRef = false;
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        // Lazy-load the full launcher Tactical Reference database from the game directory.
        std::string gdir = findGameRoot(in.worldDir);
        if (!gdir.empty() && gdir != tacDeskDir) {
            tacDesk.load(gdir);
            tacDeskDir = gdir;
        }

        // Cap modal aspect ratio so ultrawide monitors keep a clean, proportional 3D viewer.
        const float mh = std::clamp(size.y - 2.f * e, 300.f, 920.f * std::max(1.f, size.y / 720.f));
        const float mw = std::clamp(std::min(size.x - 2.f * e, mh * 1.78f), 360.f, 1920.f);
        const ImVec2 m0{(size.x - mw) * .5f, (size.y - mh) * .5f};
        const float sRef = std::clamp(std::min(mw / 1120.f, mh / 680.f), 0.72f, 1.85f);

        // Temporarily switch to the launcher's clean sans-serif font scale so Desk::reference() matches 1:1.
        ImFont* refFont = faces[NightOps].body;
        const float prevRefScale = refFont->Scale;
        refFont->Scale = (15.0f * sRef) / refFont->FontSize;
        ImGui::PushFont(refFont);
        ImGui::SetNextWindowPos(m0);
        ImGui::SetNextWindowSize({mw, mh});
        ImGui::SetNextWindowFocus();
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.082f, 0.095f, 0.99f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.075f, 0.105f, 0.115f, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, p.blue);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.84f, 0.89f, 0.84f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.21f, 0.22f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.34f, 0.32f, 1.f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.26f, 0.42f, 0.34f, 1.f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.f * sRef, 10.f * sRef});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6.f * sRef, 5.f * sRef});
        if (ImGui::Begin("##TacticalRefModal", &showTacticalRef,
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const float innerW = mw - 24.f * sRef;
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(0.48f, 0.80f, 1.00f, 1.0f), "TACTICAL REFERENCE");
            ImGui::SameLine();
            ImGui::TextDisabled("  |  Vehicles, armor, weapons and damage");
            const float closeW = 148.f * sRef;
            ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 10.f * sRef, innerW - closeW + 12.f * sRef));
            if (ImGui::Button("Close  (Esc)", {closeW, 28.f * sRef})) showTacticalRef = false;
            ImGui::Separator();
            ImGui::BeginChild("##TacDeskHost", {innerW, std::max(200.f, ImGui::GetContentRegionAvail().y - 2.f)},
                              ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            tacDesk.reference(innerW - 14.f * sRef, sRef, 0);
            ImGui::EndChild();
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(7);
        ImGui::PopFont();
        refFont->Scale = prevRefScale;
    }
    ImGui::End();
    ImGui::PopStyleVar(5);
    ImGui::PopStyleColor(8);
    ImGui::PopFont();
    font->Scale = saved;
    return ui.act;
}

bool drawUpdate(const UpdateInput& in, int& style, int& zoom) {
    ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 1 || size.y < 1) return false;
    style = std::clamp(style, 0, StyleCount - 1);
    zoom = std::clamp(zoom, 80, 150);
    float base = std::clamp(std::min(size.x / 73.f, size.y / 40.f), 17.f, 60.f);
    float e = std::max(14.f, std::round(base * zoom / 100.f));
    e = std::min(e, std::min(size.x / 19.f, size.y / 10.f));
    const Palette& p = (style == Classic1998) ? classicPalette : palettes[style >= FieldMap ? NightOps : style];
    const int theme = style;

    // Lightweight dummy board so we reuse Screen::header/map/button/fill/outline verbatim.
    DirectorBoardState dummyBoard{};
    dummyBoard.ready = true;
    dummyBoard.offerCount = 1;
    dummyBoard.selectedIdx = 0;
    std::snprintf(dummyBoard.world, sizeof dummyBoard.world, "%s", in.world && in.world[0] ? in.world : "poland");
    Input fakeIn{dummyBoard, &in.strategic, in.worldDir ? in.worldDir : "", nullptr, 0, 15};
    fakeIn.lastReport = in.report;
    fakeIn.showMoves = true;
    fakeIn.resolveWorldFile = in.resolveWorldFile;
    Screen ui{fakeIn, dummyBoard, &in.strategic, p, faces[theme], theme, e};
    ui.selected = selectedMission(in.strategic);

    auto fnt = ui.face.body;
    float saved = fnt->Scale;
    fnt->Scale = e / fnt->FontSize;
    ImGui::PushFont(fnt);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, p.bg);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, p.panel);
    ImGui::PushStyleColor(ImGuiCol_Border, p.line);
    ImGui::PushStyleColor(ImGuiCol_Text, p.ink);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, fade(p.accent, 66));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, fade(p.accent, 98));
    ImGui::PushStyleColor(ImGuiCol_Separator, p.line);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {.37f * e, .32f * e});
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, .73f * e);
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(size);
    ImGui::Begin("##CampaignUpdate", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ui.dl = ImGui::GetWindowDrawList();

    bool done = false;
    float pad = std::min(size.x * .03f, 1.1f * e), top = 4.1f * e, bottom = 3.65f * e;
    ui.header({pad, 0, size.x - 2 * pad, top}, style, zoom);

    // Footer with single primary Continue button
    Box foot{0, size.y - bottom, size.x, bottom};
    ui.fill(foot, p.panel);
    ui.fill({foot.x, foot.y, foot.w, 1}, p.line);
    float fbtnW = std::min(foot.w * .45f, 14.4f * e), fbtnH = 2.36f * e, fy = foot.mid().y - fbtnH * .5f;
    if (ui.button({foot.x + foot.w - pad - fbtnW, fy, fbtnW, fbtnH}, "continue",
                  fbtnW < 11 * e ? "Continue" : "Continue    Enter", false, true) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        done = true;
    }
    const auto& eco = in.strategic.economy;
    const auto* rep = (in.report && in.report->hasBattle) ? in.report : nullptr;
    // The top bar has the resources when there is room, so this row explains the map instead.
    if (rep && ui.statsInHeader && theme >= FieldMap) {
        float lx = pad;
        const float mid = fy + fbtnH * .5f, end = foot.x + foot.w - pad - fbtnW - e;
        auto key = [&](const char* text, auto draw) {
            const float w = ui.face.body->CalcTextSizeA(std::round(.96f * e * (theme == Classic1998 ? 1.f : 1.08f)), FLT_MAX, 0, text).x;
            if (lx + 1.6f * e + w > end) return;
            draw(lx);
            ui.label({lx + 1.55f * e, fy, w + 4, fbtnH}, text, p.muted, .96f);
            lx += 3.1f * e + w;
        };
        auto patch = [&](Color c) {
            return [&, c](float x) {
                const float x0 = x, x1 = x + 1.15f * e, y0 = mid - .42f * e, y1 = mid + .42f * e;
                ui.dl->AddRectFilled({x0, y0}, {x1, y1}, fade(c, 45));
                ui.dl->PushClipRect({x0, y0}, {x1, y1}, true);
                for (float k = x0; k < x1 + e; k += .38f * e) ui.dl->AddLine({k, y0}, {k - .84f * e, y1}, c, std::max(1.f, .08f * e));
                ui.dl->PopClipRect();
                ui.dl->AddRect({x0, y0}, {x1, y1}, c);
            };
        };
        key("Ground gained", patch(map::gainColor));
        key("Ground lost", patch(map::lossColor));
        key("Unit moved", [&](float x) {
            ui.dl->AddLine({x, mid}, {x + .7f * e, mid}, p.ink, .2f * e);
            ui.dl->AddTriangleFilled({x + 1.2f * e, mid}, {x + .6f * e, mid - .42f * e}, {x + .6f * e, mid + .42f * e}, p.ink);
        });
    } else {
        ui.label({pad, fy, foot.w - 2 * pad - fbtnW - e, fbtnH},
                 fmt("Day %d   %02d:00   /   %d CP   /   %d salvage   /   %d%% intel   /   %d%% threat",
                     in.strategic.clock.day(), in.strategic.clock.hourOfDay(), eco.commandPoints, eco.salvage,
                     eco.intelAccuracy, eco.aiPressure),
                 p.muted, .96f);
    }

    // Body: Map left + After Action / 4-Corridor Intelligence Brief right
    ImGui::SetCursorScreenPos({0, top});
    float bodyH = size.y - top - bottom;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, p.bg);
    ImGui::BeginChild("##updateBody", {size.x, bodyH});
    ImGui::PopStyleColor();
    if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
    ui.dl = ImGui::GetWindowDrawList();
    auto start = ImGui::GetCursorScreenPos();
    Box b{start.x + pad, start.y + .35f * e, ImGui::GetContentRegionAvail().x - 2 * pad, bodyH - .7f * e};
    bool narrow = b.w < 54 * e;
    float gap = .95f * e;
    float mapH = narrow ? b.w * .78f : std::max(18.f * e, b.h - 2.3f * e);
    float mapW = narrow ? b.w : std::min(b.w - 26 * e - gap, mapH * 1.25f);
    if (!narrow) mapH = std::min(mapH, mapW * 1.25f);

    if (theme >= FieldMap) {
        map::draw(fakeIn, theme, mapView, {b.x, b.y}, {mapW, mapH}, e);
    } else {
        ui.map({b.x, b.y, mapW, mapH});
    }
    int blueSec = 0, redSec = 0, contSec = 0;
    countSectorControl(in.strategic.sectors, blueSec, redSec, contSec);
    ui.label({b.x, b.y + mapH + .15f * e, mapW * .30f, 1.9f * e}, fmt("NATO  %02d", blueSec), p.blue, 1, true);
    ui.label({b.x + mapW * .30f, b.y + mapH + .15f * e, mapW * .40f, 1.9f * e}, fmt("Contested  %02d", contSec),
             p.gold, 1, true, .5f);
    ui.label({b.x + mapW * .70f, b.y + mapH + .15f * e, mapW * .30f, 1.9f * e}, fmt("OPFOR  %02d", redSec), p.red,
             1, true, 1);

    float rx = narrow ? b.x : b.x + mapW + gap;
    float ry = narrow ? b.y + mapH + 2.4f * e : b.y;
    float rw = narrow ? b.w : b.w - mapW - gap;
    float rh = narrow ? std::max(24.f * e, b.h - mapH) : b.h;
    ImGui::SetCursorScreenPos({rx, ry});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {.8f * e, .65f * e});
    ImGui::BeginChild("##updateBrief", {rw, rh}, ImGuiChildFlags_Borders);
    ImGui::PushTextWrapPos(0);
    auto tline = [&](Color c, const std::string& str) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(c), "%s", str.c_str());
    };
    static const char* const kCorr[4] = {"North", "N-Central", "S-Central", "South"};
    const auto& st = in.strategic;
    auto plural = [](int n, const char* one, const char* many) { return n == 1 ? one : many; };
    const float wide = ImGui::GetContentRegionAvail().x;
    auto heading = [&](const char* text) {
        ImGui::Dummy({1, .18f * e});
        ImGui::Separator();
        tline(p.accent, text);
    };
    // One finding per line, with a marker in the colour of whom it helps.
    auto point = [&](Color mark, const std::string& text) {
        const auto at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled({at.x + .1f * e, at.y + .34f * e}, {at.x + .42f * e, at.y + .66f * e}, mark);
        ImGui::SetCursorScreenPos({at.x + .95f * e, at.y});
        tline(p.ink, text);
    };
    const bool dark = theme != Atlas;
    const Color good = dark ? map::gainColor : p.accent, bad = dark ? map::lossColor : p.red;

    int bOut = 0, rOut = 0;
    evaluateTheaterOutcome(st.sectors, st.formations, bOut, rOut);
    const War war = st.war();
    const bool over = war == War::Won || war == War::Lost;
    const char* capital = st.sectors[capitalSector(st.theaterId)].name;
    UnitMove moved[kMaxFormations];
    const int moves = rep ? unitMoves(*rep, st, moved) : 0;

    if (rep) {
        const bool victory = rep->won && !rep->kia, held = rep->opKind == 2;
        const char* place = rep->sectorName[0] ? rep->sectorName : "the sector";
        const char* enemy = rep->redName[0] ? rep->redName : "The enemy";
        const bool taken = rep->ownerAfter == uint8_t(SectorOwner::Blue) && rep->ownerBefore != rep->ownerAfter;
        const bool lost = rep->ownerAfter == uint8_t(SectorOwner::Red) && rep->ownerBefore != rep->ownerAfter;

        auto* fTitle = ui.face.title;
        const float titleScale = fTitle->Scale;
        fTitle->Scale = 1.45f * e / fTitle->FontSize;
        ImGui::PushFont(fTitle);
        tline(victory ? good : bad, war == War::Won ? fmt("The war is won at %s", capital)
                                  : war == War::Lost ? std::string("The war is lost")
                                  : rep->kia ? std::string("You were killed in action")
                                  : victory ? fmt(held ? "%s held" : taken ? "%s taken" : "Victory at %s", place)
                                            : fmt(lost ? "%s lost" : "Defeat at %s", place));
        ImGui::PopFont();
        fTitle->Scale = titleScale;
        if (over) {
            tline(p.ink, fmt("Day %d. You fought %d %s, won %d and lost %d. NATO holds %d of 20 sectors.", st.clock.day(), st.lastBattles,
                             plural(st.lastBattles, "battle", "battles"), st.lastWins, st.lastLosses, bOut));
            tline(p.muted, "Continue to the Operations screen for free play or a new campaign.");
        }

        std::string story = held ? (victory ? fmt("%s attacked and your line stopped it.", enemy)
                                            : fmt("%s attacked and your line gave way.", enemy))
                                 : (victory ? fmt("You attacked %s and drove it back.", rep->redName[0] ? enemy : "the enemy")
                                            : fmt("You attacked %s, but it kept its ground.", rep->redName[0] ? enemy : "the enemy"));
        story += fmt(" The enemy lost %d %s, NATO lost %d.", rep->redBattleLosses, plural(rep->redBattleLosses, "vehicle", "vehicles"),
                     rep->blueBattleLosses);
        if (rep->redAirLosses) story += fmt(" You shot down %d aircraft.", rep->redAirLosses);
        tline(p.ink, story);

        // Control of the sector before and after, in the same colours as the map.
        ImGui::Dummy({1, .1f * e});
        tline(p.muted, fmt("NATO control of %s: %d%%, was %d%%", place, rep->ctrlAfter, rep->ctrlBefore));
        {
            auto* bar = ImGui::GetWindowDrawList();
            const auto at = ImGui::GetCursorScreenPos();
            const float w = std::min(wide, 30.f * e), h = .72f * e;
            auto x = [&](int pct) { return at.x + w * std::clamp(pct, 0, 100) * .01f; };
            const int lo = std::min(rep->ctrlBefore, rep->ctrlAfter), hi = std::max(rep->ctrlBefore, rep->ctrlAfter);
            bar->AddRectFilled({at.x, at.y}, {x(lo), at.y + h}, p.blue);
            bar->AddRectFilled({x(lo), at.y}, {x(hi), at.y + h}, rep->ctrlAfter >= rep->ctrlBefore ? good : bad);
            bar->AddRectFilled({x(hi), at.y}, {at.x + w, at.y + h}, p.red);
            // Ownership changes at these marks.
            for (int pct : {30, 70}) bar->AddLine({x(pct), at.y - .12f * e}, {x(pct), at.y + h + .12f * e}, p.ink, std::max(1.f, .08f * e));
            ImGui::Dummy({w, h + .1f * e});
        }

        heading("WHY IT MATTERS");
        const int next = rep->front < 4 ? activeSectorForFront(st.sectors, rep->front) : -1;
        const char* nextName = next >= 0 && st.sectors[next].valid ? st.sectors[next].name : "";
        const bool shifted = rep->hasPrevControl && next >= 0 && next != rep->sectorIdx && nextName[0];
        if (taken) point(good, fmt("%s is now NATO's.%s", place, shifted ? fmt(" The front moves up to %s, where NATO holds %d%%. That is your next fight here.", nextName, st.sectors[next].control).c_str() : ""));
        else if (lost) point(bad, fmt("The enemy now owns %s.%s", place, shifted ? fmt(" The front falls back to %s.", nextName).c_str() : ""));
        else if (rep->ownerAfter == uint8_t(SectorOwner::Contested))
            point(victory ? good : bad, victory ? fmt("%s is still contested. NATO owns it at 70%%, so another win could take it.", place)
                                                : fmt("%s is contested. The enemy owns it at 30%%, so another defeat could lose it.", place));
        else point(victory ? good : bad, fmt("%s stays in %s hands.", place, rep->ownerAfter == uint8_t(SectorOwner::Blue) ? "NATO" : "enemy"));
        if ((taken || rep->ownerBefore == uint8_t(SectorOwner::Blue) && rep->flipped) && rep->sectorIdx < kMaxSectors) {
            const char* what = nullptr;
            switch (static_cast<SectorKind>(st.sectors[rep->sectorIdx].kind)) {
                case SectorKind::Depot:    what = taken ? "Its depot now resupplies your units on this front." : "Your units on this front lose its depot."; break;
                case SectorKind::Airfield: what = taken ? "Its airfield improves your intel." : "You lose the intel its airfield gave."; break;
                case SectorKind::City:     what = taken ? "Holding the city adds command points every day." : "You lose the city's daily command points."; break;
                default: break;
            }
            if (what) point(taken ? good : bad, what);
        }
        if (rep->redLosses > 0 && rep->redMax > 0) {
            // Say what the losses mean for the next battle, in platoons on the field.
            Formation const* unit = nullptr;
            for (const auto& f : st.formations)
                if (f.valid && f.side == uint8_t(Side::Red) && !std::strcmp(f.name, rep->redName)) unit = &f;
            std::string text = fmt("%s is down to %d of %d vehicles", enemy, rep->redAlive, rep->redMax);
            if (!rep->redAlive) text = fmt("%s is destroyed", enemy);
            else if (unit && !unit->combatCapable()) text += ", too weak to attack until it refits";
            else if (rep->redAlive * 2 <= rep->redMax) text += ", so expect a weaker enemy here next time";
            point(good, text + ".");
        }
        if (rep->blueLosses > 0 && rep->blueName[0])
            point(bad, fmt("%s lost %d and has %d of %d left.", rep->blueName, rep->blueLosses, rep->blueAlive, rep->blueMax));
        if (rep->fortBefore > rep->fortAfter)
            point(good, fmt("You broke %d %s. The enemy is less dug in here, %d of 3.", rep->strongpoints,
                            plural(rep->strongpoints, "strongpoint", "strongpoints"), rep->fortAfter));
        if (rep->platoonLost)
            point(bad, fmt("Your whole platoon was lost. The win stands, but nobody is left to hold %s%s.", place,
                           rep->finale ? ", so the war goes on" : ""));
        for (int i = 0; i < rep->goalCount; ++i) {
            const std::string ground = fmt("%d%% of the ground", rep->goalShare[i]);
            if (i == rep->goalMain) {
                if (victory && rep->goalShare[i] && rep->goalShare[i] < 100)
                    point(good, fmt("Objective %d, %s: taken, %s.", i + 1, rep->goalName[i], ground.c_str()));
                continue;
            }
            const bool done = rep->goalDone[i], works = rep->goalKind[i] == uint8_t(objectives::Kind::Bunkers);
            const char* name = works ? "the bunkers" : rep->goalName[i];
            const char* effect = objectives::effect(rep->goalType[i]);
            std::string gain = works ? "all destroyed" : victory ? ground : "clear";
            if (!works && effect[0]) gain += std::string(", ") + effect;
            if (!done) point(p.muted, fmt("Objective %d, %s: not completed%s.", i + 1, name,
                                          victory && !works ? fmt(", %s missed", ground.c_str()).c_str() : ""));
            else point(good, fmt("Objective %d, %s: %s, and %d CP.", i + 1, name,
                                 gain.c_str(), objectives::rewardCp));
        }
        if (rep->fuelBurned > 0) point(good, fmt("You burned %d%% of the enemy's fuel.", rep->fuelBurned));
        if (victory && (rep->rewardCp || rep->salvage))
            point(good, fmt("You earned %d CP for allied platoons and %d salvage for repairs%s.", rep->rewardCp, rep->salvage,
                            rep->spentCp || rep->spentSalvage ? fmt(", after spending %d and %d", rep->spentCp, rep->spentSalvage).c_str() : ""));
        if (war == War::Final)
            point(good, fmt("The road to %s is open. Win the final battle there and the war is over.", capital));
        else if (war == War::Fighting && st.warEnd != DynamicCampaignSlot::FreePlay)
            point(p.muted, fmt("NATO owns %d of 20 sectors and the enemy %d. At 15, NATO can fight for %s. The enemy wins the war at 15.", bOut, rOut, capital));
    } else {
        tline(p.accent, "CAMPAIGN UPDATE");
        tline(p.muted, fmt("Day %d, %02d:00   /   %d won, %d lost", st.clock.day(), st.clock.hourOfDay(), st.lastWins, st.lastLosses));
    }
    if (!rep && war == War::Won) tline(good, "The war is won.");
    else if (!rep && war == War::Lost) tline(bad, "The war is lost.");

    if (!over) {
        const char* ev = rep ? rep->eventText : eco.lastEventText;
        if (rep) heading("MEANWHILE");
        int news = 0;
        for (int i = 0; i < moves; ++i) {
            const auto& f = st.formations[moved[i].unit];
            const bool blue = f.side == uint8_t(Side::Blue), up = moved[i].from == kNoSector;
            if (!up && moved[i].to != kNoSector) continue; // moved with its own front
            const int front = up ? f.front : rep->prevFront[moved[i].unit];
            if (front > 3) continue;
            point(blue ? p.blue : p.red, up ? fmt("%s came out of reserve to the %s front.", f.name, kCorr[front])
                                            : fmt("%s pulled back from the %s front to refit.", f.name, kCorr[front]));
            ++news;
        }
        if (rep && rep->hasPrevControl)
            for (int i = 0; i < kMaxSectors; ++i) {
                const auto& sec = st.sectors[i];
                const int was = rep->prevControl[i], now = sec.control;
                if (!sec.valid || sec.front == rep->front || std::abs(now - was) < 3) continue;
                point(now > was ? good : bad, fmt("%s: NATO control %s from %d%% to %d%% without you.", sec.name, now > was ? "rose" : "fell", was, now));
                ++news;
            }
        // Reserve moves are listed above by name.
        if (ev[0] && !std::strstr(ev, " sent ")) { point(p.gold, ev); ++news; }
        if (rep && !news) tline(p.muted, "The other fronts were quiet.");
    }

    heading("THE FOUR FRONTS");
    const float cx = ImGui::GetCursorPosX();
    const float col[] = {0, wide * .19f, wide * .50f, wide * .70f};
    auto cell = [&](int c, Color color, const std::string& text) {
        if (c) ImGui::SameLine(cx + col[c]);
        const auto at = ImGui::GetCursorScreenPos();
        const float room = (c < 3 ? col[c + 1] : wide) - col[c] - .3f * e;
        ui.dl = ImGui::GetWindowDrawList();
        ui.label({at.x, at.y, room, ImGui::GetTextLineHeight()}, text, color);
        ImGui::Dummy({room, ImGui::GetTextLineHeight()});
    };
    cell(0, p.muted, "Front");
    cell(1, p.muted, "Fighting over");
    cell(2, p.muted, "NATO holds");
    cell(3, p.muted, "Vehicles");
    for (int f = 0; f < 4; ++f) {
        const int secIdx = activeSectorForFront(st.sectors, f);
        if (secIdx < 0 || !st.sectors[secIdx].valid) continue;
        const auto& sec = st.sectors[secIdx];
        const int bi = pickMissionFormation(st.formations, Side::Blue, f), ri = pickMissionFormation(st.formations, Side::Red, f);
        const bool here = f == st.playerFront;
        if (here) {
            const auto at = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled({at.x - .3f * e, at.y - .1f * e}, {at.x + wide, at.y + ImGui::GetTextLineHeight() + .1f * e}, fade(p.accent, 28));
        }
        cell(0, here ? p.accent : p.ink, kCorr[f]);
        cell(1, p.ink, sec.name);
        cell(2, sec.owner == 0 ? p.blue : sec.owner == 1 ? p.red : p.gold, fmt("%d%%", sec.control));
        cell(3, p.ink, fmt("%d vs %d", bi >= 0 ? st.formations[bi].totalAlive() : 0, ri >= 0 ? st.formations[ri].totalAlive() : 0));
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::EndChild();
    ImGui::End();
    ImGui::PopStyleVar(5);
    ImGui::PopStyleColor(8);
    ImGui::PopFont();
    fnt->Scale = saved;
    return done;
}
} // namespace m1::campaign_ui
