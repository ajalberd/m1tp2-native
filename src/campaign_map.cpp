// Operations overlay on the native 192 km theater. No external map service.
#define NOMINMAX
#include "campaign_map.h"
#include "campaign_styles.h"
#include <SDL3/SDL_opengl.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include <array>

namespace m1::campaign_ui::map {
namespace {
using namespace dynamic;
using Color = ImU32;
constexpr Color rgb(unsigned hex, int alpha = 255) {
    return IM_COL32(hex >> 16, (hex >> 8) & 255, hex & 255, alpha);
}
Color alpha(Color c, int a) {
    return (c & 0xffffff) | (Color(a) << 24);
}
constexpr float extent = 192;
struct Ink {
    Color land, forest, water, ink, road, secondary, town, blue, red, front;
};
constexpr Ink inks[] = {{rgb(0xede6cb), rgb(0x91ae82), rgb(0x66adcb), rgb(0x272a21), rgb(0xbe6641), rgb(0x967e56),
                         rgb(0x594d41), rgb(0x1057a0), rgb(0xb42921), rgb(0x952721)},
                        {rgb(0x263c4c), rgb(0x102c2e), rgb(0x519cb6), rgb(0xe4edeb), rgb(0xc5aa76), rgb(0x89988e),
                         rgb(0xd4ccac), rgb(0x6acaff), rgb(0xff8980), rgb(0xffad81)},
                        {rgb(0xa3a474), rgb(0x384f39), rgb(0x42899a), rgb(0xfffbe7), rgb(0xf1d096), rgb(0xb6a77e),
                         rgb(0x433c2f), rgb(0x7fd1ff), rgb(0xff9384), rgb(0xffc09e)},
                        {rgb(0x535c39), rgb(0x22361c), rgb(0x2380ec), rgb(0xffe45e), rgb(0x8fb0c4), rgb(0xb98a58),
                         rgb(0xf5f2e6), rgb(0x2692ff), rgb(0xe33030), rgb(0xffb648)}};
static_assert(std::size(inks) == StyleCount - FieldMap);

// Short 1998-style unit designations for NATO/OPFOR counters.
std::string shortUnitTag(const char* name) {
    if (!name || !name[0]) return "";
    if (std::strstr(name, "1st Cav")) return "1CAV";
    if (std::strstr(name, "2nd Mech")) return "2MEC";
    if (std::strstr(name, "3rd Armd")) return "3ACR";
    if (std::strstr(name, "PzBtl 104")) return "PB104";
    if (std::strstr(name, "1st Rgt")) return "1UK";
    if (std::strstr(name, "IV Corps")) return "4RES";
    if (std::strstr(name, "11th Gds")) return "11GT";
    if (std::strstr(name, "24th Motor")) return "24MR";
    if (std::strstr(name, "42nd Tank")) return "42TR";
    if (std::strstr(name, "7th Recon")) return "7REC";
    if (std::strstr(name, "19th Shock")) return "19ST";
    if (std::strstr(name, "33rd Res")) return "33MR";
    std::string out;
    for (const char* p = name; *p && out.size() < 5; ++p)
        if ((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z')) out += *p;
    return out;
}
struct Road {
    ImVec2 a, b;
    int type;
};
struct Site {
    ImVec2 at;
    int type;
};
struct Sheet {
    GLuint texture = 0;
    int style = -1;
    std::string path;
    std::vector<Road> roads;
    std::vector<Site> sites;
    void load(const Input& in, int theme);
} sheet;

std::string file(const Input& in, const char* name) {
    if (in.resolveWorldFile) return in.resolveWorldFile(in.worldDir, in.board.world, name);
    return std::string(in.worldDir) + name;
}
template <class T> bool readGrid(const std::string& path, std::vector<T>& data) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = std::fread(data.data(), sizeof(T), data.size(), f) == data.size();
    std::fclose(f);
    return ok;
}
void Sheet::load(const Input& in, int theme) {
    if (style == theme && path == in.worldDir) return;
    if (texture) glDeleteTextures(1, &texture);
    *this = {};
    style = theme;
    path = in.worldDir;
    if (FILE* f = std::fopen(file(in, "objects.txt").c_str(), "r")) {
        char buf[256];
        auto valid = [](int x, int z) { return x >= 0 && z >= 0 && x <= 192000 && z <= 192000; };
        while (std::fgets(buf, sizeof buf, f)) {
            int t, x, z, xx, zz;
            if (std::sscanf(buf, " ROAD %d%d%d%d%d", &t, &x, &z, &xx, &zz) == 5 && valid(x, z) && valid(xx, zz) &&
                (x != xx || z != zz) && roads.size() < 4096)
                roads.push_back({{x * .001f, z * .001f}, {xx * .001f, zz * .001f}, t});
            else if (std::sscanf(buf, " TOWN %d%d%d", &t, &x, &z) == 3 && valid(x, z) && sites.size() < 4096)
                sites.push_back({{x * .001f, z * .001f}, t});
        }
        std::fclose(f);
    }
    std::vector<uint32_t> height(65536);
    std::vector<uint16_t> terrain(65536);
    if (!readGrid(file(in, "height.dat"), height) || !readGrid(file(in, "terrain.dat"), terrain)) return;
    std::vector<uint16_t> treerun(65536, 0);
    readGrid(file(in, "treerun.dat"), treerun);
    float hMin = float(height[0]), hMax = float(height[0]);
    for (uint32_t hv : height) {
        hMin = std::min(hMin, float(hv));
        hMax = std::max(hMax, float(hv));
    }
    float hRange = std::max(1.f, hMax - hMin);
    // Smooth only the printed relief. The native terrain is untouched.
    struct Sample {
        float height, wood, water, tree;
    };
    std::vector<Sample> samples(65536);
    for (int i = 0; i < 65536; ++i) {
        float h = 0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                int j = std::clamp((i >> 8) + y, 0, 255) * 256 + std::clamp((i & 255) + x, 0, 255);
                h += float(height[j]) * (x ? 1 : 2) * (y ? 1 : 2);
            }
        auto fraction = [&](int k) { return .5f * (((terrain[i] & 15) == k) + (((terrain[i] >> 8) & 15) == k)); };
        samples[i] = {h / 16, fraction(6), fraction(7), (treerun[i] & 15) ? 1.f : 0.f};
    }
    const Ink& p = inks[theme - FieldMap];
    constexpr int factor = 6, n = 256 * factor;
    std::vector<Color> pixels(n * n);
    unsigned seed = 127;
    auto lerp = [](float f, float g, float t) { return f + (g - f) * t; };
    auto blendColor = [&](Color c0, Color c1, float t) {
        t = std::clamp(t, 0.f, 1.f);
        auto ch = [&](int bits) {
            return lerp(float((c0 >> bits) & 255), float((c1 >> bits) & 255), t);
        };
        return IM_COL32(int(ch(0)), int(ch(8)), int(ch(16)), 255);
    };
    static constexpr Color kClassicTiles[6] = {
        rgb(0x5b643f), // 0 grasslt
        rgb(0x475132), // 1 grassdk
        rgb(0x746e46), // 2 fieldlt
        rgb(0x585535), // 3 fielddk
        rgb(0x8a7e57), // 4 transg
        rgb(0x7c6a4b), // 5 rockg
    };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            int ix = std::min(x / factor, 254), iy = std::min(y / factor, 254);
            int i = iy * 256 + ix;
            float u = std::min(float(x) / factor - ix, 1.f), v = std::min(float(y) / factor - iy, 1.f);
            auto a = samples[i], b = samples[i + 1], c = samples[i + 256], d = samples[i + 257];
            auto sample = [&](float Sample::* field) {
                return lerp(lerp(a.*field, b.*field, u), lerp(c.*field, d.*field, u), v);
            };
            float h = sample(&Sample::height);
            float slope =
                lerp(b.height - a.height, d.height - c.height, v) + lerp(c.height - a.height, d.height - b.height, u);
            seed = seed * 1664525u + 1013904223u;
            float grain = (float(seed >> 24) - 128) / 128;
            float woodFrac = sample(&Sample::wood);
            float waterFrac = sample(&Sample::water);
            if (theme == Classic1998) {
                // Authentic 1998 topo: hypsometric hills, real farmland/grass tiles,
                // stippled pine forests, hedgerows from treerun.dat, vivid shoreline water.
                bool water = waterFrac > .26f;
                if (water) {
                    bool shore = waterFrac < .68f;
                    float wTone = shore ? -42.f : (grain * 6.f + (waterFrac > .9f ? 10.f : 0.f));
                    auto wc = [&](int bits) { return std::clamp(int(float((p.water >> bits) & 255) + wTone), 0, 255); };
                    pixels[y * n + x] = IM_COL32(wc(0), wc(8), wc(16), 255);
                    continue;
                }
                auto tileColor = [&](int idx) {
                    int tLo = std::min(int(terrain[idx] & 15), 5);
                    int tHi = std::min(int((terrain[idx] >> 8) & 15), 5);
                    return blendColor(kClassicTiles[tLo], kClassicTiles[tHi], .5f);
                };
                // Bilinearly blend neighboring terrain tiles to avoid visible square grid seams
                // while keeping the crisp 1998 ordered-dither forest canopy below.
                Color base = blendColor(blendColor(tileColor(i), tileColor(i + 1), u),
                                        blendColor(tileColor(i + 256), tileColor(i + 257), u), v);
                // Hypsometric elevation ramp matching the sunlit Polish ridges in the 1998 map.
                float hn = std::clamp((h - hMin) / hRange, 0.f, 1.f);
                if (hn > .44f) {
                    float tHigh = std::clamp((hn - .44f) / .44f, 0.f, 1.f);
                    base = blendColor(base, hn > .74f ? rgb(0xc7b58a) : rgb(0xa8976b), tHigh * .76f);
                } else if (hn < .22f) {
                    base = blendColor(base, rgb(0x3a4329), (.22f - hn) * 1.1f);
                }
                // Directional NW hillshade + crisp topographic contour lines.
                float shade = std::clamp(slope, -20.f, 20.f) * 2.15f + grain * 4.5f;
                float interval = hRange / 9.f;
                float ct = (h - hMin) / interval;
                float cDist = std::abs(ct - std::round(ct)) * interval;
                if (cDist < interval * .055f) shade -= 15.f * (1.f - cDist / (interval * .055f));
                // Stippled 1998 pine forest canopy using ordered 2x2 dither (pixel-level, organic edge).
                static constexpr float kBayer[4] = {.12f, .62f, .87f, .37f};
                float bayer = kBayer[(y & 1) * 2 + (x & 1)];
                float woods = std::clamp((woodFrac - .24f) * 2.3f + grain * .12f, 0.f, 1.f);
                if (woods > .15f) {
                    bool darkDot = woods > bayer;
                    Color fCol = darkDot ? rgb(0x1b2e16) : rgb(0x364d2a);
                    base = blendColor(base, fCol, std::clamp(woods * 1.25f, 0.f, .92f));
                    shade *= (1.f - woods * .45f);
                } else if (sample(&Sample::tree) > .42f && ((x + y) & 1) == 0 && grain > -.2f) {
                    // Subtle hedgerow/treeline stipple along real battle treelines.
                    base = blendColor(base, rgb(0x283a20), .44f);
                }
                auto ch = [&](int bits) { return std::clamp(int(float((base >> bits) & 255) + shade), 0, 255); };
                pixels[y * n + x] = IM_COL32(ch(0), ch(8), ch(16), 255);
                continue;
            }
            float woods = std::clamp((woodFrac - .30f) * 2.6f + grain * .19f, 0.f, 1.f);
            bool water = waterFrac > .26f;
            float shade = grain * (3 + woods * 8);
            if (!water) {
                float strength = theme == ReliefMap ? 2.3f : .67f;
                shade += std::clamp(slope, -22.f, 22.f) * strength;
                if (theme != ReliefMap) {
                    float interval = 50.f;
                    float t = h / interval;
                    float dist = std::abs(t - std::round(t)) * interval;
                    shade += std::max(0.f, 1 - dist / 2.f) * (theme == NightMap ? 15 : -32);
                } else {
                    int kind = terrain[i] & 15;
                    if (kind == 1 || kind == 3) shade -= 9;
                    if (kind == 2 || kind == 3) shade += (x + y) % 4 < 2 ? 6 : -5;
                }
            }
            auto channel = [&](int bits) {
                auto val = [&](Color color) { return float((color >> bits) & 255); };
                float base = water ? val(p.water) : lerp(val(p.land), val(p.forest), woods);
                return std::clamp(int(base + shade), 0, 255);
            };
            pixels[y * n + x] = IM_COL32(channel(0), channel(8), channel(16), 255);
        }
    GLint old;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &old);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindTexture(GL_TEXTURE_2D, old);
}

