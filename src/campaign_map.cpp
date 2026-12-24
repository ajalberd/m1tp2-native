// Operations overlay on the native 192 km theater. No external map service.
#define NOMINMAX
#include "campaign_map.h"
#include "campaign_styles.h"
#include "landmarks.h"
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
    if (std::strstr(name, "1st Armd Div US")) return "1ADUS";
    if (std::strstr(name, "2nd ACR")) return "2ACR";
    if (std::strstr(name, "3rd Armd Div US")) return "3ADUS";
    if (std::strstr(name, "1st Armd Div UK")) return "1ADUK";
    if (std::strstr(name, "24th Mech")) return "24ID";
    if (std::strstr(name, "1st Cav Div")) return "1CD";
    if (std::strstr(name, "Hammurabi")) return "HRG";
    if (std::strstr(name, "Tawakalna")) return "TRG";
    if (std::strstr(name, "Medina")) return "MRG";
    if (std::strstr(name, "3rd Armd Iraq")) return "3AI";
    if (std::strstr(name, "Nebuchadnezzar")) return "NEB";
    if (std::strstr(name, "12th Armd")) return "12AI";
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
    std::vector<landmarks::Landmark> lms;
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
    lms = landmarks::loadFile(file(in, "landmarks.txt"));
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
    static constexpr Color kDesertTiles[6] = {
        rgb(0xc8b282), // 0 sandlt
        rgb(0xb59c6c), // 1 sanddk
        rgb(0xd4bf8f), // 2 dunelt
        rgb(0xa88f62), // 3 wadidk
        rgb(0xbeaa7e), // 4 scrub
        rgb(0x9a825c), // 5 rock
    };
    auto isDesertName = [](const char* str) {
        if (!str || !str[0]) return false;
        std::string lo;
        for (const char* q = str; *q; ++q) lo += char(*q >= 'A' && *q <= 'Z' ? *q + 32 : *q);
        return lo.find("iraq") != std::string::npos || lo.find("egypt") != std::string::npos ||
               lo.find("lybia") != std::string::npos || lo.find("ntc") != std::string::npos;
    };
    const bool desertWorld = isDesertName(in.board.world) || isDesertName(in.worldDir);
    const Color* classicTiles = desertWorld ? kDesertTiles : kClassicTiles;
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
                    return blendColor(classicTiles[tLo], classicTiles[tHi], .5f);
                };
                // Bilinearly blend neighboring terrain tiles to avoid visible square grid seams
                // while keeping the crisp 1998 ordered-dither forest canopy below.
                Color base = blendColor(blendColor(tileColor(i), tileColor(i + 1), u),
                                        blendColor(tileColor(i + 256), tileColor(i + 257), u), v);
                // Hypsometric elevation ramp (warm desert escarpments vs sunlit Polish ridges).
                float hn = std::clamp((h - hMin) / hRange, 0.f, 1.f);
                if (hn > .44f) {
                    float tHigh = std::clamp((hn - .44f) / .44f, 0.f, 1.f);
                    Color hi1 = desertWorld ? rgb(0xdcc796) : rgb(0xc7b58a);
                    Color hi0 = desertWorld ? rgb(0xc3ab7a) : rgb(0xa8976b);
                    base = blendColor(base, hn > .74f ? hi1 : hi0, tHigh * (desertWorld ? .58f : .76f));
                } else if (hn < .22f) {
                    base = blendColor(base, desertWorld ? rgb(0x8f7b54) : rgb(0x3a4329), (.22f - hn) * (desertWorld ? .65f : 1.1f));
                }
                // Directional NW hillshade + crisp topographic contour lines.
                float shade = std::clamp(slope, -20.f, 20.f) * (desertWorld ? 1.85f : 2.15f) + grain * 4.5f;
                float interval = hRange / 9.f;
                float ct = (h - hMin) / interval;
                float cDist = std::abs(ct - std::round(ct)) * interval;
                if (cDist < interval * .055f) shade -= 15.f * (1.f - cDist / (interval * .055f));
                // Stippled canopy / desert scrub using ordered 2x2 dither.
                static constexpr float kBayer[4] = {.12f, .62f, .87f, .37f};
                float bayer = kBayer[(y & 1) * 2 + (x & 1)];
                float woods = std::clamp((woodFrac - .24f) * 2.3f + grain * .12f, 0.f, 1.f);
                if (woods > .15f) {
                    bool darkDot = woods > bayer;
                    Color fCol = desertWorld ? (darkDot ? rgb(0x7c7249) : rgb(0x98895c))
                                             : (darkDot ? rgb(0x1b2e16) : rgb(0x364d2a));
                    base = blendColor(base, fCol, std::clamp(woods * (desertWorld ? .72f : 1.25f), 0.f, .92f));
                    shade *= (1.f - woods * (desertWorld ? .25f : .45f));
                } else if (!desertWorld && sample(&Sample::tree) > .42f && ((x + y) & 1) == 0 && grain > -.2f) {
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
    const LastBattleReport* lastReport;
    bool showMoves;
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
    void symbol(ImVec2 at, const Formation& unit, bool reserve = false);
    ImVec2 frontPin(int sector, bool blue) const {
        const auto at = point(sector);
        return {at.x + (blue ? -1.f : 1.f) * (classic ? 2.55f : 2.42f) * e, at.y - (classic ? .48f : .23f) * e};
    }
    ImVec2 reservePin(bool blue, int slot) const;
    void moves();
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
            float r = std::max(1.f, e * (site.type == 1 ? .11f : site.type == 2 ? .082f : site.type >= 6 ? .105f : .058f) *
                                        (classic ? 1.15f : 1.f) * std::sqrt(view.zoom));
            if (site.type == 4) {
                if (classic) dl->AddCircleFilled(c, 3.2f * r, rgb(0x1e6dd6, 210), 12);
                dl->AddLine({c.x - 2 * r, c.y + 3 * r}, {c.x + 2 * r, c.y - 3 * r}, p.town, 2 * r);
                dl->AddLine({c.x - 1.5f * r, c.y - 2 * r}, {c.x + 1.5f * r, c.y + 2 * r}, p.town, std::max(1.f, r));
            } else if (site.type == 6) {
                // Fortified SAM site radar circle
                dl->AddCircleFilled(c, r * 1.1f, rgb(0xff5d55, 225), 12);
                dl->AddCircle(c, r * 1.9f, rgb(0xff5d55, 130), 12, 1.0f);
            } else if (site.type == 7) {
                // Depot / FOB supply block
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, rgb(0xc47aff, 220));
                dl->AddRect({c.x - r, c.y - r}, {c.x + r, c.y + r}, rgb(0x0c0f0a, 220));
            } else if (site.type == 8) {
                // Industrial / fuel diamond
                ImVec2 dm[] = {{c.x, c.y - r * 1.25f}, {c.x + r * 1.25f, c.y}, {c.x, c.y + r * 1.25f}, {c.x - r * 1.25f, c.y}};
                dl->AddConvexPolyFilled(dm, 4, rgb(0xff9f43, 220));
                dl->AddPolyline(dm, 4, rgb(0x0c0f0a, 220), ImDrawFlags_Closed, 1.0f);
            } else if (site.type == 1) {
                // Major city soft urban footprint + crisp square
                dl->AddCircleFilled(c, r * 2.2f, alpha(p.town, 42), 14);
                dl->AddRectFilled({c.x - r - 1, c.y - r - 1}, {c.x + r + 1, c.y + r + 1}, rgb(0x0c0f0a, 220));
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, alpha(p.town, 250));
            } else if (classic) {
                dl->AddRectFilled({c.x - r - 1, c.y - r - 1}, {c.x + r + 1, c.y + r + 1}, rgb(0x0c0f0a, 220));
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r},
                                  alpha(p.town, site.type == 2 ? 230 : 185));
            } else {
                dl->AddRectFilled({c.x - r, c.y - r}, {c.x + r, c.y + r}, alpha(p.town, 198));
            }
        }
        // Stylized theater borders & region labels (non-historical compressed ODS framing).
        if (s.theaterId == 4) {
            auto dashedSeg = [&](ImVec2 a, ImVec2 b, Color col, float dash, float gap, float th) {
                float dx = b.x - a.x, dy = b.y - a.y;
                float len = std::hypot(dx, dy);
                if (len < 1.f) return;
                float ux = dx / len, uy = dy / len;
                for (float t = 0.f; t < len; t += dash + gap) {
                    float t2 = std::min(t + dash, len);
                    dl->AddLine({a.x + ux * t, a.y + uy * t}, {a.x + ux * t2, a.y + uy * t2}, col, th);
                }
            };
            static const ImVec2 kSaudiIraq[]   = {{62, 0}, {60, 42}, {62, 68}, {68, 92}, {66, 118}};
            static const ImVec2 kSaudiKuwait[] = {{66, 118}, {62, 146}, {74, 174}, {112, 178}, {192, 176}};
            static const ImVec2 kIraqKuwait[]  = {{66, 118}, {94, 116}, {122, 108}, {150, 96}, {192, 92}};
            const Color bCol = alpha(classic ? rgb(0xe8d58a) : (paper ? rgb(0x5a4632) : rgb(0xd9c27a)), 150);
            const Color bOut = alpha(backing(), 120);
            const float th = std::max(1.2f, .14f * e);
            auto drawBorder = [&](const ImVec2* pts, int n) {
                for (int i = 0; i + 1 < n; ++i) {
                    ImVec2 a = project(pts[i]), b = project(pts[i + 1]);
                    dashedSeg(a, b, bOut, .72f * e, .44f * e, th + 1.2f);
                    dashedSeg(a, b, bCol, .72f * e, .44f * e, th);
                }
            };
            drawBorder(kSaudiIraq, 5);
            drawBorder(kSaudiKuwait, 5);
            drawBorder(kIraqKuwait, 5);
            struct RegionLbl { float x, z; const char* name; };
            static const RegionLbl kRegions[] = {
                {26.f,  80.f,  "SAUDI ARABIA"},
                {120.f, 60.f,  "IRAQ"},
                {120.f, 134.f, "KUWAIT"},
            };
            const Color lCol = alpha(classic ? rgb(0xede2b0) : p.ink, paper ? 140 : 120);
            const float lSz = std::max(9.f, 1.05f * e);
            for (const auto& rl : kRegions) {
                ImVec2 c = project({rl.x, rl.z});
                if (!visible(c)) continue;
                text(c, rl.name, lSz, lCol);
            }
        }
        // Subtle interconnected theater corridor grid linking adjacent strategic sectors.
        for (int f = 0; f < 4; ++f) {
            ImVec2 prev{};
            bool hasPrev = false;
            for (int d = 0; d < kSectorsPerFront; ++d) {
                int idx = f * kSectorsPerFront + d;
                if (idx >= kMaxSectors || !s.sectors[idx].valid) continue;
                ImVec2 cur = point(idx);
                if (hasPrev) dl->AddLine(prev, cur, alpha(p.ink, classic ? 52 : 42), std::max(1.f, .075f * e));
                prev = cur; hasPrev = true;
            }
        }
        // Highlight major cities from landmarks.txt with subtle golden star halos.
        for (const auto& lm : sheet.lms) {
            if (lm.tier < 2) continue;
            ImVec2 c = project({lm.gx * .1f, lm.gz * .1f});
            if (!visible(c)) continue;
            float hr = (lm.tier >= 3 ? .52f : .34f) * e;
            Color gc = lm.tier >= 3 ? rgb(0xffd76a, 185) : rgb(0x7cc4ff, 145);
            dl->AddCircleFilled(c, hr, alpha(gc, lm.tier >= 3 ? 42 : 28), 16);
            if (lm.tier >= 3) dl->AddCircle(c, hr * 1.15f, alpha(gc, 120), 16, 1.0f);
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

// Interpolate the line of contact smoothly from each corridor's sector control (0..100%),
// shade NATO (west) blue and OPFOR (east) red, and highlight round-over-round territory
// gains in green and losses in orange so progress across all 4 fronts reads at a glance.
void Map::front() {
    auto buildCurve = [&](const uint8_t ctrl[kMaxSectors], std::array<ImVec2, 4>& outPts) -> bool {
        for (int f = 0; f < 4; ++f) {
            float sum = 0.f;
            int validCnt = 0;
            for (int d = 0; d < kSectorsPerFront; ++d) {
                int idx = f * kSectorsPerFront + d;
                if (idx >= kMaxSectors || !s.sectors[idx].valid) continue;
                sum += float(ctrl[idx]) * 0.01f;
                ++validCnt;
            }
            if (validCnt < kSectorsPerFront) {
                int idx = activeSectorForFront(s.sectors, f);
                if (idx < 0 || !s.sectors[idx].valid) return false;
                outPts[f] = point(idx);
                continue;
            }
            auto secKm = [&](int d) {
                const auto& sc = s.sectors[f * kSectorsPerFront + d];
                return ImVec2{sc.gx * .1f, sc.gz * .1f};
            };
            ImVec2 km{};
            if (sum < 0.5f) {
                ImVec2 s0 = secKm(0);
                float t = std::clamp(sum / 0.5f, 0.f, 1.f);
                km = {std::lerp(0.f, s0.x, t), s0.y};
            } else if (sum > 4.5f) {
                ImVec2 s4 = secKm(4);
                float t = std::clamp((sum - 4.5f) / 0.5f, 0.f, 1.f);
                km = {std::lerp(s4.x, extent, t), s4.y};
            } else {
                float u = std::clamp(sum - 0.5f, 0.f, 4.f);
                int i0 = std::min(int(u), 3);
                float t = u - float(i0);
                ImVec2 a = secKm(i0), b = secKm(i0 + 1);
                km = {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
            }
            outPts[f] = project(km);
        }
        std::sort(outPts.begin(), outPts.end(), [](auto a, auto b) { return a.y < b.y; });
        return true;
    };

    uint8_t curCtrl[kMaxSectors]{};
    for (int i = 0; i < kMaxSectors; ++i) curCtrl[i] = s.sectors[i].control;
    std::array<ImVec2, 4> curPts{};
    if (!buildCurve(curCtrl, curPts)) return;

    std::array<ImVec2, 4> prevPts{};
    const bool hasDelta = lastReport && lastReport->hasPrevControl && buildCurve(lastReport->prevControl, prevPts);

    auto evalX = [](const std::array<ImVec2, 4>& pts, float y) {
        if (y <= pts[0].y) return pts[0].x;
        for (int i = 1; i < 4; ++i)
            if (y <= pts[i].y) {
                auto a = pts[i - 1], b = pts[i];
                float t = (y - a.y) / std::max(1.f, b.y - a.y);
                t = t * t * (3 - 2 * t);
                return std::lerp(a.x, b.x, t);
            }
        return pts[3].x;
    };

    // Translucent team control washes + brighter/lighter round-over-round delta strip.
    const Color blueWash  = alpha(paper ? rgb(0x2870c8) : rgb(0x2674d8), paper ? 38 : classic ? 46 : 42);
    const Color redWash   = alpha(paper ? rgb(0xc43a32) : rgb(0xd4362e), paper ? 36 : classic ? 44 : 40);
    const Color gain = paper ? rgb(0x2f7d1e) : gainColor, loss = paper ? rgb(0xc2540a) : lossColor;
    // The owner's wash with a diagonal hatch over it, so the terrain still shows.
    auto changed = [&](float x0, float x1, float y, float y2, Color wash, Color mark) {
        dl->AddRectFilled({x0, y}, {x1, y2}, wash);
        dl->AddRectFilled({x0, y}, {x1, y2}, alpha(mark, 34));
        const float gap = .62f * e, h = y2 - y;
        for (float x = std::ceil((x0 + y) / gap) * gap - y; x < x1; x += gap)
            dl->AddLine({x, y}, {std::max(x0, x - h), y2}, alpha(mark, 165), std::max(1.f, .07f * e));
    };
    const Color prevLineC = alpha(paper ? rgb(0x3a3228) : rgb(0xf0ead2), 135);

    float step = .22f * e;
    for (int i = 0; pos.y + i * step < end().y; ++i) {
        float y = pos.y + i * step;
        float y2 = std::min(end().y, y + step);
        ImVec2 a{evalX(curPts, y), y}, b{evalX(curPts, y2), y2};
        float mid = std::clamp((a.x + b.x) * .5f, pos.x, end().x);

        if (hasDelta) {
            ImVec2 pa{evalX(prevPts, y), y}, pb{evalX(prevPts, y2), y2};
            float pmid = std::clamp((pa.x + pb.x) * .5f, pos.x, end().x);
            float diff = mid - pmid;
            if (diff > 1.5f) {
                // NATO gained territory: steady blue west of old FEBA, green hatch in [old..new], red east.
                if (pmid > pos.x) dl->AddRectFilled({pos.x, y}, {pmid, y2}, blueWash);
                changed(pmid, mid, y, y2, blueWash, gain);
                if (mid < end().x) dl->AddRectFilled({mid, y}, {end().x, y2}, redWash);
                if (i % 4 < 2) dl->AddLine(pa, pb, prevLineC, std::max(1.f, .09f * e));
            } else if (diff < -1.5f) {
                // OPFOR gained territory: blue west of new FEBA, orange hatch in [new..old], steady red east.
                if (mid > pos.x) dl->AddRectFilled({pos.x, y}, {mid, y2}, blueWash);
                changed(mid, pmid, y, y2, redWash, loss);
                if (pmid < end().x) dl->AddRectFilled({pmid, y}, {end().x, y2}, redWash);
                if (i % 4 < 2) dl->AddLine(pa, pb, prevLineC, std::max(1.f, .09f * e));
            } else {
                if (mid > pos.x) dl->AddRectFilled({pos.x, y}, {mid, y2}, blueWash);
                if (mid < end().x) dl->AddRectFilled({mid, y}, {end().x, y2}, redWash);
            }
        } else {
            if (mid > pos.x) dl->AddRectFilled({pos.x, y}, {mid, y2}, blueWash);
            if (mid < end().x) dl->AddRectFilled({mid, y}, {end().x, y2}, redWash);
        }
        // Crisp live FEBA frontline
        dl->AddLine(a, b, alpha(p.front, 58), e * .50f);
        if (i % 5 < 3) dl->AddLine(a, b, p.front, .14f * e);
    }
}

void Map::symbol(ImVec2 at, const Formation& unit, bool reserve) {
    bool blue = unit.side == int(Side::Blue);
    const float sc = reserve ? .84f : 1.f;
    const int aFill = reserve ? 215 : 255;
    if (classic) {
        // Authentic 1998 rectangular NATO/OPFOR unit counters with echelon pips & designation.
        Color bg = alpha(blue ? rgb(0x2d9cff) : rgb(0xe63630), aFill);
        Color ink = blue ? rgb(0x0a1420) : rgb(0x1f0606);
        Color rim = reserve ? alpha(blue ? rgb(0x9bd2ff) : rgb(0xffb074), 210) : rgb(0x0c100a);
        float r = e * .76f * sc, l = std::max(1.2f, e * .09f * sc);
        auto pt = [&](float x, float y) { return ImVec2(at.x + r * x, at.y + r * y); };
        if (reserve) {
            // Subtle dashed reserve border around rear echelon formations.
            ImVec2 r0{pt(-1, -.66f).x - 2.f, pt(-1, -.66f).y - 2.f};
            ImVec2 r1{pt(1, .66f).x + 2.f, pt(1, .66f).y + 2.f};
            dl->AddRect(r0, r1, rim, 0, 0, 1.3f);
        } else {
            dl->AddRectFilled({pt(-1, -.66f).x - 1.5f, pt(-1, -.66f).y - 1.5f},
                              {pt(1, .66f).x + 1.5f, pt(1, .66f).y + 1.5f}, rim);
        }
        dl->AddRectFilled(pt(-1, -.66f), pt(1, .66f), bg);
        dl->AddRect(pt(-1, -.66f), pt(1, .66f), ink, 0, 0, l);
        auto role = FormationRole(unit.role);
        if (role == FormationRole::Mech || role == FormationRole::Recon) {
            dl->AddLine(pt(-.92f, .59f), pt(.92f, -.59f), ink, l);
            if (role == FormationRole::Mech) dl->AddLine(pt(-.92f, -.59f), pt(.92f, .59f), ink, l);
        }
        if (role != FormationRole::Recon && role != FormationRole::Reserve)
            dl->AddRect(pt(-.62f, -.32f), pt(.62f, .32f), ink, .32f * r, 0, l);
        const char* pips = reserve ? "RES" : (std::strstr(unit.name, "Rgt") ? "III" : "II");
        text({at.x, at.y - r * 1.24f}, pips, .62f * e,
             reserve ? rgb(0xffd478) : (blue ? rgb(0x9bd2ff) : rgb(0xff9a94)));
        std::string tag = shortUnitTag(unit.name);
        if (!tag.empty()) text({at.x, at.y + r * 1.28f}, tag.c_str(), .60f * e, blue ? rgb(0x9bd2ff) : rgb(0xff9e98));
        return;
    }
    Color bg = alpha(blue ? rgb(0x86caff) : rgb(0xff9287), aFill), ink = rgb(0x121c24);
    float r = e * .78f * sc, l = std::max(1.f, e * .084f * sc);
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
    if (reserve) text({at.x, at.y - r * 1.28f}, "RES", .58f * e, paper ? rgb(0x8c3812) : rgb(0xffd478));
}

// Reserves wait behind the northern (corridors 0-1) or southern (corridors 2-3) wing.
ImVec2 Map::reservePin(bool isBlue, int slot) const {
    const int cA = (slot % 2 == 0) ? 0 : 2;
    const int cB = cA + 1;
    const int dIdx = isBlue ? 0 : 4;
    const auto& sA = s.sectors[cA * kSectorsPerFront + dIdx];
    const auto& sB = s.sectors[cB * kSectorsPerFront + dIdx];
    float kmX = (sA.valid && sB.valid) ? ((sA.gx + sB.gx) * 0.05f + (isBlue ? -16.f : 12.f))
                                       : (isBlue ? 24.f : 168.f);
    float kmZ = (sA.valid && sB.valid) ? ((sA.gz + sB.gz) * 0.05f + (slot >= 2 ? 12.f : 0.f))
                                       : (slot % 2 == 0 ? 58.f : 138.f);
    return project({std::clamp(kmX, 14.f, 178.f), std::clamp(kmZ, 18.f, 174.f)});
}

// An arrow for every unit that changed place since the battle, from a ghost of its old counter.
void Map::moves() {
    if (!showMoves || !lastReport || !view.units) return;
    UnitMove list[kMaxFormations];
    const int n = unitMoves(*lastReport, s, list);
    auto slotOf = [&](int unit, bool before) {
        int slot = 0;
        for (int i = 0; i < unit; ++i) {
            const auto& f = s.formations[i];
            slot += f.valid && f.side == s.formations[unit].side && f.totalAlive() > 0 &&
                    (before ? lastReport->prevFront[i] : f.front) == kFrontReserve;
        }
        return slot;
    };
    for (int i = 0; i < n; ++i) {
        const auto& m = list[i];
        const bool blue = s.formations[m.unit].side == uint8_t(Side::Blue);
        const ImVec2 a = m.from == kNoSector ? reservePin(blue, slotOf(m.unit, true)) : frontPin(m.from, blue);
        const ImVec2 b = m.to == kNoSector ? reservePin(blue, slotOf(m.unit, false)) : frontPin(m.to, blue);
        const float length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < 1.2f * e) continue;
        const ImVec2 d{(b.x - a.x) / length, (b.y - a.y) / length};
        // Stop at the edge of the counter, which is wider than it is tall.
        const float stop = std::min(length * .4f, 1.f / std::max(std::abs(d.x) / (1.05f * e), std::abs(d.y) / (1.45f * e)));
        const ImVec2 tip{b.x - d.x * stop, b.y - d.y * stop};
        const float head = std::min(.95f * e, (length - stop) * .55f);
        const ImVec2 neck{tip.x - d.x * head, tip.y - d.y * head};
        const Color side = blue ? (paper ? p.blue : rgb(0x6cc0ff)) : (paper ? p.red : rgb(0xff6a60));
        for (int pass = 0; pass < 2; ++pass) {
            const float grow = pass ? 0.f : .11f * e;
            const Color c = pass ? side : backing();
            // Narrow at the tail, broad at the neck.
            const float w0 = .13f * e + grow, w1 = .26f * e + grow, wh = .62f * e + grow * 1.6f;
            const ImVec2 shaft[] = {{a.x + d.y * w0, a.y - d.x * w0}, {neck.x + d.y * w1, neck.y - d.x * w1},
                                    {neck.x - d.y * w1, neck.y + d.x * w1}, {a.x - d.y * w0, a.y + d.x * w0}};
            dl->AddConvexPolyFilled(shaft, 4, c);
            const ImVec2 top{tip.x + d.x * grow * 1.5f, tip.y + d.y * grow * 1.5f};
            const ImVec2 back{neck.x - d.x * grow, neck.y - d.y * grow};
            dl->AddTriangleFilled(top, {back.x + d.y * wh, back.y - d.x * wh}, {back.x - d.y * wh, back.y + d.x * wh}, c);
        }
        const ImVec2 g0{a.x - .62f * e, a.y - .41f * e}, g1{a.x + .62f * e, a.y + .41f * e};
        dl->AddRectFilled(g0, g1, alpha(backing(), 170));
        dl->AddRect(g0, g1, side, 0, 0, std::max(1.f, .08f * e));
    }
}

int Map::overlay(bool hovered, bool click) {
    const int selected = selectedMission(s);
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int hit = -1, formation = -1, reserveHit = -1, answer = -1;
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
    bool showTarget = selected >= 0 && !onSector && objX > 0 && objZ > 0 && visible(target, .7f * e);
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
            if (sec.owner != 0) fortMark(dl, at, r + .27f * e, sec.fortified, e, side, backing());
        } else {
            const auto& m = s.missions[mission];
            bool on = mission == selected;
            if (sec.owner != 0) fortMark(dl, at, r + (on ? .52f : .30f) * e, sec.fortified, e, p.red, backing());
            if (view.units) {
                for (int f : {int(m.blueFormation), int(m.redFormation)}) {
                    if (f >= kMaxFormations || !s.formations[f].valid) continue;
                    auto& unit = s.formations[f];
                    const ImVec2 pin = frontPin(i, unit.side == 0);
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
    // Draw rear-echelon Reserve / reinforcement formations behind the front lines so players
    // can spot incoming Coalition & OPFOR reserves and hover them for force makeup intel.
    if (view.units) {
        int bRes = 0, rRes = 0;
        for (int f = 0; f < kMaxFormations; ++f) {
            const auto& unit = s.formations[f];
            if (!unit.valid || unit.front != kFrontReserve || unit.totalAlive() <= 0) continue;
            const bool isBlue = (unit.side == uint8_t(Side::Blue));
            const int slot = isBlue ? bRes++ : rRes++;
            const ImVec2 pin = reservePin(isBlue, slot);
            if (!visible(pin, e)) continue;
            used.push_back({pin.x, pin.y, .88f * e, (classic ? 1.15f : .82f) * e});
            symbol(pin, unit, true);
            if (nearPoint(pin)) reserveHit = f;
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
        const int activeMission = numbers[hit];
        int missionIdx = -1;
        for (int i = 0; i < kMaxMissions; ++i) {
            if (s.missions[i].valid && s.missions[i].front == sec.front) {
                missionIdx = i;
                break;
            }
        }
        if (click && missionIdx >= 0) answer = missionIdx;

        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float tipW = std::min(19.5f * e, ImGui::GetIO().DisplaySize.x * .82f);
        const float pad = .42f * e;
        const float subPad = .48f * e;
        const Color cardBg = alpha(backing(), 248);
        const Color subBg = classic ? rgb(0x21281c) : alpha(p.ink, 18);
        const Color border = alpha(p.ink, 95);
        const Color subBorder = alpha(p.ink, 52);
        const Color muted = alpha(p.ink, 165);
        const Color titleCol = classic ? rgb(0xffcb47) : p.ink;
        const Color ownerCol = sec.owner == 0 ? p.blue : sec.owner == 1 ? p.red : p.front;
        const char* ownerText = sec.owner == 0 ? "NATO" : sec.owner == 1 ? "OPFOR" : "CONTESTED";
        const int natoPct = std::clamp(int(sec.control), 0, 100);
        const int opforPct = 100 - natoPct;

        ImGui::PushStyleColor(ImGuiCol_PopupBg, cardBg);
        ImGui::PushStyleColor(ImGuiCol_Border, border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, classic ? 0.f : .18f * e);
        ImGui::BeginTooltip();
        auto* tdl = ImGui::GetWindowDrawList();
        auto drawBox = [&](ImVec2 p0, ImVec2 p1, Color fill, Color line, float rad = 0) {
            tdl->AddRectFilled(p0, p1, fill, rad);
            tdl->AddRect(p0, p1, line, rad, 0, 1.f);
        };
        auto drawPill = [&](ImVec2 rightTop, const char* txt, Color fg, Color bgFill) {
            float fs = .66f * e;
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, txt);
            float pw = ts.x + .62f * e, ph = ts.y + .22f * e;
            ImVec2 p0{rightTop.x - pw, rightTop.y};
            ImVec2 p1{rightTop.x, rightTop.y + ph};
            tdl->AddRectFilled(p0, p1, bgFill, classic ? 0.f : .1f * e);
            tdl->AddRect(p0, p1, alpha(fg, 165), classic ? 0.f : .1f * e, 0, 1.f);
            tdl->AddText(ImGui::GetFont(), fs, {p0.x + .31f * e, p0.y + .11f * e}, fg, txt);
        };
        auto drawTextAt = [&](ImVec2 posT, float fs, Color col, const char* txt) {
            tdl->AddText(ImGui::GetFont(), fs, posT, col, txt);
        };
        auto textW = [&](float fs, const char* txt) {
            return ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, txt).x;
        };
        auto fitTextAt = [&](ImVec2 posT, float maxW, float fs, Color col, const char* txt) {
            float tw = textW(fs, txt);
            float useFs = (tw > maxW && maxW > 8.f) ? fs * std::max(.72f, maxW / tw) : fs;
            tdl->AddText(ImGui::GetFont(), useFs, posT, col, txt);
        };

        // Header sub-card: name + owner pill, kind/grid/damage, dual control bar.
        const ImVec2 base = ImGui::GetCursorScreenPos();
        float curY = base.y;
        const float hCardH = 4.0f * e;
        drawBox({base.x, curY}, {base.x + tipW, curY + hCardH}, subBg, subBorder, classic ? 0.f : .12f * e);
        drawTextAt({base.x + subPad, curY + .36f * e}, 1.02f * e, titleCol, sec.name);
        drawPill({base.x + tipW - subPad, curY + .36f * e}, ownerText, ownerCol,
                 alpha(ownerCol, classic ? 42 : 34));

        char metaL[64], metaR[64];
        const char* kindText =
            (sec.kind == int(SectorKind::City) && sec.value >= 3) ? "Major City" : sectorKindName(sec.kind);
        if (sec.fortified) std::snprintf(metaL, sizeof metaL, "%s  ·  Dug in %d/3", kindText, sec.fortified);
        else std::snprintf(metaL, sizeof metaL, "%s", kindText);
        if (sec.damage > 0)
            std::snprintf(metaR, sizeof metaR, "Grid %04d %04d  ·  Dmg %d%%", sec.gx, sec.gz, sec.damage);
        else
            std::snprintf(metaR, sizeof metaR, "Grid %04d %04d", sec.gx, sec.gz);
        float mfs = .72f * e;
        drawTextAt({base.x + subPad, curY + 1.56f * e}, mfs, muted, metaL);
        drawTextAt({base.x + tipW - subPad - textW(mfs, metaR), curY + 1.56f * e}, mfs, muted, metaR);

        char nLbl[32], rLbl[32];
        std::snprintf(nLbl, sizeof nLbl, "NATO %d%%", natoPct);
        std::snprintf(rLbl, sizeof rLbl, "OPFOR %d%%", opforPct);
        float blfs = .66f * e;
        drawTextAt({base.x + subPad, curY + 2.52f * e}, blfs, p.blue, nLbl);
        drawTextAt({base.x + tipW - subPad - textW(blfs, rLbl), curY + 2.52f * e}, blfs, p.red, rLbl);
        float bx0 = base.x + subPad, bx1 = base.x + tipW - subPad, by0 = curY + 3.28f * e, by1 = curY + 3.62f * e;
        float splitX = bx0 + (bx1 - bx0) * (natoPct / 100.f);
        tdl->AddRectFilled({bx0, by0}, {bx1, by1}, alpha(p.red, 210));
        if (natoPct > 0) tdl->AddRectFilled({bx0, by0}, {splitX, by1}, alpha(p.blue, 235));
        tdl->AddRect({bx0, by0}, {bx1, by1}, subBorder, 0.f, 0, 1.f);
        curY += hCardH + .34f * e;

        // Force VS boxes (deduplicated: omit redundant "Assigned to corridor" when mission card shows both).
        if (missionIdx >= 0) {
            const auto& m = s.missions[missionIdx];
            const float vsGap = 1.65f * e;
            const float boxW = (tipW - vsGap) * .5f;
            const float boxH = 3.25f * e;
            ImVec2 l0{base.x, curY}, l1{base.x + boxW, curY + boxH};
            ImVec2 r0{base.x + boxW + vsGap, curY}, r1{base.x + tipW, curY + boxH};
            drawBox(l0, l1, cardBg, subBorder, classic ? 0.f : .1f * e);
            tdl->AddRectFilled(l0, {l0.x + 2.5f, l1.y}, p.blue);
            drawBox(r0, r1, cardBg, subBorder, classic ? 0.f : .1f * e);
            tdl->AddRectFilled(r0, {r0.x + 2.5f, r1.y}, p.red);
            float vsW = textW(.68f * e, "VS");
            drawTextAt({base.x + boxW + (vsGap - vsW) * .5f, curY + (boxH - .68f * e) * .5f}, .68f * e, muted, "VS");

            if (m.blueFormation < kMaxFormations) {
                const auto& bf = s.formations[m.blueFormation];
                char bsub[64], bmeta[48];
                formatForceEstimate(bf, 100, bsub, sizeof bsub, true);
                std::snprintf(bmeta, sizeof bmeta, "%s  ·  %d/%d", formationThreatBadge(bf), bf.totalAlive(), bf.totalMax());
                fitTextAt({l0.x + subPad, l0.y + .34f * e}, boxW - subPad * 1.6f, .78f * e, p.blue, bf.name);
                fitTextAt({l0.x + subPad, l0.y + 1.32f * e}, boxW - subPad * 1.6f, .68f * e, p.ink, bsub);
                fitTextAt({l0.x + subPad, l0.y + 2.22f * e}, boxW - subPad * 1.6f, .64f * e, muted, bmeta);
            } else {
                drawTextAt({l0.x + subPad, l0.y + .42f * e}, .78f * e, p.blue, "NATO Force");
                drawTextAt({l0.x + subPad, l0.y + 1.48f * e}, .70f * e, muted, "Standby");
            }
            if (m.redFormation < kMaxFormations) {
                const auto& rf = s.formations[m.redFormation];
                char rsub[64], rmeta[48];
                formatForceEstimate(rf, m.intelConfidence, rsub, sizeof rsub, true);
                std::snprintf(rmeta, sizeof rmeta, "%s  ·  %d%% intel", formationThreatBadge(rf), m.intelConfidence);
                fitTextAt({r0.x + subPad, r0.y + .34f * e}, boxW - subPad * 1.6f, .78f * e, p.red, rf.name);
                fitTextAt({r0.x + subPad, r0.y + 1.32f * e}, boxW - subPad * 1.6f, .68f * e, p.ink, rsub);
                fitTextAt({r0.x + subPad, r0.y + 2.22f * e}, boxW - subPad * 1.6f, .64f * e, muted, rmeta);
            } else {
                drawTextAt({r0.x + subPad, r0.y + .42f * e}, .78f * e, p.red, "OPFOR");
                drawTextAt({r0.x + subPad, r0.y + 1.48f * e}, .70f * e, muted, "Unknown");
            }
            curY += boxH + .34f * e;

            // Show lurking OPFOR reserves behind the front line if any exist.
            std::string redResNames;
            for (int rfIdx = 0; rfIdx < kMaxFormations; ++rfIdx) {
                const auto& rf = s.formations[rfIdx];
                if (!rf.valid || rf.side != uint8_t(Side::Red) || rf.front != kFrontReserve || rf.totalAlive() <= 0)
                    continue;
                if (!redResNames.empty()) redResNames += ", ";
                redResNames += rf.name;
            }
            if (!redResNames.empty()) {
                const float resH = 1.45f * e;
                drawBox({base.x, curY}, {base.x + tipW, curY + resH}, subBg, subBorder, classic ? 0.f : .08f * e);
                std::string rLine = "OPFOR reserves behind line: " + redResNames;
                fitTextAt({base.x + subPad, curY + .34f * e}, tipW - subPad * 2.f, .66f * e,
                          classic ? rgb(0xffb470) : p.red, rLine.c_str());
                curY += resH + .30f * e;
            }

            // Active operation action footer
            const float footH = 1.65f * e;
            drawBox({base.x, curY}, {base.x + tipW, curY + footH},
                    classic ? rgb(0x28301f) : alpha(p.front, 28), alpha(titleCol, 110), classic ? 0.f : .1f * e);
            char opTxt[96];
            std::snprintf(opTxt, sizeof opTxt, "Op #%d: %s", missionIdx + 1, m.title);
            const char* hint = activeMission >= 0 ? "Click" : "Click to select";
            float hintW = textW(.70f * e, hint);
            fitTextAt({base.x + subPad, curY + .42f * e}, tipW - subPad * 2.4f - hintW, .78f * e, titleCol, opTxt);
            drawTextAt({base.x + tipW - subPad - hintW, curY + .46f * e}, .70f * e, muted, hint);
            curY += footH;
        } else if (formation >= 0 && s.formations[formation].valid) {
            const float footH = 2.65f * e;
            drawBox({base.x, curY}, {base.x + tipW, curY + footH}, subBg, subBorder, classic ? 0.f : .1f * e);
            const auto& f = s.formations[formation];
            char fEst[80];
            formatForceEstimate(f, s.economy.intelAccuracy, fEst, sizeof fEst, false);
            fitTextAt({base.x + subPad, curY + .36f * e}, tipW - subPad * 2.f, .78f * e,
                      f.side == 0 ? p.blue : p.red, f.name);
            fitTextAt({base.x + subPad, curY + 1.38f * e}, tipW - subPad * 2.f, .70f * e, p.ink, fEst);
            curY += footH;
        } else {
            curY -= .34f * e;
        }
        ImGui::Dummy({tipW, curY - base.y});
        ImGui::EndTooltip();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    } else if (reserveHit >= 0 && !view.measuring) {
        // Dedicated Reserve / Rear Reinforcement intel tooltip.
        const auto& rf = s.formations[reserveHit];
        const bool isBlue = (rf.side == uint8_t(Side::Blue));
        const float tipW = std::min(18.5f * e, ImGui::GetIO().DisplaySize.x * .82f);
        const float pad = .42f * e, subPad = .48f * e;
        const Color cardBg = alpha(backing(), 248);
        const Color subBg = classic ? rgb(0x21281c) : alpha(p.ink, 18);
        const Color border = alpha(p.ink, 95);
        const Color subBorder = alpha(p.ink, 52);
        const Color muted = alpha(p.ink, 165);
        const Color sideCol = isBlue ? p.blue : p.red;
        ImGui::PushStyleColor(ImGuiCol_PopupBg, cardBg);
        ImGui::PushStyleColor(ImGuiCol_Border, border);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, classic ? 0.f : .18f * e);
        ImGui::BeginTooltip();
        auto* tdl = ImGui::GetWindowDrawList();
        const ImVec2 base = ImGui::GetCursorScreenPos();
        const float h = 4.65f * e;
        tdl->AddRectFilled(base, {base.x + tipW, base.y + h}, subBg, classic ? 0.f : .12f * e);
        tdl->AddRect(base, {base.x + tipW, base.y + h}, subBorder, classic ? 0.f : .12f * e, 0, 1.f);
        tdl->AddRectFilled(base, {base.x + 3.f, base.y + h}, sideCol);
        char est[96], meta[64];
        int intel = std::max(30, int(s.economy.intelAccuracy) - 10); // rear reserves have slightly foggier intel
        formatForceEstimate(rf, isBlue ? 100 : intel, est, sizeof est, false);
        std::snprintf(meta, sizeof meta, "%s  ·  %s  ·  %s",
                      isBlue ? "NATO RESERVE" : "OPFOR RESERVE",
                      qualityName(rf.quality),
                      rf.canAttack() ? "Ready to deploy" : "Refitting");
        tdl->AddText(ImGui::GetFont(), .94f * e, {base.x + subPad, base.y + .36f * e}, sideCol, rf.name);
        tdl->AddText(ImGui::GetFont(), .68f * e, {base.x + subPad, base.y + 1.48f * e},
                     classic ? rgb(0xffd478) : p.front, meta);
        float tw = ImGui::GetFont()->CalcTextSizeA(.74f * e, FLT_MAX, 0, est).x;
        float efs = (tw > tipW - subPad * 2.f) ? .74f * e * std::max(.72f, (tipW - subPad * 2.f) / tw) : .74f * e;
        tdl->AddText(ImGui::GetFont(), efs, {base.x + subPad, base.y + 2.46f * e}, p.ink, est);
        tdl->AddText(ImGui::GetFont(), .66f * e, {base.x + subPad, base.y + 3.52f * e}, muted,
                     isBlue ? "Rotates in to relieve battered NATO fronts"
                            : "Poised behind front to reinforce threatened sectors");
        ImGui::Dummy({tipW, h});
        ImGui::EndTooltip();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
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
    // Clickable compact "? Key" toggle chip in the top-right corner of the map (works on Board & Update screens).
    {
        const float kw = 3.85f * e, kh = 1.62f * e;
        const ImVec2 kb0{end().x - kw - .52f * e, pos.y + 1.32f * e};
        const ImVec2 kb1{kb0.x + kw, kb0.y + kh};
        ImVec2 mp = ImGui::GetIO().MousePos;
        bool kHov = hovered && mp.x >= kb0.x && mp.x <= kb1.x && mp.y >= kb0.y && mp.y <= kb1.y;
        if (kHov) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) view.legend = !view.legend;
        }
        Color kBg = view.legend ? alpha(classic ? rgb(0x3a4424) : p.front, 240) : alpha(backing(), kHov ? 250 : 232);
        Color kRim = view.legend || kHov ? (classic ? rgb(0xffcb47) : p.ink) : alpha(classic ? rgb(0xffcb47) : p.ink, 185);
        dl->AddRectFilled(kb0, kb1, kBg, classic ? 0.f : .14f * e);
        dl->AddRect(kb0, kb1, kRim, classic ? 0.f : .14f * e, 0, 1.3f);
        text({(kb0.x + kb1.x) * .5f, (kb0.y + kb1.y) * .5f}, "?  Key", .84f * e,
             classic ? rgb(0xffcb47) : p.ink, false);
    }
    if (view.legend) {
        // Compact NATO/OPFOR symbol & map shading key tucked above the scale bar.
        const float lw = std::min(15.2f * e, size.x - 1.2f * e);
        const float rowH = 1.26f * e;
        const float lh = 7.75f * e;
        const ImVec2 k0{pos.x + .48f * e, y - .92f * e - lh};
        const ImVec2 k1{k0.x + lw, k0.y + lh};
        dl->AddRectFilled(k0, k1, alpha(backing(), 238), classic ? 0.f : .14f * e);
        dl->AddRect(k0, k1, alpha(p.ink, 125), classic ? 0.f : .14f * e, 0, 1.f);
        auto* fnt = ImGui::GetFont();
        const float fs = .70f * e;
        const Color hdrCol = classic ? rgb(0xffcb47) : p.ink;
        dl->AddText(fnt, .72f * e, {k0.x + .45f * e, k0.y + .28f * e}, hdrCol, "MAP SYMBOL KEY");
        auto drawMiniBox = [&](ImVec2 c, Color fill, bool oval, bool cross, bool slash, bool res) {
            float rx = .56f * e, ry = .36f * e;
            ImVec2 a{c.x - rx, c.y - ry}, b{c.x + rx, c.y + ry};
            if (res) dl->AddRect({a.x - 1.5f, a.y - 1.5f}, {b.x + 1.5f, b.y + 1.5f}, rgb(0xffd478, 210), 0, 0, 1.f);
            dl->AddRectFilled(a, b, fill);
            dl->AddRect(a, b, rgb(0x101418), 0, 0, 1.f);
            if (slash || cross) dl->AddLine({a.x + 1, b.y - 1}, {b.x - 1, a.y + 1}, rgb(0x101418), 1.f);
            if (cross) dl->AddLine({a.x + 1, a.y + 1}, {b.x - 1, b.y - 1}, rgb(0x101418), 1.f);
            if (oval) dl->AddRect({c.x - rx * .62f, c.y - ry * .52f}, {c.x + rx * .62f, c.y + ry * .52f},
                                  rgb(0x101418), ry * .5f, 0, 1.f);
        };
        float c1 = k0.x + 1.05f * e, c2 = k0.x + lw * .52f + .6f * e;
        float ry0 = k0.y + 1.56f * e;
        Color bFill = classic ? rgb(0x2d9cff) : rgb(0x86caff);
        Color rFill = classic ? rgb(0xe63630) : rgb(0xff9287);
        drawMiniBox({c1, ry0}, bFill, true, false, false, false);
        dl->AddText(fnt, fs, {c1 + .82f * e, ry0 - fs * .5f}, p.ink, "Armor");
        drawMiniBox({c2, ry0}, rFill, true, true, false, false);
        dl->AddText(fnt, fs, {c2 + .82f * e, ry0 - fs * .5f}, p.ink, "Mech Inf");
        ry0 += rowH;
        drawMiniBox({c1, ry0}, bFill, false, false, true, false);
        dl->AddText(fnt, fs, {c1 + .82f * e, ry0 - fs * .5f}, p.ink, "Recon");
        drawMiniBox({c2, ry0}, alpha(rFill, 200), false, false, false, true);
        dl->AddText(fnt, fs, {c2 + .82f * e, ry0 - fs * .5f}, p.ink, "Reserve");
        ry0 += rowH;
        dl->AddText(fnt, fs, {k0.x + .45f * e, ry0 - fs * .45f}, alpha(p.ink, 215),
                    "II = Bn / Div    III = Regiment    RES = Rear");
        ry0 += rowH;
        fortMark(dl, {c1 + .34f * e, ry0}, .56f * e, 3, e, rFill, backing());
        dl->AddText(fnt, fs, {c1 + .82f * e, ry0 - fs * .5f}, p.ink, "Dug in, one tooth per level");
        ry0 += rowH;
        // Territory & delta swatches
        dl->AddRectFilled({k0.x + .45f * e, ry0 - .26f * e}, {k0.x + 1.15f * e, ry0 + .26f * e}, rgb(0x2674d8, 175));
        dl->AddRectFilled({k0.x + 1.25f * e, ry0 - .26f * e}, {k0.x + 1.95f * e, ry0 + .26f * e}, rgb(0xd4362e, 175));
        dl->AddText(fnt, fs, {k0.x + 2.25f * e, ry0 - fs * .5f}, p.ink, "Control");
        dl->AddRectFilled({c2 - .55f * e, ry0 - .26f * e}, {c2 + .15f * e, ry0 + .26f * e}, alpha(gainColor, 210));
        dl->AddRectFilled({c2 + .25f * e, ry0 - .26f * e}, {c2 + .95f * e, ry0 + .26f * e}, alpha(lossColor, 210));
        dl->AddText(fnt, fs, {c2 + 1.20f * e, ry0 - fs * .5f}, p.ink, "Won, lost");
    }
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

// Ground drawn for one window of the map, in kilometres.
struct TacPicture {
    GLuint texture = 0;
    int style = -1;
    float x = 0, z = 0, w = 0, h = 0;
    std::string path;
    bool shows(int theme, const char* dir, float ax, float az, float aw, float ah) const {
        return texture && style == theme && path == dir && std::fabs(x - ax) < .01f && std::fabs(z - az) < .01f &&
               std::fabs(w - aw) < .01f && std::fabs(h - ah) < .01f;
    }
    void clear() {
        if (texture) glDeleteTextures(1, &texture);
        texture = 0;
    }
};
struct TacSheet {
    // The whole battle area, and the part on screen once the player zooms in.
    TacPicture whole, detail;
    float pending[4]{};   // the window wanted for `detail`, drawn when the view comes to rest
    double pendingSince = 0;
    std::string path;
    std::vector<uint32_t> height;
    std::vector<uint16_t> terrain;
    std::vector<uint16_t> treerun;
    float hMin = 0.f, hMax = 1.f;
    bool loadedData = false;
    void loadData(const Input& in) {
        if (loadedData && path == in.worldDir) return;
        height.assign(65536, 0);
        terrain.assign(65536, 0);
        treerun.assign(65536, 0);
        loadedData = readGrid(file(in, "height.dat"), height) && readGrid(file(in, "terrain.dat"), terrain);
        readGrid(file(in, "treerun.dat"), treerun);
        if (loadedData) {
            hMin = float(height[0]); hMax = float(height[0]);
            for (uint32_t hv : height) { hMin = std::min(hMin, float(hv)); hMax = std::max(hMax, float(hv)); }
            if (hMax - hMin < 1.f) hMax = hMin + 1.f;
        }
        path = in.worldDir;
    }
    float sampleHeightKm(float kmX, float kmZ) const {
        if (!loadedData) return 0.f;
        float tx = std::clamp(kmX / 0.75f, 0.f, 254.99f);
        float tz = std::clamp(kmZ / 0.75f, 0.f, 254.99f);
        int ix = int(tx), iz = int(tz);
        float u = tx - ix, v = tz - iz;
        int i = iz * 256 + ix;
        float a = float(height[i]), b = float(height[i + 1]);
        float c = float(height[i + 256]), d = float(height[i + 257]);
        return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
    }
    void bake(TacPicture& out, const Input& in, int theme, float km0X, float km0Z, float spanXKm, float spanZKm) {
        loadData(in);
        if (!loadedData) return;
        if (out.shows(theme, in.worldDir, km0X, km0Z, spanXKm, spanZKm)) return;
        out.clear();
        out.style = theme; out.path = in.worldDir;
        out.x = km0X; out.z = km0Z; out.w = spanXKm; out.h = spanZKm;
        GLuint& texture = out.texture;
        // Reuse the theater sheet's parsed roads/sites for the same world.
        if (sheet.path != in.worldDir) sheet.load(in, theme);

        constexpr int N = 720;
        const int W = std::clamp(int(std::lround(N * (spanXKm / spanZKm))), 540, 1080);
        const int H = N;
        std::vector<Color> px(W * H);
        const Ink& p = (theme >= FieldMap && theme < StyleCount) ? inks[theme - FieldMap] : inks[0];
        bool dark = (theme == NightMap || theme == Terminal || theme == 0 || theme == 2);
        bool classic = (theme == Classic1998);
        float hSpan = std::max(1.f, hMax - hMin);
        float contourStep = std::max(12.f, hSpan / 22.f); // crisp topo intervals
        auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
        auto blendC = [&](Color c0, Color c1, float t) {
            t = std::clamp(t, 0.f, 1.f);
            auto ch = [&](int bits) { return int(lerp(float((c0 >> bits) & 255), float((c1 >> bits) & 255), t)); };
            return IM_COL32(ch(0), ch(8), ch(16), 255);
        };
        auto tileFrac = [&](int tx, int tz, int matchA, int matchB) -> float {
            int idx = std::clamp(tz, 0, 255) * 256 + std::clamp(tx, 0, 255);
            int tLo = terrain[idx] & 15, tHi = (terrain[idx] >> 8) & 15;
            return 0.5f * ((tLo == matchA || tLo == matchB) + (tHi == matchA || tHi == matchB));
        };
        auto bilerpTerrain = [&](float kmX, float kmZ, int matchA, int matchB) -> float {
            float fx = std::clamp(kmX / 0.75f - 0.5f, 0.f, 254.99f);
            float fz = std::clamp(kmZ / 0.75f - 0.5f, 0.f, 254.99f);
            int ix = int(fx), iz = int(fz);
            float u = fx - ix, v = fz - iz;
            return lerp(lerp(tileFrac(ix, iz, matchA, matchB), tileFrac(ix + 1, iz, matchA, matchB), u),
                        lerp(tileFrac(ix, iz + 1, matchA, matchB), tileFrac(ix + 1, iz + 1, matchA, matchB), u), v);
        };
        static constexpr Color kPaperLand   = rgb(0xece7d4);
        static constexpr Color kPaperForest = rgb(0xa8c298);
        static constexpr Color kPaperWater  = rgb(0x78b5d1);
        static constexpr Color kPaperCont   = rgb(0x7d6b4f);
        static constexpr Color kClsLand     = rgb(0x5b643f);
        static constexpr Color kClsForest   = rgb(0x283e21);
        static constexpr Color kClsWater    = rgb(0x2878d8);
        static constexpr Color kClsCont     = rgb(0xcab668);
        Color baseLand   = classic ? kClsLand   : dark ? p.land   : kPaperLand;
        Color baseForest = classic ? kClsForest : dark ? p.forest : kPaperForest;
        Color baseWater  = classic ? kClsWater  : dark ? p.water  : kPaperWater;
        Color contColor  = classic ? kClsCont   : dark ? p.ink    : kPaperCont;

        unsigned seed = 911;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                float kmX = km0X + (x + 0.5f) / W * spanXKm;
                float kmZ = km0Z + (y + 0.5f) / H * spanZKm;
                if (kmX < 0.f || kmZ < 0.f || kmX >= 192.f || kmZ >= 192.f) {
                    px[y * W + x] = rgb(0x141914);
                    continue;
                }
                // True bilinear forest & water blending for organic topo contours.
                float woodF = bilerpTerrain(kmX, kmZ, 6, 14);
                float watF  = bilerpTerrain(kmX, kmZ, 7, 7);

                float h  = sampleHeightKm(kmX, kmZ);
                float hx = sampleHeightKm(kmX + 0.08f, kmZ) - sampleHeightKm(kmX - 0.08f, kmZ);
                float hz = sampleHeightKm(kmX, kmZ + 0.08f) - sampleHeightKm(kmX, kmZ - 0.08f);
                float hill = std::clamp(-(hx + hz) * 0.11f, -26.f, 26.f);
                float elev = std::clamp((h - hMin) / hSpan, 0.f, 1.f);
                seed = seed * 1664525u + 1013904223u;
                float grain = (float(seed >> 24) - 128.f) / 128.f * 4.f;

                if (watF > 0.35f) {
                    bool shore = watF < 0.65f;
                    float wOff = shore ? -34.f : grain * 0.6f;
                    auto wc = [&](int bits) { return std::clamp(int(float((baseWater >> bits) & 255) + wOff), 0, 255); };
                    px[y * W + x] = IM_COL32(wc(0), wc(8), wc(16), 255);
                    continue;
                }
                Color col = baseLand;
                if (classic) {
                    col = blendC(col, rgb(0x7c6f46), elev * 0.42f);
                } else if (!dark) {
                    col = blendC(col, rgb(0xd9ceb0), elev * 0.38f);
                }
                if (woodF > 0.12f) {
                    bool dither = ((x + y * 3) & 3) == 0;
                    float wf = std::clamp((woodF - 0.12f) * 1.45f, 0.f, 1.f) * (dither ? 0.78f : 1.f);
                    col = blendC(col, baseForest, wf);
                }
                auto applyTone = [&](Color c, float off) {
                    auto ch = [&](int bits) { return std::clamp(int(float((c >> bits) & 255) + off), 0, 255); };
                    return IM_COL32(ch(0), ch(8), ch(16), 255);
                };
                col = applyTone(col, hill + grain);

                // Crisp topographic contour lines (intermediate + bold 5th index contour).
                float cPos = h / contourStep;
                float cFrac = cPos - std::floor(cPos);
                // Distance to the nearest contour in pixels, so lines stay thin on flat ground and when zoomed in.
                const float perPixel = std::sqrt(hx * hx + hz * hz) / 0.16f * spanZKm / H;
                const float away = std::min(cFrac, 1.f - cFrac) * contourStep / std::max(perPixel, 1e-3f);
                const bool indexLine = int(std::round(cPos)) % 5 == 0;
                const float ink = std::clamp((indexLine ? 1.6f : 1.2f) - away, 0.f, 1.f);
                if (ink > 0) col = blendC(col, contColor, ink * (indexLine ? 0.52f : 0.26f));
                px[y * W + x] = col;
            }
        }
        GLint old = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &old);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glBindTexture(GL_TEXTURE_2D, old);
    }
} tacSheet;

