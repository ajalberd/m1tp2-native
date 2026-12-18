#include "foliage_mesh.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace m1::plants {
namespace {
constexpr float Tau = 6.2831853f;
constexpr float Wood = 1, Leaf = 2, CrownTop = 3, Spray = 4;
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(Vec v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vec unit(Vec a) { return a * (1.f / length(a)); }

void weights(Mesh& mesh) {
    float top = .01f;
    for (auto& v : mesh) top = std::max(top, v.pos.y);
    for (auto& v : mesh) v.sway = std::max(0.f, v.pos.y / top) * (v.tag >= Leaf ? 1.f : .15f * v.tag);
}

struct Builder {
    Mesh mesh;
    float phase;
    void face(Vec a, Vec b, Vec c, Vec color, float tag) {
        Vec normal = unit(cross(b - a, c - a));
        for (Vec p : {a, b, c}) mesh.push_back({p, normal, color, tag, 0});
    }
    // Closed tapered trunk or branch, with a horizontal section at each end.
    void stem(Vec a, Vec b, float r, float s, Vec color) {
        Vec p{1, 0, 0};
        for (int i = 1; i <= 6; ++i) {
            Vec q{std::cos(Tau * i / 6), 0, std::sin(Tau * i / 6)};
            if (i == 6) q = {1, 0, 0};
            face(a, a + p * r, a + q * r, color, Wood);
            face(b, b + q * s, b + p * s, color, Wood);
            face(a + p * r, b + p * s, b + q * s, color, Wood);
            face(a + p * r, b + q * s, a + q * r, color, Wood);
            p = q;
        }
    }
    // A broken rim and a second, offset ring keep crowns irregular in overhead views.
    void crown(Vec center, Vec radii, Vec color, bool cone = false, int sides = 7) {
        Vec top = center + Vec{.08f * radii.x, radii.y, 0}, bottom = center - Vec{0, radii.y, 0};
        Vec lo[10], hi[10];
        for (int i = 0; i < sides; ++i) {
            float a = phase + Tau * i / sides, k = 1.f + .11f * std::sin(7.1f * i + phase);
            float y = (cone ? -.77f : -.28f) + .11f * std::cos(4 * a);
            lo[i] = center + Vec{radii.x * k * std::cos(a), radii.y * y, radii.z * k * std::sin(a)};
            float r = cone ? .52f : .81f;
            hi[i] = center + Vec{radii.x * r * std::cos(a + .22f), radii.y * (cone ? .06f : .52f),
                                 radii.z * r * std::sin(a + .22f)};
        }
        for (int i = 0; i < sides; ++i) {
            int j = (i + 1) % sides;
            face(bottom, lo[i], lo[j], color * .72f, Leaf);
            face(lo[i], hi[i], lo[j], color, Leaf);
            face(lo[j], hi[i], hi[j], color, Leaf);
            face(top, hi[j], hi[i], color * 1.13f, Leaf);
        }
        phase += .81f;
    }
    void frond(Vec base, float angle, float rise, Vec color) {
        Vec dir{std::cos(angle), 0, std::sin(angle)}, side{-dir.z, 0, dir.x};
        Vec mid = base + dir * 1.65f + Vec{0, rise, 0}, tip = base + dir * 3.33f + Vec{0, rise - 1.25f, 0};
        Vec rim[] = {mid + side * .66f, mid + Vec{0, .39f, 0}, mid - side * .66f, mid - Vec{0, .25f, 0}};
        for (int i = 0; i < 4; ++i) {
            face(base, rim[i], rim[(i + 1) % 4], color, Leaf);
            face(tip, rim[(i + 1) % 4], rim[i], color, Leaf);
        }
    }
};
bool readVec(std::istream& in, Vec& v, float limit) {
    return (in >> v.x >> v.y >> v.z) && std::abs(v.x) <= limit && std::abs(v.y) <= limit && std::abs(v.z) <= limit;
}
int indexOf(const std::string& s, int size) {
    int n = 0;
    auto result = std::from_chars(s.data(), s.data() + s.size(), n);
    if (result.ec != std::errc{} || result.ptr != s.data() + s.size() || !n || n > size || n < -size) return -1;
    return n < 0 ? size + n : n - 1;
}
float materialTag(std::string name) {
    for (char& c : name)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    for (auto p : {"bark", "wood", "trunk"})
        if (name.starts_with(p)) return Wood;
    return name.starts_with("base") || name.starts_with("shadow") ? 0 : Leaf;
}
bool openSmall(std::ifstream& f, const std::string& path) {
    f.open(path, std::ios::binary | std::ios::ate);
    if (!f || f.tellg() <= 0 || f.tellg() > 1024 * 1024) return false;
    f.seekg(0);
    return true;
}
} // namespace

const char* Name(int slot) {
    static const char* names[] = {"pine", "oak", "birch", "bush", "palm", "cypress", "scrub"};
    return names[slot / 2];
}

Mesh MakeMesh(int slot) {
    float v = float(slot % 2);
    Builder b{{}, .3f + v};
    Vec bark{.30f, .22f, .14f};
    switch (slot / 2) {
    case Pine:
        b.stem({0, -.45f, 0}, {0, 13, 0}, .39f, .11f, bark);
        for (int i = 0; i < 4; ++i) {
            float r = 3.25f - i * .52f - v * .37f;
            b.crown({0, 5.5f + 2.42f * i + v, 0}, {r, 3.05f, r * .94f},
                    {.115f + i * .025f, .23f + i * .037f, .12f + i * .012f}, true, 9);
        }
        break;
    case Oak:
    case Birch: {
        bool birch = slot / 2 == Birch;
        float r = birch ? 1.67f : 2.85f, spread = birch ? 1.13f : 2.12f;
        Vec fork{.28f * v, 5, 0};
        if (birch) bark = {.72f, .70f, .63f};
        b.stem({0, -.45f, 0}, fork, birch ? .25f : .56f, birch ? .18f : .37f, bark);
        for (int i = 0; i < 3; ++i) {
            float a = Tau * i / 3 + v * .58f;
            Vec c{spread * std::cos(a), 7.4f + .83f * i + v, spread * std::sin(a)};
            b.stem(fork, c, birch ? .13f : .27f, .09f, bark);
            b.crown(c, {r, 2.85f, r},
                    {.18f + i * .026f + (birch ? .08f : 0), .30f + i * .045f + (birch ? .06f : 0), .125f});
        }
        b.crown({-.24f, 10.6f + v, 0}, {r, 2.65f, r}, {.28f, .42f, .16f});
        if (!birch) {
            b.crown({-1.6f, 9.8f + v, 1.45f}, {2.6f, 2.38f, 2.43f}, {.24f, .375f, .135f});
            b.crown({1.84f, 9.72f - v, -1.53f}, {2.62f, 2.68f, 2.5f}, {.23f, .35f, .13f});
        } else if (v) {
            b.crown({.95f, 9.9f, 1.28f}, {1.48f, 2.77f, 1.5f}, {.31f, .45f, .18f});
        }
        break;
    }
    case Bush:
    case Scrub: {
        bool dry = slot / 2 == Scrub;
        float s = dry ? .52f : 1.f;
        for (int i = -1; i <= 1; ++i) {
            float h = s * (i ? 1.05f : 1.48f + .18f * v);
            Vec color = dry ? Vec{.34f, .36f, .21f} : Vec{.18f, .31f, .12f};
            b.crown({i * s, h - .4f, .27f * s * i}, {1.34f * s, h, 1.58f * s}, color * (1.f - .09f * i), false, 6);
        }
        break;
    }
    case Palm: {
        Vec bend{.62f, 4, 0}, end{.27f, 9 + v, 0};
        b.stem({0, -.45f, 0}, bend, .32f, .24f, bark);
        b.stem(bend, end, .24f, .23f, bark);
        b.crown(end, {.72f, .61f, .72f}, {.25f, .31f, .13f}, false, 6);
        for (int i = 0; i < 9; ++i)
            b.frond(end, i * Tau / 9 + v, .16f + .24f * (i % 3), {.21f + i * .012f, .365f + i * .006f, .155f});
        for (int i = 0; i < 5; ++i)
            b.frond(end, i * Tau / 5 + .35f + v, 1.25f + .31f * (i % 2), {.31f, .435f, .175f});
        break;
    }
    case Cypress:
        b.stem({0, -.45f, 0}, {0, 6, 0}, .27f, .12f, bark);
        b.crown({0, 6 + v, 0}, {1.32f, 5.65f, 1.24f}, {.125f, .26f, .12f});
        b.crown({0, 9 + v, 0}, {.95f, 2.95f, .96f}, {.16f, .31f, .14f}, true);
        break;
    }
    weights(b.mesh);
    return std::move(b.mesh);
}

// Fixed crossed planes keep the tree stationary when the camera orbits it.
// The sloping third plane fills the crown in overhead views and shadow maps.
// The first three planes alone form the distant mesh.
Mesh MakeCutout(int slot, bool natural, int& distantVertices) {
    int species = slot / 2;
    bool shrub = species == Bush || species == Scrub;
    constexpr float widths[] = {7.6f, 11.8f, 6.7f, 5.f, 7.1f, 3.4f, 3.2f};
    constexpr float heights[] = {16.f, 13.6f, 14.f, 2.65f, 9.7f, 12.f, 1.35f};
    float w = widths[species] * .5f, h = heights[species] * (slot % 2 ? 1.07f : 1.f);
    Builder b{{}, 0};
    auto card = [&](Vec mid, Vec across, Vec up, int tile, float value, float tag = Leaf,
                    float heightFraction = 1.f) {
        float u = (tile % 4) * .25f, v = (tile / 4) * .125f + (natural ? .5f : 0.f);
        for (int i : {0, 1, 2, 2, 1, 3}) {
            float a = float(i & 1), t = float(i >> 1);
            Vec p = mid + across * (2 * a - 1) + up * (2 * t - 1);
            // Rounded shading across the crown, independent of the plane facing.
            Vec n = unit({p.x / w, .25f + .87f * p.y / h, p.z / w});
            Vec color = {value, value, value};
            if (species == Scrub && tile == 14) color = {1.34f * value, 1.03f * value, .88f * value};
            b.mesh.push_back({p, n, color, tag, 0, u + (8.f + a * 240.f) / 1024.f,
                              v + (8.f + (1.f - t) * heightFraction * 240.f) / 2048.f});
        }
    };
    float bottom = shrub ? -.31f : -.38f;
    Vec center{0, (h + bottom) * .5f, 0}, vertical{0, (h - bottom) * .5f, 0};
    card(center, {w, 0, 0}, vertical, slot, 1.f);
    card(center, {0, 0, shrub ? .66f * w : w}, vertical, slot ^ 1, .95f);
    int top = species == Pine || species == Cypress ? 15 : 14;
    float cap = shrub ? .58f : species == Palm ? .66f : .84f;
    float y = shrub ? .62f : species == Pine ? .56f : .74f;
    card({0, y * h, 0}, {w * cap, .052f * h, 0}, {0, -.067f * h, w * cap}, top, .97f, CrownTop);
    distantVertices = int(b.mesh.size());
    // Close up, give the trunk real volume and break up the cross with
    // layered, oblique sprays at different heights.
    if (!shrub) {
        float r = species == Oak ? .36f : .19f;
        Vec wood = species == Birch ? Vec{.59f, .56f, .49f} : Vec{.255f, .215f, .16f};
        b.stem({0, bottom, 0}, {0, .55f * h, 0}, r, .52f * r, wood);
    }
    if (natural && species != Palm) {
        bool conifer = species == Pine || species == Cypress;
        int sprays = shrub ? 6 : conifer ? 13 : 9;
        for (int i = 0; i < sprays; ++i) {
            float a = i * 2.39996f + .53f + .71f * (slot % 2), t = float(i) / sprays;
            Vec dir{std::cos(a), 0, std::sin(a)};
            float radius = conifer ? .61f * (1.f - t) : .53f - .19f * t;
            Vec mid = dir * (w * radius);
            mid.y = h * (conifer ? .25f + .66f * t : shrub ? .39f + .31f * t : .49f + .34f * t);
            if (shrub) mid.z *= .68f;
            float span = w * (conifer ? .39f * (1.f - t) + .09f : .43f);
            Vec across{-dir.z * span, .035f * h, dir.x * span};
            Vec rise = dir * ((conifer ? -.74f : .41f) * span) + Vec{0, (conifer ? .085f : .162f) * h, 0};
            if (shrub) {
                across = across * .79f;
                across.z *= .68f;
                rise = dir * (.15f * span) + Vec{0, .225f * h, 0};
                rise.z *= .68f;
            }
            card(mid, across, rise, top, .82f + t * .26f, Spray);
            if (!shrub && !conifer && i < 5) {
                Vec start{0, (.24f + .29f * t) * h, 0};
                Vec fork = start + (mid - start) * .49f + Vec{0, -.056f * h, 0};
                Vec wood = species == Birch ? Vec{.54f, .51f, .44f} : Vec{.24f, .19f, .145f};
                b.stem(start, fork, .12f, .085f, wood);
                b.stem(fork, mid, .085f, .026f, wood);
            }
        }
    } else if (natural && species == Palm) {
        // Cross two additional fans at the crown using just the fronds
        // from the upright texture, so the trunk stays single.
        for (float side : {-1.f, 1.f})
            card({0, .65f * h, 0}, {.67f * w, side * .03f * h, side * .67f * w}, {0, .28f * h, 0}, slot, .94f,
                 Spray, .64f);
    }
    weights(b.mesh);
    return std::move(b.mesh);
}

bool ReadObj(const std::string& path, Mesh& mesh) {
    std::ifstream file;
    if (!openSmall(file, path)) return false;
    std::unordered_map<std::string, Vec> colors;
    std::vector<Vec> positions, normals;
    Mesh result;
    std::string line, key, material;
    bool loadedLibrary = false;
    while (std::getline(file, line)) {
        std::istringstream in(line);
        if (!(in >> key)) continue;
        Vec v;
        if (key == "v" || key == "vn") {
            if (!readVec(in, v, 40)) return false;
            if (key == "v")
                positions.push_back(v);
            else if (length(v) > .0001f)
                normals.push_back(unit(v));
            else
                return false;
        } else if (key == "mtllib") {
            std::string name, mat;
            std::ifstream library;
            if (loadedLibrary || !(in >> name) || name.find_first_of("\\/:") != std::string::npos ||
                !name.ends_with(".mtl") ||
                !openSmall(library, path.substr(0, path.find_last_of("\\/") + 1) + name))
                return false;
            loadedLibrary = true;
            while (std::getline(library, line)) {
                std::istringstream m(line);
                if (!(m >> key)) continue;
                if (key == "newmtl") m >> mat;
                if (key == "Kd" && readVec(m, v, 1) && std::min({v.x, v.y, v.z}) >= 0) colors[mat] = v;
            }
        } else if (key == "usemtl") {
            if (!(in >> material)) return false;
        } else if (key == "f") {
            auto color = colors.find(material);
            if (color == colors.end()) return false;
            Vertex face[4];
            int n = 0;
            std::string token;
            while (in >> token && token[0] != '#') {
                auto first = token.find('/'), last = token.rfind('/');
                if (n >= 4 || first == last) return false;
                int p = indexOf(token.substr(0, first), int(positions.size()));
                int j = indexOf(token.substr(last + 1), int(normals.size()));
                if (p < 0 || j < 0) return false;
                face[n++] = {positions[p], normals[j], color->second, materialTag(material), 0};
            }
            if (n < 3) return false;
            for (int i = 2; i < n; ++i) result.insert(result.end(), {face[0], face[i - 1], face[i]});
            if (result.size() > 350 * 3) return false;
        }
    }
    if (result.empty()) return false;
    weights(result);
    mesh = std::move(result);
    return true;
}
} // namespace m1::plants