struct Map {
    const DynamicCampaignSlot& s;
    const DirectorOpOffer& order;
    const Ink& p;
    const char* worldName;
    View& view;
    ImVec2 pos, size;
    float e, scale;
    bool paper, classic;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 end() const { return {pos.x + size.x, pos.y + size.y}; }
    ImVec2 project(ImVec2 a) const {
        return {pos.x + size.x / 2 + (a.x - view.center.x) * scale,
                pos.y + size.y / 2 + (a.y - view.center.y) * scale};
    }
    ImVec2 point(int i) const { return project({s.sectors[i].gx * .1f, s.sectors[i].gz * .1f}); }
    ImVec2 world(ImVec2 a) const {
        return {(a.x - pos.x - size.x / 2) / scale + view.center.x,
                (a.y - pos.y - size.y / 2) / scale + view.center.y};
    }
    bool visible(ImVec2 a, float pad = 0) const {
        return a.x >= pos.x + pad && a.x < end().x - pad && a.y >= pos.y + pad && a.y < end().y - pad;
    }
    Color backing() const { return paper ? rgb(0xf7f1d9) : classic ? rgb(0x0b0e09) : rgb(0x0a151e); }
    void text(ImVec2 at, const char* name, float font, Color col, bool halo = true) {
        auto f = ImGui::GetFont();
        float w = f->CalcTextSizeA(font, FLT_MAX, 0, name).x;
        ImVec2 start{std::round(at.x - w / 2), std::round(at.y - font / 2)};
        if (halo) {
            float d = std::max(1.f, std::round((classic ? .068f : .061f) * e));
            Color hc = alpha(backing(), classic ? 245 : 232);
            for (int i : {-1, 1}) {
                dl->AddText(f, font, {start.x + d * i, start.y}, hc, name);
                dl->AddText(f, font, {start.x, start.y + d * i}, hc, name);
            }
            if (classic) {
                for (int dy : {-1, 1})
                    for (int dx : {-1, 1})
                        dl->AddText(f, font, {start.x + d * dx, start.y + d * dy}, hc, name);
            }
        }
        dl->AddText(f, font, start, col, name);
    }
    int spacingKm() const { return scale / e > 1.08f ? 5 : scale / e > .52f ? 10 : 20; }
    void base();
    void front();
    void symbol(ImVec2 at, const Formation& unit);
    int overlay(bool hovered, bool click);
    void marginalia(bool hovered);
};