void shutdown() {
    if (sheet.texture) glDeleteTextures(1, &sheet.texture);
    sheet = {};
    tacSheet.whole.clear();
    tacSheet.detail.clear();
    tacSheet = {};
}

static void drawDashed(ImDrawList* dl, ImVec2 a, ImVec2 b, Color col, float dash, float gap, float th) {
    float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.f) return;
    dx /= len; dy /= len;
    for (float t = 0.f; t < len; t += dash + gap) {
        float e = std::min(len, t + dash);
        dl->AddLine({a.x + dx * t, a.y + dy * t}, {a.x + dx * e, a.y + dy * e}, col, th);
    }
}

void fortMark(ImDrawList* dl, ImVec2 at, float r, int level, float em, ImU32 color, ImU32 backing) {
    if (level <= 0) return;
    constexpr float west = 3.14159265f, half = .95f;
    for (int pass = 0; pass < 2; ++pass) {
        const ImU32 col = pass ? color : backing;
        const float w = (pass ? .11f : .24f) * em;
        dl->PathArcTo(at, r, west - half, west + half, 18);
        dl->PathStroke(col, 0, w);
        for (int i = 0; i < level; ++i) {
            const float a = west + (i - (level - 1) * .5f) * .62f;
            dl->AddLine({at.x + std::cos(a) * r, at.y + std::sin(a) * r},
                        {at.x + std::cos(a) * (r + .27f * em), at.y + std::sin(a) * (r + .27f * em)}, col, w);
        }
    }
}

