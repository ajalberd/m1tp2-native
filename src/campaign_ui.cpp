// Campaign planning screen. All dimensions below are relative to the body type.
#define NOMINMAX
#include "campaign_ui.h"
#include "campaign_map.h"
#include "imgui.h"
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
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
enum Page { Operations, Briefing, TaskForce };
Page page = Operations;
bool scrollToMap = false;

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
    void header(Box b, int& style, int& zoom);
    void map(Box b);
    void missions(Box b);
    void crew(Box b);
    void details(Box b);
    void planning(Box b);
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
            s ? (sx - x > 22 * e ? "DYNAMIC CAMPAIGN" : fmt("Day %d   %02d:00", s->clock.day(), s->clock.hourOfDay()))
              : "CAMPAIGN COMMAND",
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
    if (theme >= FieldMap && s && sx - x > 32 * e && page == Operations) {
        label({sx - 9.7f * e, b.y + .44f * e, 9.2f * e, 1.6f * e},
              ImGui::GetIO().DisplaySize.y < 39.75f * e ? "Ctrl + scroll to zoom" : "Scroll to zoom", p.muted, .94f,
              false, 1);
        label({sx - 10.2f * e, b.y + 2.04f * e, 9.7f * e, 1.4f * e}, "Right-click to measure", p.muted, .94f, false,
              1);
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
            if (width() > maxw && s->theaterId == 1) name = name.substr(0, name.find(' '));
            float w = std::min(width() + .48f * e, maxw + .48f * e);
            Box tag{at.x - w * .5f, at.y + r + .21f * e, w, 1.17f * e};
            fill(tag, active ? p.accent : fade(p.panel, 226), .09f);
            label(tag, name, active ? p.onAccent : p.ink, 1.f, false, .5f);
        }
        if (hover) {
            std::string tip =
                fmt("%s   /   %s\n%s    NATO control %d%%\nFortification %d    Damage %d%%", sec.name,
                    sectorKindName(sec.kind), sectorOwnerName(sec.owner), sec.control, sec.fortified, sec.damage);
            for (Side side : {Side::Blue, Side::Red}) {
                int f = pickEngagedFormation(s->formations, side, sec.front);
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
    dl->PopClipRect();
    outline(b, p.line);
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
    label({b.x + b.w * .5f, b.y, b.w * .5f, 2.35f * e}, fmt("%02d AVAILABLE", count), p.muted, .9f, true, 1);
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
            if (s != nullptr && theme >= FieldMap && page == Operations) page = Briefing;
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
        label({x, top, w * .56f, row},
              s ? fmt("%02d   %s   /   %s", i + 1, priority, missionPostureLabel(s->missions[i].opKind))
                : fmt("%02d   %s", i + 1, priority),
              tint, .92f, true);
        if (s) {
            const auto& m = s->missions[i];
            int remaining = std::max(0, m.expiresAtTick * StrategicClock::kTickHours - s->clock.totalHours());
            label({x + w * .51f, top, w * .49f, row}, fmt("%dh left    +%d CP", remaining, m.rewardCp),
                  remaining <= 6 ? p.red : p.muted, .95f, true, 1);
            bool showUnits = theme >= FieldMap && w > 25 * e && m.redFormation < kMaxFormations &&
                             m.blueFormation < kMaxFormations;
            float titleW = showUnits ? w * .56f : w;
            label({x, top + row, titleW, row * 1.14f}, m.title, on ? p.accent : p.ink, 1.28f, true);
            int secCtrl = (m.sectorIdx < kMaxSectors) ? int(s->sectors[m.sectorIdx].control) : 50;
            label({x, top + row * 2.14f, titleW, row},
                  fmt("Est. %d veh  /  %d%% NATO  /  %d%% intel", m.estimatedEnemy, secCtrl, m.intelConfidence), p.muted);
            if (showUnits) {
                label({x + w * .58f, top + row, w * .42f, row * 1.14f}, s->formations[m.blueFormation].name, p.blue,
                      .94f, true, 1);
                label({x + w * .58f, top + row * 2.14f, w * .42f, row}, s->formations[m.redFormation].name, p.red,
                      .94f, false, 1);
            }
            if (hover) tooltip(fmt("%s\n%s\nDouble-click for orders", m.title, m.consequence));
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
    float e = em;
    bool stack = b.w < 33 * e;
    bool compact = theme >= FieldMap;
    float left = stack || compact ? b.w : b.w * .64f;
    float gap = .38f * e, w = (left - 3 * gap) / 4;
    label({b.x, b.y, left, 1.92f * e}, "Platoon", p.ink, 1.2f, true);
    int cnt = 0;
    for (int i = 0; i < 4; i++)
        if (in.crews & (1u << i)) ++cnt;
    label({b.x + left * .45f, b.y, left * .55f, 1.92f * e}, fmt("%d / 4 deploying", cnt), p.muted, .98f, false, 1);
    for (int i = 0; i < 4; ++i) {
        unsigned bit = 1u << i;
        bool on = (in.crews & bit) != 0;
        ImGui::PushID(i);
        Box card{b.x + (w + gap) * i, b.y + 2.04f * e, w, 3.82f * e};
        if (hit(card, "crew") && i) act.crews = in.crews ^ bit;
        bool hover = ImGui::IsItemHovered();
        fill(card, on ? p.raised : p.panel, .16f);
        outline(card, hover ? p.accent : p.line);
        auto col = on ? p.ink : p.muted;
        if (w > 6 * e)
            tank({card.x + .45f * e, card.y + .72f * e}, 1.85f * e, on ? p.accent : p.muted, on ? p.raised : p.panel);
        float dx = w > 6 * e ? 2.55f * e : .35f * e;
        label({card.x + dx, card.y + .24f * e, w - dx - .2f * e, 1.53f * e}, fmt("Crew %d", i + 1), col, 1, true);
        int hours = in.repairHours[i];
        label({card.x + .24f * e, card.y + 1.93f * e, w - .48f * e, 1.38f * e},
              !on     ? "Reserve"
              : hours ? fmt("Repair %dh", hours)
                      : fmt("Tank %d", in.hull[i] + 1),
              hours ? p.gold : p.muted, .98f, false, .5f);
        tooltip(fmt("Crew %d   /   Tank %d   /   %s\n%s", i + 1, in.hull[i] + 1,
                    hours ? fmt("Repairs in %dh", hours).c_str() : "Ready",
                    !i   ? "Your command crew always deploys."
                    : on ? "Click to hold in reserve."
                         : "Click to deploy."));
        ImGui::PopID();
    }
    if (compact) {
        float y = b.y + 6.31f * e;
        label({b.x, y, b.w * .38f, 2 * e}, "Rest & refit", p.ink, 1.07f, true);
        for (int i = 0; i < 2; ++i) {
            int hours = i ? 24 : 12;
            if (button({b.x + b.w * (.39f + i * .31f), y, b.w * .30f, 2 * e}, i ? "rest24" : "rest12",
                       fmt("+%dh", hours)))
                act.rest = hours;
            tooltip("Repairs tanks and resupplies formations. Enemy forces advance and operations can expire.");
        }
        return;
    }
    float x = stack ? b.x : b.x + left + e, y = stack ? b.y + 6.3f * e : b.y;
    w = b.x + b.w - x;
    label({x, y, w, 1.92f * e}, "Rest & refit", p.ink, 1.2f, true);
    for (int i = 0; i < 2; ++i) {
        float bw = (w - gap) * .5f;
        int hours = i ? 24 : 12;
        if (button({x + i * (bw + gap), y + 2.04f * e, bw, 2.05f * e}, i ? "rest24" : "rest12", fmt("+%dh", hours)))
            act.rest = hours;
        tooltip("Repairs tanks and resupplies formations. Enemy forces advance and operations can expire.");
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
    auto text = [&](Color c, const std::string& str) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(c), "%s", str.c_str());
    };
    if (page == TaskForce) {
        text(p.accent, board.useStockAllies ? "Random attachments"
                                            : fmt("Task force     %d / %d points     %d / 3 platoons", board.reqSpent,
                                                  board.reqBudget, board.reqCount));
        const char* presets[] = {"Balanced", "Armor", "AA / AT", "Random"};
        for (int i = 0; i < 4; ++i) {
            if (i && ImGui::GetContentRegionAvail().x > 0 &&
                ImGui::GetItemRectMax().x + em * 6.5f < ImGui::GetWindowPos().x + ImGui::GetWindowWidth())
                ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, board.reqPresetIdx == i ? fade(p.accent, 65) : p.raised);
            if (ImGui::Button(presets[i], {5.4f * em, 1.9f * em})) act.preset = i;
            ImGui::PopStyleColor();
        }
        if (board.useStockAllies)
            text(p.muted, "The game assigns up to two supporting platoons from your service branch.");
        else {
            text(p.muted, "Click to add a platoon. Right-click to remove one.");
            int cols = std::max(1, int(ImGui::GetContentRegionAvail().x / (15.5f * em)));
            if (ImGui::BeginTable("catalog", cols, ImGuiTableFlags_SizingStretchSame)) {
                for (int i = 0; i < in.units; ++i) {
                    const auto& unit = in.catalog[i];
                    int n = std::count(board.reqPids, board.reqPids + board.reqCount, unit.pid);
                    bool add = board.reqCount < 3 && board.reqSpent + unit.cost <= board.reqBudget;
                    ImGui::TableNextColumn();
                    ImGui::PushID(unit.pid);
                    ImGui::PushStyleColor(ImGuiCol_Text, n ? p.accent : add ? p.ink : p.muted);
                    ImGui::PushStyleColor(ImGuiCol_Button, n ? fade(p.accent, 30) : p.raised);
                    auto name = fmt("%s   %dp%s", unit.label, unit.cost, n ? fmt("   x%d", n).c_str() : "");
                    if (ImGui::Button(name.c_str(), {-1, 1.86f * em}) && add) {
                        act.pid = unit.pid;
                        act.delta = 1;
                    }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && n) {
                        act.pid = unit.pid;
                        act.delta = -1;
                    }
                    tooltip(fmt("%s   /   %s\n%d points, %d attached", unit.label, unit.role, unit.cost, n));
                    ImGui::PopStyleColor(2);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }
        if (s) {
            auto tb = computeTheaterBonuses(s->sectors, Side::Blue);
            text(p.gold, fmt("Held assets: %d Cities (+%d req pt, +%d CP/d)  |  %d Airbase (+%d%% intel)  |  %d Depots",
                             tb.cities, tb.reqBudgetBonus(), tb.dailyCpBonus(),
                             tb.airfields, tb.intelBonus(), tb.depots));
        }
    } else {
        if (s && selected >= 0) {
            const auto& m = s->missions[selected];
            const auto& sec = s->sectors[m.sectorIdx];
            const char* posture = missionPostureLabel(m.opKind);
            static const char* const kCorridorNames[4] = {"RED", "GRN", "YEL", "BLU"};
            text(p.accent,
                 fmt("%s    /    %s    /    %d%% NATO control", m.title, posture, sec.control));
            if (m.front != s->playerFront) {
                text(p.gold, fmt("Relocates platoon: %s -> %s (%s)",
                                 kCorridorNames[std::clamp(s->playerFront, 0, 3)],
                                 kCorridorNames[std::clamp(int(m.front), 0, 3)], sec.name));
            }
            int bSec = 0, rSec = 0;
            auto outcome = evaluateTheaterOutcome(s->sectors, s->formations, bSec, rSec);
            if (outcome == TheaterOutcome::NatoVictory)
                text(p.blue, fmt("THEATER VICTORY    NATO %d / OPFOR %d sectors", bSec, rSec));
            else if (outcome == TheaterOutcome::OpforVictory)
                text(p.red, fmt("THEATER DEFEAT    NATO %d / OPFOR %d sectors", bSec, rSec));
            text(p.ink, fmt("Target    %s (%s)    /    Grid %04d %04d", sec.name, sectorKindName(sec.kind), sec.gx, sec.gz));
            if (in.preview && in.preview->landmarkTier > 0 && in.preview->landmarkName[0]) {
                Color lmc = in.preview->landmarkTier >= 3 ? p.gold : p.blue;
                const char* badge = in.preview->landmarkTier >= 3 ? "MAJOR CITY"
                                  : in.preview->landmarkTier == 2 ? "KEY LANDMARK" : "LANDMARK";
                text(lmc, fmt("%s: %s (%.1f km)  -  %s", badge, in.preview->landmarkName,
                              in.preview->landmarkDistKm,
                              in.preview->landmarkBonus[0] ? in.preview->landmarkBonus : "Hold this objective"));
            }
            if (m.blueFormation < kMaxFormations)
                text(p.blue, fmt("NATO    %s", s->formations[m.blueFormation].name));
            if (m.redFormation < kMaxFormations)
                text(p.red, fmt("OPFOR    %s    /    Est. %d vehicles (%d%% intel)",
                                s->formations[m.redFormation].name, m.estimatedEnemy, m.intelConfidence));
            text(p.ink, fmt("Win +%d CP and push the front.   %s", m.rewardCp, m.consequence));
            {
                auto tb = computeTheaterBonuses(s->sectors, Side::Blue);
                text(p.muted, fmt("Held assets: %d Cities (+%d req pt, +%d CP/d)  /  %d Airbases  /  %d Depots",
                                  tb.cities, tb.reqBudgetBonus(), tb.dailyCpBonus(), tb.airfields, tb.depots));
            }
            if (o.supportNote[0]) {
                bool holdFallback = (m.opKind == 2 && o.opKind != 6 && o.opKind != 9);
                text(p.muted, fmt("Support    %s", holdFallback ? "Organic Fire Support + M109A6 HE" : o.supportNote));
            }
        } else {
            text(p.accent, fmt("%s    /    %s", o.title, board.isDefense ? "DEFENSE" : "OFFENSE"));
            if (board.postureReason[0]) text(p.muted, board.postureReason);
            text(p.ink, fmt("Target    %s    /    Grid %d %d", o.landmark, o.objGridX, o.objGridZ));
            if (o.hvts[0]) text(p.ink, fmt("High-value targets    %s", o.hvts));
            if (o.supportNote[0]) text(p.ink, fmt("Support    %s", o.supportNote));
            if (o.rewardNote[0]) text(p.ink, fmt("Payoff    %s", o.rewardNote));
        }
        ImGui::Separator();
        if (t.iadsStatus == 2 && t.iadsTurns > 0)
            text(p.blue, fmt("Air defenses suppressed for %d turns. Full air support.", t.iadsTurns));
        else if (t.iadsStatus == 1 && t.iadsTurns > 0)
            text(p.gold, fmt("Air defenses degraded for %d turns. Helicopters only.", t.iadsTurns));
        else
            text(p.red, "Air defenses active. Run SEAD to unlock air support on hard missions.");
        if (t.artyDisruptedTurns) text(p.blue, fmt("Enemy artillery disrupted for %d turns", t.artyDisruptedTurns));
        if (t.fuelDegradedTurns) text(p.blue, fmt("Enemy fuel disrupted for %d turns", t.fuelDegradedTurns));
        if (t.airbaseControlTurns) text(p.blue, fmt("Airbase held for %d turns", t.airbaseControlTurns));
        if (t.reconIntelTurns) text(p.blue, fmt("Recon UAV ready for %d turns", t.reconIntelTurns));
        if (t.lastAfterAction[0]) text(p.ink, t.lastAfterAction);
        if (s && s->economy.lastEventText[0]) text(p.gold, s->economy.lastEventText);
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleVar();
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
        const char* titles[] = {"1. Map", "2. Tactical", "3. Task force"};
        float tw = tab * (i == 0 ? .88f : i == 1 ? 1.12f : 1.30f);
        if (button({x, y, tw - .21f * e, 2.15f * e}, titles[i], titles[i], page == i)) page = Page(i);
        x += tw;
    }
    auto& v = mapView;
    if (page == Operations) {
        float available = b.x + left - x;
        float bw = std::min(1.9f * e, available / 4.45f);
        float zx = b.x + left - 4.45f * bw;
        if (zx - x > 6.4f * e) {
            float w = (zx - x) * .5f;
            if (button({x, y, w - .23f * e, 2.15f * e}, "units", "Units", v.units)) v.units = !v.units;
            tooltip(theme == Classic1998
                        ? "Blue boxes show NATO assignments. Red boxes show OPFOR. Pips above mark echelon (II = Bn/Sqn, "
                          "III = Rgt). An oval marks armor, a crossed oval marks mechanized infantry and a slash marks "
                          "reconnaissance. The dashed line estimates the front."
                        : "Blue rectangles show NATO assignments. Red diamonds show OPFOR. An oval marks armor, a "
                          "crossed oval marks mechanized infantry and a slash marks reconnaissance. The dashed line "
                          "estimates the front.");
            if (button({x + w, y, w - .23f * e, 2.15f * e}, "roads", "Roads", v.roads)) v.roads = !v.roads;
            tooltip("Roads and settlements");
        }
        if (button({zx, y, bw, 2.15f * e}, "out", "-")) v.magnify(.8f);
        if (button({zx + 1.1f * bw, y, 2.25f * bw, 2.15f * e}, "fit", v.zoom == 1 ? "Fit" : fmt("%.1fx", v.zoom)))
            v.fit();
        tooltip(
            "Fit all sectors. Drag to pan, scroll to zoom (Ctrl + scroll on small windows), right-click to measure.");
        if (button({zx + 3.45f * bw, y, bw, 2.15f * e}, "in", "+")) v.magnify(1.25f);
        act.mission = map::draw(in, theme, v, {b.x, y + 2.58f * e}, {left, mapHeight}, e);
        y += mapHeight + 2.7f * e;
        int blue, red, cont;
        countSectorControl(s->sectors, blue, red, cont);
        label({b.x, y, left * .24f, 2.02f * e}, fmt("NATO  %02d", blue), p.blue, 1, true);
        label({b.x + left * .24f, y, left * .52f, 2.02f * e}, fmt("Contested  %02d", cont), p.gold, 1, true, .5f);
        label({b.x + left * .76f, y, left * .24f, 2.02f * e}, fmt("OPFOR  %02d", red), p.red, 1, true, 1);
    } else if (page == Briefing && in.preview && in.preview->valid) {
        // Window 2: 1:1 locked 1:50,000 NATO tactical battle-box preview (matches exact F3 map box!).
        map::drawTactical(in, *in.preview, theme, {b.x, b.y + 2.58f * e}, {left, mapHeight}, e);
        y = b.y + mapHeight + 2.7f * e;
        const auto& L = *in.preview;
        label({b.x, y, left * .34f, 2.02f * e}, fmt("START  %04d %04d", L.blueGridX, L.blueGridZ), p.blue, .96f, true);
        label({b.x + left * .34f, y, left * .32f, 2.02f * e}, L.defending ? "DEFEND / EA" : "ASSAULT / 1 KM OBJ", p.gold, .96f, true, .5f);
        label({b.x + left * .66f, y, left * .34f, 2.02f * e}, fmt("OBJ  %04d %04d", L.objGridX, L.objGridZ), p.gold, .96f, true, 1);
    } else
        details({b.x, b.y + 2.58f * e, left, mapHeight + 2.04f * e});
    float right = narrow ? b.w : b.w - left - gap;
    x = narrow ? b.x : b.x + left + gap;
    y = narrow ? b.y + mapHeight + 5.1f * e : b.y;
    if (!narrow && (page == Operations || page == Briefing) && right >= 53 * e) {
        float listWidth = std::max(29 * e, right * .51f);
        float briefingX = x + listWidth + gap, briefingW = right - listWidth - gap;
        label({briefingX, y, briefingW, 2.35f * e}, "Briefing", p.ink, 1.35f, true);
        details({briefingX, y + 2.7f * e, briefingW, total - 2.95f * e});
        right = listWidth;
    }
    float missionH = total - 11.95f * e;
    int before = act.mission;
    missions({x, y, right, missionH});
    if (act.mission >= 0) v.measuring = false;
    if (act.mission >= 0 && act.mission != before && v.zoom > 1) {
        auto& sector = s->sectors[s->missions[act.mission].sectorIdx];
        v.center = {sector.gx * .1f, sector.gz * .1f};
    }
    y += missionH + .12f * e;
    if (selected >= 0) {
        auto& m = s->missions[selected];
        label({x, y, right, 1.55f * e},
              m.expiryPenalty ? fmt("If ignored, NATO loses %d control points", m.expiryPenalty)
                              : "Allied units can hold this sector",
              p.gold, .99f);
    }
    const auto& eco = s->economy;
    label({x, y + 1.5f * e, right, 1.43f * e},
          fmt("%d CP   /   %d salvage   /   %d%% intel   /   %d%% threat", eco.commandPoints, eco.salvage,
              eco.intelAccuracy, eco.aiPressure),
          p.muted, .98f);
    y += 3.19f * e;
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
    float w = std::min(7.45f * e, (left - .6f * e) / (s ? 3 : 2));
    float x = b.x;
    if (s) {
        if (button({x, y, w, 2.17f * e}, "map", "Map", page == Operations)) page = Operations;
        x += w + .25f * e;
    }
    if (button({x, y, w, 2.17f * e}, "brief", "Briefing", page == Briefing)) page = Briefing;
    x += w + .25f * e;
    if (button({x, y, w, 2.17f * e}, "force", "Task force", page == TaskForce)) page = TaskForce;
    x += w + .25f * e;
    if (b.x + left - x >= 11.5f * e)
        label({x, y, b.x + left - x, 2.17f * e},
              board.useStockAllies ? "Random allies"
                                   : fmt("%d / %d pts    %d platoon%s", board.reqSpent, board.reqBudget,
                                         board.reqCount, board.reqCount == 1 ? "" : "s"),
              p.muted, 1, false, 1);
    Box main{b.x, y + 2.7f * e, left, height - 2.7f * e};
    if (page == Operations && s) {
        main.h -= 2.28f * e;
        map(main);
        int blue, red, cont;
        countSectorControl(s->sectors, blue, red, cont);
        float yy = main.end().y;
        label({b.x, yy, left * .28f, 2.28f * e}, fmt("NATO  %02d", blue), p.blue, .98f, true);
        label({b.x + left * .28f, yy, left * .44f, 2.28f * e}, fmt("Contested  %02d", cont), p.gold, .98f, true, .5f);
        label({b.x + left * .72f, yy, left * .28f, 2.28f * e}, fmt("OPFOR  %02d", red), p.red, .98f, true, 1);
    } else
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
                  m.expiryPenalty ? fmt("If ignored, NATO loses %d control points", m.expiryPenalty)
                                  : "Allied units can hold this sector",
                  p.gold, .99f);
        }
        const auto& eco = s->economy;
        label({mx, y + 3.73f * e, right, 1.76f * e},
              fmt("%d CP   /   %d salvage   /   %d%% intel   /   %d%% threat", eco.commandPoints, eco.salvage,
                  eco.intelAccuracy, eco.aiPressure),
              p.muted, .98f);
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
                         : (page == Briefing)   ? "<-  Map"
                         :                        "<-  Tactical";
    const char* nextText = !stepFlow ? (primary < 11 * e ? "View orders" : "View orders    Enter")
                         : (page == Operations) ? "Tactical map  ->"
                         : (page == Briefing)   ? "Task force  ->"
                         :                        "Launch op    Enter";
    if (button({b.x + pad, y, w, h}, "back", backText)) {
        if (!stepFlow || page == Operations) act.cancel = true;
        else if (page == Briefing) page = Operations;
        else page = Briefing;
    }
    if (button({b.x + b.w - pad - primary, y, primary, h}, "accept", nextText, false, true)) {
        if (!stepFlow || page == TaskForce) act.accept = true;
        else if (page == Operations) page = Briefing;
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
        footPosture = missionPostureLabel(m.opKind);
        if (m.opKind == 2 && o.opKind != 6 && o.opKind != 9) footSupport = "Organic Fire Support + M109A6 HE";
    }
    if (s && theme >= FieldMap && room > 10.3f * e && footGx > 0 && footGz > 0) {
        room -= 10.3f * e;
        if (button({x + room + .4f * e, y, 9.9f * e, h}, "locate", fmt("OBJ   %04d %04d", footGx, footGz))) {
            page = Operations;
            mapView.center = {footGx * .1f, footGz * .1f};
            mapView.zoom = 3.f;
            mapView.measuring = false;
            scrollToMap = true;
        }
        tooltip("Center map on the selected sector objective.");
    }
    if (room > 12 * e) {
        label({x, y - .12f * e, room, 1.38f * e}, footTitle, p.ink, 1.08f, true);
        label({x, y + 1.25f * e, room, 1.21f * e}, fmt("%s   /   %s", footPosture, footSupport), p.muted, .94f);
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
    map::shutdown();
    if (relief.texture) glDeleteTextures(1, &relief.texture);
    relief = {};
}
void reset() {
    page = Operations;
    mapView.fit();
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
    } else if (page == Operations)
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
    ui.label({pad, fy, foot.w - 2 * pad - fbtnW - e, fbtnH},
             fmt("Day %d   %02d:00   /   %d CP   /   %d salvage   /   %d%% intel   /   %d%% threat",
                 in.strategic.clock.day(), in.strategic.clock.hourOfDay(), eco.commandPoints, eco.salvage,
                 eco.intelAccuracy, eco.aiPressure),
             p.muted, .96f);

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
    const auto* rep = (in.report && in.report->hasBattle) ? in.report : nullptr;

    ImGui::SetCursorScreenPos({rx, ry});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {.8f * e, .65f * e});
    ImGui::BeginChild("##updateBrief", {rw, rh}, ImGuiChildFlags_Borders);
    ImGui::PushTextWrapPos(0);
    auto tline = [&](Color c, const std::string& str) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(c), "%s", str.c_str());
    };
    static const char* const kCorr[4] = {"RED", "GRN", "YEL", "BLU"};

    if (rep) {
        bool victory = rep->won && !rep->kia;
        tline(victory ? p.accent : p.red,
              fmt("CAMPAIGN UPDATE   /   %s", victory ? (rep->opKind == 2 ? "SECTOR HELD" : "VICTORY")
                                                      : (rep->kia ? "COMMANDER KIA" : "DEFEAT")));
        tline(p.ink, fmt("%s  (%s)", rep->title, missionPostureLabel(rep->opKind)));
        if (rep->sectorName[0]) {
            const char* o0 = sectorOwnerName(rep->ownerBefore);
            const char* o1 = sectorOwnerName(rep->ownerAfter);
            tline(rep->flipped ? p.gold : p.muted,
                  fmt("%s: NATO control %d%% -> %d%%  (%s%s)", rep->sectorName, rep->ctrlBefore, rep->ctrlAfter,
                      rep->flipped ? fmt("%s -> %s", o0, o1).c_str() : o1, rep->flipped ? " FLIPPED" : ""));
        }
        if (rep->won && !rep->kia) {
            tline(p.blue, fmt("Rewards: +%d CP, +%d salvage", rep->rewardCp, rep->salvage));
        }
        if (rep->blueName[0]) {
            tline(p.blue, fmt("NATO   %s: -%d (%d/%d left)", rep->blueName, rep->blueLosses, rep->blueAlive,
                              rep->blueMax));
        }
        if (rep->redName[0]) {
            tline(p.red, fmt("OPFOR  %s: -%d (%d/%d left)", rep->redName, rep->redLosses, rep->redAlive, rep->redMax));
        }
        if (rep->ticksFired > 0) {
            tline(p.gold, fmt("Clock advanced %d tick(s) (%dh) - AI fronts & resupply updated.", rep->ticksFired,
                              rep->ticksFired * StrategicClock::kTickHours));
        }
    } else {
        tline(p.accent, "CAMPAIGN UPDATE   /   MORNING INTELLIGENCE BRIEF");
        tline(p.muted, fmt("Day %d, %02d:00   |   %d W - %d L", in.strategic.clock.day(),
                           in.strategic.clock.hourOfDay(), in.strategic.lastWins, in.strategic.lastLosses));
    }

    int bOut = 0, rOut = 0;
    auto outcome = evaluateTheaterOutcome(in.strategic.sectors, in.strategic.formations, bOut, rOut);
    if (outcome == TheaterOutcome::NatoVictory)
        tline(p.blue, fmt("THEATER VICTORY: NATO controls %d / 20 sectors!", bOut));
    else if (outcome == TheaterOutcome::OpforVictory)
        tline(p.red, fmt("THEATER DEFEAT: OPFOR controls %d / 20 sectors.", rOut));

    const char* ev = (rep && rep->eventText[0]) ? rep->eventText : eco.lastEventText;
    if (ev && ev[0]) tline(p.gold, fmt("Intel: %s", ev));

    ImGui::Separator();
    tline(p.accent, "ACTIVE FRONT SUMMARY");
    for (int f = 0; f < 4; ++f) {
        int secIdx = activeSectorForFront(in.strategic.sectors, f);
        if (secIdx < 0 || !in.strategic.sectors[secIdx].valid) continue;
        const auto& sec = in.strategic.sectors[secIdx];
        int bi = pickEngagedFormation(in.strategic.formations, Side::Blue, f);
        int ri = pickEngagedFormation(in.strategic.formations, Side::Red, f);
        const char* bName = (bi >= 0) ? in.strategic.formations[bi].name : "Reserve";
        const char* rName = (ri >= 0) ? in.strategic.formations[ri].name : "Reserve";
        Color fCol = (sec.owner == 0) ? p.blue : (sec.owner == 1) ? p.red : p.gold;
        tline(fCol, fmt("%s%s  %s  /  %s %d%%  (%04d %04d)", (f == in.strategic.playerFront) ? "> " : "  ", kCorr[f],
                        sec.name, sectorOwnerName(sec.owner), sec.control, sec.gx, sec.gz));
        if (bi >= 0 && ri >= 0) {
            const auto& bf = in.strategic.formations[bi];
            const auto& rf = in.strategic.formations[ri];
            tline(p.muted, fmt("  %s %d/%d  vs  %s %d/%d", bName, bf.totalAlive(), bf.totalMax(), rName,
                               rf.totalAlive(), rf.totalMax()));
        } else {
            tline(p.muted, fmt("  %s  vs  %s", bName, rName));
        }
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