void Map::base() {
    auto a = project({0, 0}), z = project({extent, extent});
    dl->AddRectFilled(pos, end(), p.land);
    if (sheet.texture) dl->AddImage(ImTextureID(sheet.texture), a, z);
    if (classic && view.zoom < 1.8f && worldName && worldName[0]) {
        std::string wlabel;
        for (const char* q = worldName; *q; ++q) {
            if (!wlabel.empty()) wlabel += ' ';
            char ch = *q;
            if (ch >= 'a' && ch <= 'z') ch -= 32;
            wlabel += ch;
        }
        ImVec2 wm = project({60, 35});
        if (visible(wm, 2 * e)) {
            text({wm.x + 1, wm.y + 1}, wlabel.c_str(), 1.32f * e, alpha(rgb(0x0c100a), 140), false);
            text(wm, wlabel.c_str(), 1.32f * e, alpha(rgb(0xf2ecc8), 145), false);
        }
    }
    if (view.roads) {
        for (bool center : {false, true})
            for (auto& road : sheet.roads) {
                ImVec2 start = project(road.a), finish = project(road.b);
                if (std::max(start.x, finish.x) < pos.x || std::min(start.x, finish.x) > end().x ||
                    std::max(start.y, finish.y) < pos.y || std::min(start.y, finish.y) > end().y)
                    continue;
                float mult = classic ? 1.15f : 1.f;
                float width = e * (road.type == 1 ? .084f : .054f) * mult * std::sqrt(view.zoom);
                Color casing = classic ? rgb(0x141a12, 195) : alpha(backing(), 124);
                dl->AddLine(start, finish,
                            center ? alpha(road.type == 1 ? p.road : p.secondary, classic ? 235 : 215) : casing,
                            std::max(1.f, width) + (center ? 0 : (classic ? .11f : .09f) * e));
            }
        for (auto& site : sheet.sites) {
            auto c = project(site.at);
            if (!visible(c)) continue;
            float r = std::max(1.f, e * (site.type == 1 ? .099f : site.type == 2 ? .078f : .058f) *
                                        (classic ? 1.15f : 1.f) * std::sqrt(view.zoom));
            if (site.type == 4) {
                if (classic) dl->AddCircleFilled(c, 3.2f * r, rgb(0x1e6dd6, 210), 12);
                dl->AddLine({c.x - 2 * r, c.y + 3 * r}, {c.x + 2 * r, c.y - 3 * r}, p.town, 2 * r);
            } else if (classic) {
                dl->AddRectFilled({c.x - r - 1, c.y - r - 1}, {c.x + r + 1, c.y + r + 1}, rgb(0x0c0f0a, 220));
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r},
                                  alpha(p.town, site.type == 1 ? 250 : site.type == 2 ? 230 : 185));
            } else {
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, alpha(p.town, 198));
            }
        }
    }
    // Square grid in native X/Z kilometres. Density changes with magnification.
    int spacing = spacingKm();
    for (int i = 0; i < 192; i += spacing) {
        auto c = project({float(i), float(i)});
        Color col = alpha(classic ? rgb(0xdde0be) : p.ink, i % (spacing * 2) ? (classic ? 22 : 40) : (classic ? 44 : 70));
        char n[12];
        std::snprintf(n, sizeof n, "%02d", i);
        if (c.x > pos.x && c.x < end().x) {
            dl->AddLine({c.x, pos.y}, {c.x, end().y}, col);
            if (c.x > pos.x + 3.3f * e && c.x < end().x - 1.1f * e) text({c.x, pos.y + .57f * e}, n, .79f * e, p.ink);
        }
        if (c.y > pos.y && c.y < end().y) {
            dl->AddLine({pos.x, c.y}, {end().x, c.y}, col);
            if (c.y > pos.y + 3.5f * e && c.y < end().y - 2 * e) text({pos.x + .78f * e, c.y}, n, .79f * e, p.ink);
        }
    }
}