// Prepared positions on the approach. Good intelligence gives the exact trace and the
// arcs its bunkers cover. Weak intelligence only gives an area to search.
template <class Project>
static void drawStrongpoints(ImDrawList* dl, const BattleLayoutPreview& L, Project toPx, float pxPerKm, Color enemy,
                             Color own, bool dark, float font, ImVec2 lo, ImVec2 hi, std::vector<ImVec4> taken) {
    const Color red = L.line.friendly ? own : enemy;
    const Color backing = dark ? rgb(0x141414, 200) : rgb(0xfff8e6, 215);
    const bool scouted = L.intel() >= strongpoint::Plan::knownIntel, known = scouted || L.line.friendly;
    // Put a label beside its symbol, on whichever side is clear of the objective and other labels.
    auto place = [&](ImVec2 mid, float reach, const char* label, Color color, Color pale) {
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, 0.f, label);
        const ImVec2 obj = toPx(L.objGridX * .1f, L.objGridZ * .1f);
        const ImVec2 start = toPx(L.blueGridX * .1f, L.blueGridZ * .1f);
        const float objR = L.line.friendly ? 0 : pxPerKm;
        const float away = reach + ts.y * 1.6f, diag = reach * .7f;
        const ImVec2 spots[] = {{mid.x - reach - ts.x, mid.y - ts.y * .5f}, {mid.x + reach, mid.y - ts.y * .5f},
                                {mid.x - ts.x * .5f, mid.y + reach}, {mid.x - ts.x * .5f, mid.y - reach - ts.y},
                                {mid.x + diag, mid.y + diag}, {mid.x + diag, mid.y - diag - ts.y},
                                {mid.x - diag - ts.x, mid.y + diag}, {mid.x - diag - ts.x, mid.y - diag - ts.y},
                                {mid.x - ts.x * .5f, mid.y + away}, {mid.x - ts.x * .5f, mid.y - away - ts.y}};
        float x = 0, y = 0, best = -1e9f;
        // Off screen when zoomed in.
        if (mid.x < lo.x || mid.x > hi.x || mid.y < lo.y || mid.y > hi.y) return;
        for (const auto& spot : spots) {
            const float px = std::clamp(spot.x, lo.x + 8.f, hi.x - ts.x - 10.f);
            const float py = std::clamp(spot.y, lo.y + 8.f, hi.y - ts.y - 12.f);
            const float nx = std::clamp(obj.x, px, px + ts.x) - obj.x, ny = std::clamp(obj.y, py, py + ts.y) - obj.y;
            float score = std::max(-60.f, std::min(0.f, std::hypot(nx, ny) - objR)) - std::hypot(px - spot.x, py - spot.y) - 3.f * float(&spot - spots);
            auto overlaps = [&](const ImVec4& r) { return px < r.z + 8 && r.x < px + ts.x + 8 && py < r.w + 6 && r.y < py + ts.y + 6; };
            for (const auto& r : taken) if (overlaps(r)) score -= 200;
            // The start marker and its label sit just above the start.
            if (overlaps({start.x - 58, start.y - 32, start.x + 58, start.y + 10})) score -= 200;
            if (score > best) { best = score; x = px; y = py; }
        }
        taken.push_back({x, y, x + ts.x, y + ts.y});
        dl->AddRectFilled({x - 4, y - 2}, {x + ts.x + 4, y + ts.y + 2}, rgb(0x141414, 210), 2.f);
        dl->AddText(ImGui::GetFont(), font, {x, y}, dark ? color : pale, label);
    };
    const Color paleRed = rgb(0xff8f86), paleBlue = rgb(0x9fd0ff);
    // An airfield in enemy hands on a hold. Known from the start, whatever the intel on its garrison.
    if (L.heldGridX) {
        const ImVec2 at = toPx(L.heldGridX * .1f, L.heldGridZ * .1f);
        const float r = pxPerKm * .5f;
        dl->AddCircleFilled(at, r, alpha(enemy, 30), 36);
        dl->AddCircle(at, r, backing, 36, 4.5f);
        dl->AddCircle(at, r, enemy, 36, 2.2f);
        char label[72];
        std::snprintf(label, sizeof label, "%s - HOSTILE", L.heldName);
        for (char* c = label; *c; ++c) *c = char(std::toupper(static_cast<unsigned char>(*c)));
        place(at, r + 8, label, enemy, paleRed);
    }
    for (int i = 0; i < L.line.count; ++i) {
        const auto& post = L.line.posts[i];
        auto at = [&](float u, float v) {
            auto w = post.point(u, v);
            return toPx(w.first * .001f, w.second * .001f);
        };
        ImVec2 mid = at(0, 0);
        char label[48];
        if (!known) {
            // The estimate is off by up to 300 m, the same way each time this order is viewed.
            mid = at(float((int(post.x) * 7) % 500 - 250), float((int(post.z) * 5) % 300 - 150));
            const float r = pxPerKm * .42f;
            for (int k = 0; k < 14; ++k) {
                const float a = k * 6.2831853f / 14;
                dl->PathArcTo(mid, r, a, a + .27f, 4);
                dl->PathStroke(red, 0, 2.f);
            }
            dl->AddText(ImGui::GetFont(), font * 1.5f, {mid.x - font * .4f, mid.y - font * .8f}, red, "?");
            std::snprintf(label, sizeof label, "SUSPECTED POSITION");
        } else {
            // Bunkers traverse 40 degrees each way. AT-4 reaches 2 km, the PKM 500 m.
            auto fan = [&](float u, float metres, int opacity) {
                constexpr int steps = 14;
                const ImVec2 o = at(u, 0);
                dl->PathLineTo(o);
                for (int k = 0; k <= steps; ++k) {
                    const float a = (-40.f + 80.f * k / steps) * .01745329f;
                    dl->PathLineTo(at(u + std::sin(a) * metres, std::cos(a) * metres));
                }
                dl->PathFillConvex(alpha(red, opacity));
                for (int side : {-1, 1}) {
                    const float a = side * 40 * .01745329f;
                    drawDashed(dl, o, at(u + std::sin(a) * metres, std::cos(a) * metres), alpha(red, 150), 5, 5, 1.2f);
                }
            };
            if (post.at) fan(-strongpoint::bunkerOffset, 2000, dark ? 26 : 20);
            fan(strongpoint::bunkerOffset, 500, dark ? 48 : 38);
            // Toothed trace, drawn wider than the real 46 m so it reads at this scale.
            constexpr float half = 190, tooth = 75;
            for (int pass = 0; pass < 2; ++pass) {
                const Color c = pass ? red : backing;
                const float w = pass ? 2.4f : 5.f;
                dl->AddLine(at(-half, 0), at(half, 0), c, w);
                for (int k = -2; k <= 2; ++k) dl->AddLine(at(k * half * .5f, 0), at(k * half * .5f, tooth), c, w);
            }
            std::snprintf(label, sizeof label, post.at ? "AT + MG BUNKERS" : "MG BUNKER");
        }
        // LINE TO HOLD already names our own positions.
        if (!L.line.friendly) place(mid, (known ? pxPerKm * .24f : pxPerKm * .45f) + 8, label, red, paleRed);
    }
    // Both kinds of cover below are drawn larger than life, like the strongpoints.
    for (int i = 0; i < L.line.trenchCount; ++i) {
        const auto& t = L.line.trenches[i];
        if (!t.friendly && !scouted) continue;
        const Color c = t.friendly ? own : enemy;
        auto at = [&](float u, float v) { return toPx((t.x + t.fz * u + t.fx * v) * .001f, (t.z - t.fx * u + t.fz * v) * .001f); };
        for (int pass = 0; pass < 2; ++pass) {
            const Color col = pass ? c : backing;
            dl->AddLine(at(-130, 0), at(130, 0), col, pass ? 2.f : 4.5f);
            for (int k = -1; k <= 1; ++k) dl->AddLine(at(k * 100.f, 0), at(k * 100.f, 60), col, pass ? 2.f : 4.5f);
        }
        place(at(0, 0), pxPerKm * .16f + 6, t.friendly ? "OUR TRENCH" : "TRENCH", c, t.friendly ? paleBlue : paleRed);
    }
    for (int i = 0; scouted && i < L.line.dugCount; ++i) {
        const auto& d = L.line.dug[i];
        if (!d.bays) continue;
        // One open-backed revetment per vehicle, hatched when it has a net.
        for (int k = 0; k < d.bays; ++k) {
            const float mid = (k - (d.bays - 1) * .5f) * 170;
            auto at = [&](float u, float v) {
                u += mid;
                return toPx((d.x + d.fz * u + d.fx * v) * .001f, (d.z - d.fx * u + d.fz * v) * .001f);
            };
            const ImVec2 bay[] = {at(-55, -70), at(-55, 60), at(55, 60), at(55, -70)};
            dl->AddPolyline(bay, 4, backing, 0, 4.5f);
            dl->AddPolyline(bay, 4, enemy, 0, 2.f);
            if (k < d.nets) for (int h = -1; h <= 1; ++h) dl->AddLine(at(-55, h * 40.f - 15), at(55, h * 40.f + 15), alpha(enemy, 190), 1.2f);
        }
        char label[48];
        std::snprintf(label, sizeof label, "%d %s%s", d.bays, d.tanks ? "TANKS" : "IFV", d.nets ? " NETTED" : " DUG IN");
        place(toPx(d.x * .001f, d.z * .001f), pxPerKm * (.09f * d.bays + .06f) + 6, label, enemy, paleRed);
    }
}