// Interpolate the line of contact between active sectors. The lateral bands
// and unit counters indicate corridor assignments, not observed coordinates.
void Map::front() {
    std::array<ImVec2, 4> points;
    for (int i = 0; i < 4; ++i) {
        int idx = activeSectorForFront(s.sectors, i);
        if (idx < 0 || !s.sectors[idx].valid) return;
        points[i] = point(idx);
    }
    std::sort(points.begin(), points.end(), [](auto a, auto b) { return a.y < b.y; });
    auto xAt = [&](float y) {
        if (y <= points[0].y) return points[0].x;
        for (int i = 1; i < 4; ++i)
            if (y <= points[i].y) {
                auto a = points[i - 1], b = points[i];
                float t = (y - a.y) / std::max(1.f, b.y - a.y);
                t = t * t * (3 - 2 * t);
                return std::lerp(a.x, b.x, t);
            }
        return points[3].x;
    };
    float step = .22f * e;
    for (int i = 0; pos.y + i * step < end().y; ++i) {
        float y = pos.y + i * step;
        ImVec2 a{xAt(y), y}, b{xAt(y + step), y + step};
        float mid = std::clamp((a.x + b.x) * .5f, pos.x, end().x);
        dl->AddRectFilled({pos.x, y}, {mid, b.y}, alpha(p.blue, 10));
        dl->AddRectFilled({mid, y}, {end().x, b.y}, alpha(p.red, 14));
        dl->AddLine(a, b, alpha(p.front, 50), e * .52f);
        if (i % 5 < 3) dl->AddLine(a, b, p.front, .135f * e);
    }
}

void Map::symbol(ImVec2 at, const Formation& unit) {
    bool blue = unit.side == int(Side::Blue);
    if (classic) {
        // Authentic 1998 rectangular NATO/OPFOR unit counters with echelon pips & designation.
        Color bg = blue ? rgb(0x2d9cff) : rgb(0xe63630);
        Color ink = blue ? rgb(0x0a1420) : rgb(0x1f0606);
        Color rim = rgb(0x0c100a);
        float r = e * .76f, l = std::max(1.2f, e * .09f);
        auto pt = [&](float x, float y) { return ImVec2(at.x + r * x, at.y + r * y); };
        dl->AddRectFilled({pt(-1, -.66f).x - 1.5f, pt(-1, -.66f).y - 1.5f},
                          {pt(1, .66f).x + 1.5f, pt(1, .66f).y + 1.5f}, rim);
        dl->AddRectFilled(pt(-1, -.66f), pt(1, .66f), bg);
        dl->AddRect(pt(-1, -.66f), pt(1, .66f), ink, 0, 0, l);
        auto role = FormationRole(unit.role);
        if (role == FormationRole::Mech || role == FormationRole::Recon) {
            dl->AddLine(pt(-.92f, .59f), pt(.92f, -.59f), ink, l);
            if (role == FormationRole::Mech) dl->AddLine(pt(-.92f, -.59f), pt(.92f, .59f), ink, l);
        }
        if (role != FormationRole::Recon && role != FormationRole::Reserve)
            dl->AddRect(pt(-.62f, -.32f), pt(.62f, .32f), ink, .32f * r, 0, l);
        const char* pips = std::strstr(unit.name, "Rgt") ? "III" : "II";
        text({at.x, at.y - r * 1.18f}, pips, .66f * e, blue ? rgb(0x9bd2ff) : rgb(0xff9a94));
        std::string tag = shortUnitTag(unit.name);
        if (!tag.empty()) text({at.x, at.y + r * 1.22f}, tag.c_str(), .62f * e, blue ? rgb(0x9bd2ff) : rgb(0xff9e98));
        return;
    }
    Color bg = blue ? rgb(0x86caff) : rgb(0xff9287), ink = rgb(0x121c24);
    float r = e * .78f, l = std::max(1.f, e * .084f);
    auto pt = [&](float x, float y) { return ImVec2(at.x + r * x, at.y + r * y); };
    if (blue) {
        dl->AddRectFilled(pt(-1, -.65f), pt(1, .65f), bg);
        dl->AddRect(pt(-1, -.65f), pt(1, .65f), ink, 0, 0, l);
    } else {
        ImVec2 diamond[] = {pt(0, -1), pt(1.16f, 0), pt(0, 1), pt(-1.16f, 0)};
        dl->AddConvexPolyFilled(diamond, 4, bg);
        dl->AddPolyline(diamond, 4, ink, ImDrawFlags_Closed, l);
    }
    auto role = FormationRole(unit.role);
    if (role == FormationRole::Mech || role == FormationRole::Recon) {
        float x = blue ? .95f : .59f, y = blue ? .61f : .48f;
        dl->AddLine(pt(-x, y), pt(x, -y), ink, l);
        if (role == FormationRole::Mech) dl->AddLine(pt(-x, -y), pt(x, y), ink, l);
    }
    if (role != FormationRole::Recon && role != FormationRole::Reserve) {
        dl->AddRect(pt(-.61f, -.31f), pt(.61f, .31f), ink, .31f * r, 0, l);
    }
}