void drawTactical(const Input& in, const BattleLayoutPreview& L, int theme, View& view,
                  ImVec2 pos, ImVec2 size, float em) {
    constexpr float kWholeZKm = 11.8f; // 10 km exact battle box + margin top/bottom
    float aspect = std::max(0.8f, size.x / std::max(1.f, size.y));
    const float wholeXKm = std::clamp(kWholeZKm * aspect, kWholeZKm, 18.0f);
    const ImVec2 middle{L.bfGridX * .1f, L.bfGridZ * .1f};
    static int shown[4]{};
    const int battle[4] = {L.bfGridX, L.bfGridZ, L.objGridX, L.objGridZ};
    if (!std::equal(shown, shown + 4, battle)) {
        std::copy_n(battle, 4, shown);
        view.fit();
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton("##tacticalSheet", size);
    if (ImGui::GetScrollMaxY() <= 1 || ImGui::GetIO().KeyCtrl) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    if (view.zoom <= 1) view.center = middle;
    {
        const auto& io = ImGui::GetIO();
        const float kmX = wholeXKm / size.x, kmZ = kWholeZKm / size.y; // per pixel, fitted
        if (ImGui::IsItemHovered() && io.MouseWheel && (ImGui::GetScrollMaxY() <= 1 || io.KeyCtrl))
            view.magnify(std::pow(1.25f, io.MouseWheel),
                         {(io.MousePos.x - pos.x - size.x / 2) * kmX / view.zoom, (io.MousePos.y - pos.y - size.y / 2) * kmZ / view.zoom});
        if (view.zoom > 1 && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            view.center.x -= io.MouseDelta.x * kmX / view.zoom;
            view.center.y -= io.MouseDelta.y * kmZ / view.zoom;
        }
        // Stay inside the fitted map.
        const float roomX = wholeXKm * .5f * (1 - 1 / view.zoom), roomZ = kWholeZKm * .5f * (1 - 1 / view.zoom);
        view.center.x = std::clamp(view.center.x, middle.x - roomX, middle.x + roomX);
        view.center.y = std::clamp(view.center.y, middle.y - roomZ, middle.y + roomZ);
    }
    const float spanXKm = wholeXKm / view.zoom, kSpanZKm = kWholeZKm / view.zoom;
    ImVec2 mapPos = pos;
    ImVec2 mapEnd{pos.x + size.x, pos.y + size.y};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool classic = (theme == Classic1998);
    bool dark = (theme == NightMap || theme == Terminal || theme == 0 || theme == 2);
    const Ink& p = (theme >= FieldMap && theme < StyleCount) ? inks[theme - FieldMap] : inks[0];
    Color ink     = classic ? rgb(0xffe45e) : dark ? rgb(0xe8efe9) : rgb(0x1f2620);
    Color gridCol = alpha(ink, dark || classic ? 42 : 52);
    Color blue    = classic ? rgb(0x4ea6ff) : p.blue;
    Color red     = classic ? rgb(0xf2554e) : p.red;
    Color gold    = classic ? rgb(0xffd24c) : rgb(0xe5a020);
    Color roadC   = classic ? rgb(0x9fb8c9) : dark ? rgb(0xcab486) : rgb(0xbe6641);
    Color roadOut = rgb(0x181b16, 170);

    const float km0X = view.center.x - spanXKm * 0.5f;
    const float km0Z = view.center.y - kSpanZKm * 0.5f;
    tacSheet.bake(tacSheet.whole, in, theme, middle.x - wholeXKm * .5f, middle.y - kWholeZKm * .5f, wholeXKm, kWholeZKm);
    if (view.zoom > 1.05f) {
        const float want[4] = {km0X, km0Z, spanXKm, kSpanZKm};
        if (!std::equal(want, want + 4, tacSheet.pending)) {
            std::copy_n(want, 4, tacSheet.pending);
            tacSheet.pendingSince = ImGui::GetTime();
        } else if (ImGui::GetTime() - tacSheet.pendingSince > .12)
            tacSheet.bake(tacSheet.detail, in, theme, km0X, km0Z, spanXKm, kSpanZKm);
    } else tacSheet.detail.clear();
    auto toPx = [&](float kmX, float kmZ) -> ImVec2 {
        return {mapPos.x + (kmX - km0X) / spanXKm * size.x,
                mapPos.y + (kmZ - km0Z) / kSpanZKm * size.y};
    };
    float pxPerKm = size.y / kSpanZKm;

    dl->PushClipRect(mapPos, mapEnd, true);
    if (tacSheet.whole.texture) {
        for (const auto* pic : {&tacSheet.whole, &tacSheet.detail})
            if (pic->texture && pic->style == theme && pic->path == in.worldDir)
                dl->AddImage((ImTextureID)(uintptr_t)pic->texture, toPx(pic->x, pic->z), toPx(pic->x + pic->w, pic->z + pic->h));
    } else {
        dl->AddRectFilled(mapPos, mapEnd, dark || classic ? rgb(0x1a2219) : rgb(0xece7d4));
    }

    // Hedgerows / treelines from treerun.dat (tactical hull-down lines).
    if (tacSheet.loadedData) {
        Color hedge = classic ? rgb(0x1c2f16, 210) : dark ? rgb(0x163822, 200) : rgb(0x3f6b3a, 185);
        int tx0 = std::clamp(int(km0X / 0.75f), 0, 255), tx1 = std::clamp(int((km0X + spanXKm) / 0.75f) + 1, 0, 255);
        int tz0 = std::clamp(int(km0Z / 0.75f), 0, 255), tz1 = std::clamp(int((km0Z + kSpanZKm) / 0.75f) + 1, 0, 255);
        for (int tz = tz0; tz <= tz1; ++tz) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                uint16_t tr = tacSheet.treerun[tz * 256 + tx];
                if (!tr) continue;
                ImVec2 a = toPx(tx * 0.75f, tz * 0.75f);
                ImVec2 b = toPx((tx + 1) * 0.75f, tz * 0.75f);
                ImVec2 c = toPx(tx * 0.75f, (tz + 1) * 0.75f);
                if (tr & 1) dl->AddLine(a, b, hedge, 2.0f);
                if (tr & 2) dl->AddLine(a, c, hedge, 2.0f);
                if (tr & 4) dl->AddLine(a, toPx((tx + 1) * 0.75f, (tz + 1) * 0.75f), hedge, 1.8f);
            }
        }
    }

    // Cased vector roads & exact towns from objects.txt.
    for (const auto& r : sheet.roads) {
        float x0 = std::min(r.a.x, r.b.x), x1 = std::max(r.a.x, r.b.x);
        float z0 = std::min(r.a.y, r.b.y), z1 = std::max(r.a.y, r.b.y);
        if (x1 < km0X - 1 || x0 > km0X + spanXKm + 1 || z1 < km0Z - 1 || z0 > km0Z + kSpanZKm + 1) continue;
        ImVec2 pa = toPx(r.a.x, r.a.y), pb = toPx(r.b.x, r.b.y);
        float w = (r.type <= 1) ? 3.2f : 2.0f;
        dl->AddLine(pa, pb, roadOut, w + 1.8f);
        dl->AddLine(pa, pb, r.type <= 1 ? roadC : alpha(roadC, 210), w);
    }
    for (const auto& s : sheet.sites) {
        if (s.at.x < km0X - 0.5f || s.at.x > km0X + spanXKm + 0.5f ||
            s.at.y < km0Z - 0.5f || s.at.y > km0Z + kSpanZKm + 0.5f) continue;
        ImVec2 c = toPx(s.at.x, s.at.y);
        float bw = (s.type == 4) ? 10.f : (s.type == 1) ? 9.f : 6.f;
        if (s.type == 4) {
            dl->AddRectFilled({c.x - bw, c.y - 3}, {c.x + bw, c.y + 3}, rgb(0x3a3e44));
            dl->AddLine({c.x - bw + 2, c.y}, {c.x + bw - 2, c.y}, rgb(0xf0f0e0), 1.0f);
        } else if (s.type == 6) {
            dl->AddCircleFilled(c, 6.f, rgb(0xff5d55, 225), 14);
            dl->AddCircle(c, 10.5f, rgb(0xff5d55, 165), 14, 1.3f);
            dl->AddCircle(c, 6.f, rgb(0x141814, 220), 14, 1.0f);
        } else if (s.type == 7) {
            dl->AddRectFilled({c.x - 5.5f, c.y - 5.5f}, {c.x + 5.5f, c.y + 5.5f}, rgb(0xc47aff, 225));
            dl->AddRect({c.x - 5.5f, c.y - 5.5f}, {c.x + 5.5f, c.y + 5.5f}, rgb(0x141814, 220), 0.f, 0, 1.2f);
        } else if (s.type == 8) {
            ImVec2 dm[] = {{c.x, c.y - 7}, {c.x + 7, c.y}, {c.x, c.y + 7}, {c.x - 7, c.y}};
            dl->AddConvexPolyFilled(dm, 4, rgb(0xff9f43, 225));
            dl->AddPolyline(dm, 4, rgb(0x141814, 220), ImDrawFlags_Closed, 1.2f);
        } else if (s.type == 1) {
            dl->AddCircleFilled(c, 16.f, alpha(gold, 34), 20);
            dl->AddRectFilled({c.x - bw * 0.5f, c.y - bw * 0.5f}, {c.x + bw * 0.5f, c.y + bw * 0.5f},
                              classic ? rgb(0xf2e9c7) : dark ? rgb(0xd4ccac) : rgb(0x4f4438));
            dl->AddRect({c.x - bw * 0.5f, c.y - bw * 0.5f}, {c.x + bw * 0.5f, c.y + bw * 0.5f},
                        rgb(0x141814, 220));
        } else {
            dl->AddRectFilled({c.x - bw * 0.5f, c.y - bw * 0.5f}, {c.x + bw * 0.5f, c.y + bw * 0.5f},
                              classic ? rgb(0xf2e9c7) : dark ? rgb(0xd4ccac) : rgb(0x4f4438));
            dl->AddRect({c.x - bw * 0.5f, c.y - bw * 0.5f}, {c.x + bw * 0.5f, c.y + bw * 0.5f},
                        rgb(0x141814, 220));
        }
    }
    // Draw named landmarks inside the tactical window & highlight the primary high-stakes landmark!
    for (const auto& lm : sheet.lms) {
        float lx = lm.gx * 0.1f, lz = lm.gz * 0.1f;
        if (lx < km0X - 0.5f || lx > km0X + spanXKm + 0.5f || lz < km0Z - 0.5f || lz > km0Z + kSpanZKm + 0.5f)
            continue;
        ImVec2 lc = toPx(lx, lz);
        Color lcol = lm.tier >= 3 ? rgb(0xffd76a) : lm.tier == 2 ? rgb(0x7cc4ff) : rgb(0xe0e6dc);
        if (lm.tier >= 3) dl->AddCircleFilled(lc, pxPerKm * 0.65f, alpha(lcol, 24), 24);
        dl->AddCircleFilled(lc, lm.tier >= 3 ? 5.5f : 4.f, lcol, 12);
        dl->AddCircle(lc, lm.tier >= 3 ? 5.5f : 4.f, rgb(0x141814), 12, 1.4f);
    }

    // 1 km MGRS tactical grid with clean non-overlapping 4-digit edge labels.
    int gStartX = int(std::ceil(km0X));
    int gStartZ = int(std::ceil(km0Z));
    float lblSz = std::max(10.f, em * 0.72f);
    for (int kx = gStartX; kx <= int(km0X + spanXKm); ++kx) {
        ImVec2 a = toPx(float(kx), km0Z), b = toPx(float(kx), km0Z + kSpanZKm);
        dl->AddLine(a, b, gridCol, (kx % 5 == 0) ? 1.3f : 0.8f);
        if (a.x > mapPos.x + 36 && a.x < mapEnd.x - 68) {
            char gbuf[12]; std::snprintf(gbuf, sizeof gbuf, "%04d", kx * 10);
            dl->AddText(ImGui::GetFont(), lblSz, {a.x + 3, mapPos.y + 3}, alpha(ink, 205), gbuf);
        }
    }
    for (int kz = gStartZ; kz <= int(km0Z + kSpanZKm); ++kz) {
        ImVec2 a = toPx(km0X, float(kz)), b = toPx(km0X + spanXKm, float(kz));
        dl->AddLine(a, b, gridCol, (kz % 5 == 0) ? 1.3f : 0.8f);
        if (a.y > mapPos.y + 20 && a.y < mapEnd.y - 42) {
            char gbuf[12]; std::snprintf(gbuf, sizeof gbuf, "%04d", kz * 10);
            dl->AddText(ImGui::GetFont(), lblSz, {mapPos.x + 4, a.y + 2}, alpha(ink, 205), gbuf);
        }
    }

    // Exact 10 km x 10 km battle-box operational boundary (matches F3 map 1:1).
    ImVec2 bx0 = toPx((L.bfGridX - 50) * 0.1f, (L.bfGridZ - 50) * 0.1f);
    ImVec2 bx1 = toPx((L.bfGridX + 50) * 0.1f, (L.bfGridZ + 50) * 0.1f);
    drawDashed(dl, {bx0.x, bx0.y}, {bx1.x, bx0.y}, alpha(gold, 210), 8, 5, 1.8f);
    drawDashed(dl, {bx1.x, bx0.y}, {bx1.x, bx1.y}, alpha(gold, 210), 8, 5, 1.8f);
    drawDashed(dl, {bx1.x, bx1.y}, {bx0.x, bx1.y}, alpha(gold, 210), 8, 5, 1.8f);
    drawDashed(dl, {bx0.x, bx1.y}, {bx0.x, bx0.y}, alpha(gold, 210), 8, 5, 1.8f);
    dl->AddText(ImGui::GetFont(), lblSz, {bx0.x + 6, bx1.y - lblSz - 5}, gold, "10 KM BATTLE AREA");

    ImVec2 blueP = toPx(L.blueGridX * 0.1f, L.blueGridZ * 0.1f);
    ImVec2 objP  = toPx(L.objGridX * 0.1f,  L.objGridZ * 0.1f);
    ImVec2 redP  = toPx(L.redGridX * 0.1f,  L.redGridZ * 0.1f);

    // Fuzzy RED threat zone (no cheating exact hidden vehicle spawns).
    float rx = pxPerKm * 1.45f, rz = pxPerKm * 1.05f;
    dl->AddEllipseFilled(redP, {rx, rz}, alpha(red, 42), 0.f, 32);
    dl->AddEllipse(redP, {rx, rz}, alpha(red, 210), 0.f, 32, 1.8f);
    char redLbl[128];
    if (L.enemyFormation[0]) {
        char estBuf[72]{};
        if (in.strategic) {
            int sel = selectedMission(*in.strategic);
            if (sel >= 0 && in.strategic->missions[sel].valid &&
                in.strategic->missions[sel].redFormation < kMaxFormations) {
                const auto& m = in.strategic->missions[sel];
                formatForceEstimate(in.strategic->formations[m.redFormation], m.intelConfidence, estBuf, sizeof estBuf, true);
            }
        }
        if (estBuf[0])
            std::snprintf(redLbl, sizeof redLbl, "%s: %s (%d%%)",
                          L.enemyFormation, estBuf, L.intelConfidencePct > 0 ? L.intelConfidencePct : 75);
        else
            std::snprintf(redLbl, sizeof redLbl, "%s  ~%d veh (%d%%)",
                          L.enemyFormation, L.estEnemyVehicles > 0 ? L.estEnemyVehicles : 20,
                          L.intelConfidencePct > 0 ? L.intelConfidencePct : 75);
    } else
        std::snprintf(redLbl, sizeof redLbl, "OPFOR EST. ZONE");
    ImVec2 rts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, redLbl);
    float rlx = std::clamp(redP.x - rts.x * 0.5f, mapPos.x + 8.f, mapEnd.x - rts.x - 10.f);
    float rly = std::max(mapPos.y + 8.f, redP.y - rz * 0.72f - rts.y * 0.5f);
    // Labels stay on the map only while their place is on it.
    auto onMap = [&](ImVec2 at, float rx, float ry) {
        return at.x + rx > mapPos.x && at.x - rx < mapEnd.x && at.y + ry > mapPos.y && at.y - ry < mapEnd.y;
    };
    const bool redSeen = onMap(redP, rx * .6f, rz * .6f);
    if (redSeen) {
        dl->AddRectFilled({rlx - 4, rly - 2}, {rlx + rts.x + 4, rly + rts.y + 2}, rgb(0x141414, 210), 2.f);
        dl->AddText(ImGui::GetFont(), lblSz, {rlx, rly}, red, redLbl);
    }

    // Avenue of approach (Attack) or Engagement Area arc (Defense).
    if (L.defending) {
        float dirRad = std::atan2(redP.x - blueP.x, -(redP.y - blueP.y));
        float eaR = pxPerKm * 2.4f;
        for (int s = -1; s <= 1; s += 2) {
            float a = dirRad + s * 0.52f;
            drawDashed(dl, blueP, {blueP.x + std::sin(a) * eaR, blueP.y - std::cos(a) * eaR},
                       alpha(blue, 210), 7, 5, 1.8f);
        }
        dl->AddText(ImGui::GetFont(), lblSz, {blueP.x + 12, blueP.y + 10}, blue, "LINE TO HOLD");
    } else {
        drawDashed(dl, blueP, objP, alpha(blue, 225), 9, 5, 2.2f);
        float ang = std::atan2(objP.y - blueP.y, objP.x - blueP.x);
        ImVec2 tip{blueP.x + (objP.x - blueP.x) * 0.62f, blueP.y + (objP.y - blueP.y) * 0.62f};
        dl->AddTriangleFilled(
            {tip.x + std::cos(ang) * 9, tip.y + std::sin(ang) * 9},
            {tip.x + std::cos(ang + 2.4f) * 8, tip.y + std::sin(ang + 2.4f) * 8},
            {tip.x + std::cos(ang - 2.4f) * 8, tip.y + std::sin(ang - 2.4f) * 8}, blue);
    }

    // Reserve the objective label first, so nothing lands on it.
    const float objR = pxPerKm;
    const char* siteName = (L.siteType == 6) ? " (SA-3)"
                         : (L.siteType == 7) ? " (DEPOT)"
                         : (L.siteType == 8) ? " (FUEL)"
                         : (L.siteType == 9) ? " (CHKPT)"
                         : (L.siteType == 10) ? " (BERMS)" : "";
    char objLbl[64];
    if (L.goals.count) std::snprintf(objLbl, sizeof objLbl, "MAIN%s", siteName);
    else std::snprintf(objLbl, sizeof objLbl, "OBJ %04d %04d%s", L.objGridX, L.objGridZ, siteName);
    ImVec2 ots = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, objLbl);
    float olx = std::clamp(objP.x - ots.x * 0.5f, mapPos.x + 8.f, mapEnd.x - ots.x - 12.f);
    float oly = (redP.y <= objP.y) ? (objP.y + objR + 5.f) : (objP.y - objR - ots.y - 9.f);
    // Each label sits above or below its circle, on the side with more room.
    std::vector<ImVec4> labels;
    if (redSeen) labels.push_back({rlx - 4, rly - 2, rlx + rts.x + 4, rly + rts.y + 2});
    // The place name, the scale and the grid readout keep their corners.
    labels.push_back({mapPos.x, mapPos.y, mapPos.x + size.x * .46f, mapPos.y + lblSz * 2.6f + 30});
    labels.push_back({mapPos.x, mapEnd.y - lblSz - 20, mapPos.x + size.x * .3f, mapEnd.y});
    labels.push_back({mapEnd.x - lblSz * 15, mapEnd.y - lblSz - 14, mapEnd.x, mapEnd.y});
    ImVec2 siteAt[objectives::maxGoals]{};
    char siteText[objectives::maxGoals][48]{};
    for (int i = 0; i < L.goals.count; ++i) {
        const auto& g = L.goals.goals[i];
        const ImVec2 at = toPx(g.gx * .1f, g.gz * .1f);
        const float half = lblSz * .8f;
        labels.push_back({at.x - half, at.y - half, at.x + half, at.y + half});
        if (g.kind != objectives::Kind::Site) continue;
        if (std::abs(at.x - objP.x) < objR * 2.5f) oly = at.y < objP.y ? objP.y + objR + 5.f : objP.y - objR - ots.y - 9.f;
        std::snprintf(siteText[i], sizeof siteText[i], "%s", g.name);
        for (char* c = siteText[i]; *c; ++c) *c = char(std::toupper(static_cast<unsigned char>(*c)));
        const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, siteText[i]);
        siteAt[i] = {std::clamp(at.x - ts.x * .5f, mapPos.x + 8.f, mapEnd.x - ts.x - 12.f),
                     std::clamp(at.y < objP.y ? at.y - objR - ts.y - 6.f : at.y + objR + 6.f, mapPos.y + 8.f, mapEnd.y - ts.y - 12.f)};
        if (!onMap(at, objR * .6f, objR * .6f)) siteText[i][0] = 0;
        else labels.push_back({siteAt[i].x, siteAt[i].y, siteAt[i].x + ts.x, siteAt[i].y + ts.y});
    }
    if (oly > mapEnd.y - ots.y - lblSz - 20.f && objP.y - objR - ots.y - 9.f > mapPos.y) oly = objP.y - objR - ots.y - 9.f;
    oly = std::clamp(oly, mapPos.y + 8.f, mapEnd.y - ots.y - lblSz - 20.f);
    const bool objSeen = onMap(objP, objR * .6f, objR * .6f);
    if (objSeen) labels.push_back({olx, oly, olx + ots.x, oly + ots.y});
    drawStrongpoints(dl, L, toPx, pxPerKm, red, blue, dark || classic, lblSz, mapPos, mapEnd, labels);

    // Exact Objective 1 km circle (OBJECTIVE_ONEKRADIUS = 10 grid units) with non-clipping label pill.
    dl->AddCircleFilled(objP, objR, alpha(gold, 24), 40);
    dl->AddCircle(objP, objR, gold, 40, 2.2f);
    dl->AddLine({objP.x - 10, objP.y}, {objP.x + 10, objP.y}, gold, 1.6f);
    dl->AddLine({objP.x, objP.y - 10}, {objP.x, objP.y + 10}, gold, 1.6f);
    if (objSeen) {
        dl->AddRectFilled({olx - 4, oly - 2}, {olx + ots.x + 4, oly + ots.y + 2}, rgb(0x141814, 210), 2.f);
        dl->AddText(ImGui::GetFont(), lblSz, {olx, oly}, gold, objLbl);
    }

    // The other objectives: a ring each, and the way there from the main one.
    for (int i = 0; i < L.goals.count; ++i) {
        const auto& g = L.goals.goals[i];
        const ImVec2 at = toPx(g.gx * .1f, g.gz * .1f);
        const float badge = lblSz * .72f;
        ImVec2 mark = at;
        if (g.kind == objectives::Kind::Site) {
            const auto& from = L.goals.goals[i - 1];
            const ImVec2 a = toPx(from.gx * .1f, from.gz * .1f);
            const float dx = at.x - a.x, dy = at.y - a.y, d = std::max(1.f, std::hypot(dx, dy));
            if (d > objR * 2 + 4)
                drawDashed(dl, {a.x + dx / d * objR, a.y + dy / d * objR}, {at.x - dx / d * objR, at.y - dy / d * objR},
                           alpha(gold, 220), 7, 5, 2.f);
            dl->AddCircleFilled(at, objR, alpha(gold, 14), 40);
            dl->AddCircle(at, objR, alpha(gold, 225), 40, 1.7f);
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, siteText[i]);
            const ImVec2 to = siteAt[i];
            if (siteText[i][0]) dl->AddRectFilled({to.x - 4, to.y - 2}, {to.x + ts.x + 4, to.y + ts.y + 2}, rgb(0x141814, 210), 2.f);
            dl->AddText(ImGui::GetFont(), lblSz, to, gold, siteText[i]);
        } else if (g.kind == objectives::Kind::Main) mark = objP;
        char n[4];
        std::snprintf(n, sizeof n, "%d", i + 1);
        const ImVec2 ns = ImGui::GetFont()->CalcTextSizeA(lblSz * 1.05f, FLT_MAX, 0.f, n);
        dl->AddCircleFilled(mark, badge, gold, 24);
        dl->AddCircle(mark, badge, rgb(0x141814), 24, 1.5f);
        dl->AddText(ImGui::GetFont(), lblSz * 1.05f, {mark.x - ns.x * .5f, mark.y - ns.y * .5f}, rgb(0x141814), n);
    }

    // Exact BLUE player start point (NATO armor counter).
    float bw = 11.f, bh = 7.f;
    dl->AddRectFilled({blueP.x - bw, blueP.y - bh}, {blueP.x + bw, blueP.y + bh}, blue);
    dl->AddRect({blueP.x - bw, blueP.y - bh}, {blueP.x + bw, blueP.y + bh}, rgb(0x101418), 0.f, 0, 1.6f);
    dl->AddEllipse(blueP, {bw * 0.62f, bh * 0.62f}, rgb(0xffffff), 0.f, 16, 1.4f);
    char startLbl[48];
    std::snprintf(startLbl, sizeof startLbl, "START %04d %04d", L.blueGridX, L.blueGridZ);
    ImVec2 sts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, startLbl);
    float slx = std::clamp(blueP.x - sts.x * 0.5f, mapPos.x + 8.f, mapEnd.x - sts.x - 12.f);
    float sly = blueP.y - bh - sts.y - 7.f;
    if (onMap(blueP, 0, 0)) {
        dl->AddRectFilled({slx - 4, sly - 2}, {slx + sts.x + 4, sly + sts.y + 2}, rgb(0x141814, 210), 2.f);
        dl->AddText(ImGui::GetFont(), lblSz, {slx, sly}, blue, startLbl);
    }

    // High-stakes Major City / Key Landmark badge (top-left) when fighting in/near a landmark.
    float lmDistKm = 0.f;
    const landmarks::Landmark* nearLm = landmarks::findNearest(sheet.lms, L.objGridX, L.objGridZ, 65, &lmDistKm);
    if (nearLm) {
        Color bc = nearLm->tier >= 3 ? rgb(0xffd76a) : nearLm->tier == 2 ? rgb(0x7cc4ff) : rgb(0xd8dfd4);
        char bLine1[96], bLine2[140];
        if (lmDistKm < .3f) std::snprintf(bLine1, sizeof bLine1, "%s", nearLm->name);
        else std::snprintf(bLine1, sizeof bLine1, "%s, %.1f km from the objective", nearLm->name, lmDistKm);
        std::snprintf(bLine2, sizeof bLine2, "%s", nearLm->bonus[0] ? nearLm->bonus : "Strategic sector objective");
        ImVec2 s1 = ImGui::GetFont()->CalcTextSizeA(lblSz * 1.08f, FLT_MAX, 0.f, bLine1);
        ImVec2 s2 = ImGui::GetFont()->CalcTextSizeA(lblSz * 0.90f, FLT_MAX, 0.f, bLine2);
        float bwBox = std::max(s1.x, s2.x) + 18.f;
        float bhBox = s1.y + s2.y + 12.f;
        ImVec2 bp{mapPos.x + 12.f, mapPos.y + 22.f};
        dl->AddRectFilled(bp, {bp.x + bwBox, bp.y + bhBox}, rgb(0x101512, 228), 4.f);
        dl->AddRect(bp, {bp.x + bwBox, bp.y + bhBox}, alpha(bc, 210), 4.f, 0, 1.5f);
        dl->AddText(ImGui::GetFont(), lblSz * 1.08f, {bp.x + 9.f, bp.y + 4.f}, bc, bLine1);
        dl->AddText(ImGui::GetFont(), lblSz * 0.90f, {bp.x + 9.f, bp.y + 6.f + s1.y}, alpha(ink, 215), bLine2);
    }
    // North arrow (top-right, clean clearance) & 2 km scale bar (bottom-left).
    ImVec2 nPos{mapEnd.x - 24, mapPos.y + 38};
    dl->AddCircleFilled(nPos, 15, rgb(0x141814, 195));
    dl->AddCircle(nPos, 15, alpha(ink, 210), 20, 1.2f);
    dl->AddTriangleFilled({nPos.x, nPos.y - 9}, {nPos.x - 5, nPos.y + 6}, {nPos.x + 5, nPos.y + 6}, ink);
    ImVec2 nts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, "N");
    dl->AddText(ImGui::GetFont(), lblSz, {nPos.x - nts.x * 0.5f, nPos.y - 15 - nts.y - 2}, ink, "N");

    ImVec2 sb{mapPos.x + 14, mapEnd.y - 20};
    const float barKm = pxPerKm * 2 < size.x * .3f ? 2.f : pxPerKm < size.x * .3f ? 1.f : .5f;
    float bar2 = pxPerKm * barKm;
    dl->AddRectFilled({sb.x - 6, sb.y - 10}, {sb.x + bar2 + 44, sb.y + 10}, rgb(0x141814, 195), 2.f);
    dl->AddRectFilled(sb, {sb.x + bar2 * 0.5f, sb.y + 5}, ink);
    dl->AddRectFilled({sb.x + bar2 * 0.5f, sb.y}, {sb.x + bar2, sb.y + 5}, alpha(ink, 80));
    dl->AddRect(sb, {sb.x + bar2, sb.y + 5}, ink);
    dl->AddText(ImGui::GetFont(), lblSz, {sb.x + bar2 + 6, sb.y - 5}, ink, barKm == 2 ? "2 km" : barKm == 1 ? "1 km" : "500 m");

    // Live cursor 4-digit grid + elevation readout.
    ImVec2 mp = ImGui::GetMousePos();
    if (mp.x >= mapPos.x && mp.x <= mapEnd.x && mp.y >= mapPos.y && mp.y <= mapEnd.y) {
        float hKmX = km0X + (mp.x - mapPos.x) / size.x * spanXKm;
        float hKmZ = km0Z + (mp.y - mapPos.y) / size.y * kSpanZKm;
        int gx = std::clamp(int(std::lround(hKmX * 10.f)), 0, 1920);
        int gz = std::clamp(int(std::lround(hKmZ * 10.f)), 0, 1920);
        float elevM = tacSheet.sampleHeightKm(hKmX, hKmZ) * 0.25f;
        char cbuf[48];
        std::snprintf(cbuf, sizeof cbuf, "Grid %04d %04d  ~%.0fm", gx, gz, elevM);
        ImVec2 cts = ImGui::GetFont()->CalcTextSizeA(lblSz, FLT_MAX, 0.f, cbuf);
        dl->AddRectFilled({mapEnd.x - cts.x - 16, mapEnd.y - cts.y - 10},
                          {mapEnd.x - 6, mapEnd.y - 4}, rgb(0x141814, 210), 2.f);
        dl->AddText(ImGui::GetFont(), lblSz, {mapEnd.x - cts.x - 11, mapEnd.y - cts.y - 7}, ink, cbuf);
    }

    dl->PopClipRect();
    dl->AddRect(mapPos, mapEnd, alpha(ink, 165), 0.f, 0, 1.5f);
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
          in.lastReport, in.showMoves, view,                     pos,                    size,
          em,            scale,                                  theme == FieldMap,      theme == Classic1998};
    m.dl->PushClipRect(pos, m.end(), true);
    m.base();
    m.front();
    m.moves();
    auto delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    int choice = m.overlay(hovered && !drag, click && !delta.x && !delta.y);
    m.marginalia(hovered && !drag);
    m.dl->PopClipRect();
    m.dl->AddRect(pos, m.end(), alpha(m.p.ink, 148));
    return choice;
}
} // namespace m1::campaign_ui::map