int Map::overlay(bool hovered, bool click) {
    const int selected = selectedMission(s);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int hit = -1, formation = -1, answer = -1;
    std::array<int, kMaxSectors> numbers;
    numbers.fill(-1);
    for (int i = 0; i < kMaxMissions; ++i)
        if (s.missions[i].valid && s.missions[i].sectorIdx < kMaxSectors) numbers[s.missions[i].sectorIdx] = i;
    auto nearPoint = [&](ImVec2 a) { return hovered && std::hypot(a.x - mouse.x, a.y - mouse.y) < e; };
    // Keep map text away from counters, objectives and previously placed names.
    struct Bounds {
        float x, y, w, h;
    };
    std::vector<Bounds> used;
    // Reserve space for the scale bar, cursor readout, compass and grid numbers.
    float bar = spacingKm() * scale + 4.7f * e;
    used.push_back({pos.x + bar / 2, end().y - .82f * e, bar / 2, .7f * e});
    used.push_back({end().x - 4.6f * e, end().y - .82f * e, 4.6f * e, .7f * e});
    used.push_back({pos.x + 1.64f * e, pos.y + 1.55f * e, 1.1f * e, 1.55f * e});
    used.push_back({pos.x + size.x / 2, pos.y + .57f * e, size.x / 2, .51f * e});
    used.push_back({pos.x + .78f * e, pos.y + size.y / 2, .78f * e, size.y / 2});
    auto fits = [&](ImVec2 c, float w) {
        if (!visible({c.x - w, c.y - .54f * e}) || !visible({c.x + w, c.y + .54f * e})) return false;
        for (auto area : used)
            if (std::abs(c.x - area.x) < area.w + w && std::abs(c.y - area.y) < area.h + .54f * e) return false;
        return true;
    };
    // Point the OBJ reticle directly at the selected sector's relocated coordinates
    // in Dynamic mode (instead of the un-relocated stock Director offer).
    int objX = order.objGridX, objZ = order.objGridZ;
    bool onSector = false;
    if (selected >= 0 && s.missions[selected].valid && s.missions[selected].sectorIdx < kMaxSectors) {
        const auto& sec = s.sectors[s.missions[selected].sectorIdx];
        if (sec.valid && sec.gx > 0 && sec.gz > 0) {
            objX = sec.gx;
            objZ = sec.gz;
            onSector = true;
        }
    }
    auto target = project({objX * .1f, objZ * .1f});
    bool showTarget = !onSector && objX > 0 && objZ > 0 && visible(target, .7f * e);
    Color gold = paper ? rgb(0x8c3812) : rgb(0xffcb69);
    if (showTarget) {
        float r = .62f * e;
        for (int i = 0; i < kMaxSectors; ++i) {
            if (numbers[i] < 0) continue;
            auto at = point(i);
            if (std::hypot(at.x - target.x, at.y - target.y) < .8f * e) r = 1.21f * e;
        }
        for (int pass = 0; pass < 2; ++pass) {
            float l = pass ? .09f * e : .21f * e;
            Color color = pass ? gold : backing();
            dl->AddCircle(target, r, color, 24, l);
            for (int sign : {-1, 1}) {
                dl->AddLine({target.x + sign * r * .57f, target.y}, {target.x + sign * r * 1.52f, target.y}, color,
                            l);
                dl->AddLine({target.x, target.y + sign * r * .57f}, {target.x, target.y + sign * r * 1.52f}, color,
                            l);
            }
        }
        used.push_back({target.x, target.y, .91f * e, .91f * e});
    }
    for (int i = 0; i < kMaxSectors; ++i) {
        const auto& sec = s.sectors[i];
        if (!sec.valid) continue;
        ImVec2 at = point(i);
        if (!visible(at)) continue;
        if (nearPoint(at)) hit = i;
        int mission = numbers[i];
        float r = (mission < 0 ? .29f : .68f) * e;
        Color side = sec.owner == 0 ? p.blue : sec.owner == 1 ? p.red : p.front;
        used.push_back({at.x, at.y, r + .08f * e, r + .08f * e});
        if (mission < 0) {
            if (sec.kind == int(SectorKind::Crossing)) {
                for (int j : {-1, 1}) {
                    auto a = ImVec2{at.x + j * .15f * e, at.y - .36f * e}, z = ImVec2{a.x, at.y + .36f * e};
                    dl->AddLine(a, z, backing(), e * .27f);
                    dl->AddLine(a, z, side, e * .15f);
                }
            } else if (sec.kind == int(SectorKind::Depot)) {
                dl->AddRectFilled({at.x - r, at.y - r}, {at.x + r, at.y + r}, side);
                dl->AddRect({at.x - r, at.y - r}, {at.x + r, at.y + r}, backing());
            } else if (sec.kind == int(SectorKind::Ridge)) {
                dl->AddTriangleFilled({at.x, at.y - r * 1.3f}, {at.x - r * 1.35f, at.y + r},
                                      {at.x + r * 1.35f, at.y + r}, side);
            } else {
                dl->AddCircleFilled(at, r + .08f * e, backing(), 16);
                dl->AddCircleFilled(at, r, side, 16);
                if (sec.value > 1) dl->AddCircleFilled(at, .12f * e, backing(), 12);
                if (sec.kind == int(SectorKind::Airfield)) {
                    dl->AddLine({at.x - .56f * e, at.y}, {at.x + .56f * e, at.y}, side, e * .13f);
                    dl->AddLine({at.x, at.y - .53f * e}, {at.x, at.y + .53f * e}, side, e * .13f);
                }
            }
        } else {
            const auto& m = s.missions[mission];
            bool on = mission == selected;
            if (view.units) {
                for (int f : {int(m.blueFormation), int(m.redFormation)}) {
                    if (f >= kMaxFormations || !s.formations[f].valid) continue;
                    auto& unit = s.formations[f];
                    float sign = unit.side == 0 ? -1.f : 1.f;
                    ImVec2 pin{at.x + sign * (classic ? 2.55f : 2.42f) * e, at.y - (classic ? .48f : .23f) * e};
                    if (!visible(pin, e)) continue;
                    used.push_back({pin.x, pin.y, .95f * e, (classic ? 1.25f : .83f) * e});
                    symbol(pin, unit);
                    if (nearPoint(pin)) {
                        hit = i;
                        formation = f;
                    }
                }
            }
            if (on) {
                dl->AddCircle(at, r + .29f * e, rgb(0x1b2022), 36, .19f * e);
                dl->AddCircle(at, r + .29f * e, rgb(0xffc758), 36, .095f * e);
            }
            dl->AddCircleFilled(at, r + .07f * e, rgb(0x0e1823), 28);
            dl->AddCircleFilled(at, r, on ? rgb(0xffcb61) : rgb(0xfff8df), 28);
            char num[8];
            std::snprintf(num, sizeof num, "%d", mission + 1);
            text(at, num, 1.14f * e, rgb(0x14191b), false);
        }
    }
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < kMaxSectors; ++i) {
            const auto& sec = s.sectors[i];
            bool objective = numbers[i] >= 0;
            if (!sec.valid || objective != (pass == 0)) continue;
            auto at = point(i);
            if (!visible(at)) continue;
            float font = (objective ? 1.09f : .95f) * e;
            float w = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, 0, sec.name).x / 2 + .17f * e;
            for (auto offset : {ImVec2{0, 1}, ImVec2{.75f, 1}, ImVec2{-.75f, 1}, ImVec2{0, -1}, ImVec2{-1, 0},
                                ImVec2{1, 0}, ImVec2{-.5f, 1}, ImVec2{.5f, 1}, ImVec2{-.5f, -1}, ImVec2{.5f, -1},
                                ImVec2{0, 1.55f}, ImVec2{0, -1.55f}, ImVec2{0, 2.1f}, ImVec2{0, -2.1f}}) {
                if (!objective && std::abs(offset.x) == .75f) continue;
                ImVec2 c{at.x + offset.x * (w + .5f * e), at.y + offset.y * (objective ? 1.56f : 1.03f) * e};
                if (!fits(c, w)) continue;
                used.push_back({c.x, c.y, w, .55f * e});
                if (hovered && std::abs(mouse.x - c.x) < w && std::abs(mouse.y - c.y) < .57f * e) hit = i;
                if (objective) {
                    dl->AddRectFilled({c.x - w, c.y - .52f * e}, {c.x + w, c.y + .55f * e},
                                      alpha(backing(), classic ? 236 : 226), classic ? 0 : .1f * e);
                    if (classic)
                        dl->AddRect({c.x - w, c.y - .52f * e}, {c.x + w, c.y + .55f * e}, alpha(p.ink, 140), 0, 0, 1);
                }
                text(c, sec.name, font, p.ink, !objective);
                break;
            }
        }
    if (showTarget) {
        for (auto offset : {ImVec2{2, 0}, ImVec2{-2, 0}, ImVec2{0, 1.55f}, ImVec2{0, -1.55f}, ImVec2{1.86f, 1.18f},
                            ImVec2{-1.86f, 1.18f}}) {
            ImVec2 c{target.x + offset.x * e, target.y + offset.y * e};
            if (!fits(c, e)) continue;
            text(c, "OBJ", .97f * e, gold);
            break;
        }
    }
    if (hit >= 0 && (!view.measuring || click)) {
        if (click) view.measuring = false;
        auto& sec = s.sectors[hit];
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {.68f * e, .5f * e});
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(29 * e, ImGui::GetIO().DisplaySize.x * .85f));
        ImGui::Text("%s   /   %s    %04d %04d", sec.name, sectorKindName(sec.kind), sec.gx, sec.gz);
        ImGui::Text("%s   /   NATO control %d%%   /   Damage %d%%", sectorOwnerName(sec.owner), sec.control,
                    sec.damage);
        if (formation >= 0) ImGui::Text("Assigned to corridor    %s", s.formations[formation].name);
        for (int i = 0; i < kMaxMissions; ++i) {
            auto& m = s.missions[i];
            if (!m.valid || m.front != sec.front) continue;
            if (m.blueFormation < kMaxFormations) {
                auto& f = s.formations[m.blueFormation];
                ImGui::Text("NATO    %s   %d/%d", f.name, f.totalAlive(), f.totalMax());
            }
            if (m.redFormation < kMaxFormations)
                ImGui::Text("OPFOR   %s   ~%d vehicles", s.formations[m.redFormation].name, m.estimatedEnemy);
            ImGui::Text("Select %d    %s", i + 1, m.title);
            if (click) answer = i;
            break;
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
        ImGui::PopStyleVar();
    }
    return answer;
}

void Map::marginalia(bool hovered) {
    ImVec2 o{pos.x + 1.64f * e, pos.y + 2.08f * e};
    text({o.x, o.y - 1.21f * e}, "N", .89f * e, p.ink);
    dl->AddCircle(o, .62f * e, p.ink, 32, .068f * e);
    dl->AddTriangleFilled({o.x, o.y - .83f * e}, {o.x + .39f * e, o.y + .56f * e}, {o.x, o.y + .26f * e}, backing());
    dl->AddTriangleFilled({o.x, o.y - .83f * e}, {o.x, o.y + .26f * e}, {o.x - .39f * e, o.y + .56f * e}, p.ink);
    int km = spacingKm();
    float w = km * scale, y = end().y - .82f * e, x = pos.x + .76f * e;
    dl->AddRectFilled({x - .3f * e, y - .68f * e}, {x + w + 3.85f * e, y + .58f * e}, alpha(backing(), 215));
    dl->AddRectFilled({x, y - .16f * e}, {x + w, y + .11f * e}, p.ink);
    dl->AddRectFilled({x + w * .5f, y - .13f * e}, {x + w - .05f * e, y + .07f * e}, backing());
    char buf[96];
    std::snprintf(buf, sizeof buf, "%d km", km);
    text({x + w + 1.86f * e, y}, buf, .94f * e, p.ink, false);
    if (hovered) {
        auto mouse = ImGui::GetIO().MousePos;
        auto pt = world(mouse);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            view.measuring = !view.measuring;
            view.origin = pt;
        }
        if (view.measuring) {
            auto origin = project(view.origin);
            dl->AddLine(origin, mouse, backing(), .20f * e);
            dl->AddLine(origin, mouse, p.ink, .095f * e);
            dl->AddCircleFilled(origin, .22f * e, p.ink);
            std::snprintf(buf, sizeof buf, "Range  %.1f km", std::hypot(pt.x - view.origin.x, pt.y - view.origin.y));
        } else
            std::snprintf(buf, sizeof buf, "Grid  %04d  %04d", int(pt.x * 10), int(pt.y * 10));
        dl->AddRectFilled({end().x - 9 * e, y - .68f * e}, {end().x - .2f * e, y + .58f * e}, alpha(backing(), 225));
        text({end().x - 4.6f * e, y}, buf, .94f * e, p.ink, false);
    }
}
} // namespace

void shutdown() {
    if (sheet.texture) glDeleteTextures(1, &sheet.texture);
    sheet = {};
}

int draw(const Input& in, int theme, View& view, ImVec2 pos, ImVec2 size, float em) {
    sheet.load(in, theme);
    // Fit the strategic sectors first. Never distort the scale on wide displays.
    float base = std::min(size.x / 150.f, size.y / 151.f);
    size.x = std::min(size.x, extent * base);
    size.y = std::min(size.y, extent * base);
    ImGui::SetCursorScreenPos(pos);
    bool click = ImGui::InvisibleButton("##theaterSheet", size);
    if (ImGui::GetScrollMaxY() <= 1 || ImGui::GetIO().KeyCtrl) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    bool hovered = ImGui::IsItemHovered();
    bool drag = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    auto& io = ImGui::GetIO();
    if (hovered && io.MouseWheel && (ImGui::GetScrollMaxY() <= 1 || io.KeyCtrl)) {
        float k = base * view.zoom;
        view.magnify(std::pow(1.25f, io.MouseWheel),
                     {(io.MousePos.x - pos.x - size.x / 2) / k, (io.MousePos.y - pos.y - size.y / 2) / k});
    }
    float scale = base * view.zoom;
    if (drag) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        view.center.x -= io.MouseDelta.x / scale;
        view.center.y -= io.MouseDelta.y / scale;
    }
    auto bound = [&](float& center, float length) {
        float half = std::min(extent / 2, length / (2 * scale));
        center = std::clamp(center, half, extent - half);
    };
    bound(view.center.x, size.x);
    bound(view.center.y, size.y);
    Map m{*in.strategic, in.board.offers[in.board.selectedIdx], inks[theme - FieldMap], in.board.world,
          view,          pos,                                     size,                   em,
          scale,         theme == FieldMap,                       theme == Classic1998};
    m.dl->PushClipRect(pos, m.end(), true);
    m.base();
    m.front();
    auto delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    int choice = m.overlay(hovered && !drag, click && !delta.x && !delta.y);
    m.marginalia(hovered && !drag);
    m.dl->PopClipRect();
    m.dl->AddRect(pos, m.end(), alpha(m.p.ink, 148));
    return choice;
}
} // namespace m1::campaign_ui::map
