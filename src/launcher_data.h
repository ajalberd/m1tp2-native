#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace launcher {
using Bytes = std::vector<uint8_t>;

inline Bytes Read(const std::string& path, long limit) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    long length = std::fseek(f, 0, SEEK_END) == 0 ? std::ftell(f) : -1;
    Bytes data;
    if (length > 0 && length <= limit && !std::fseek(f, 0, SEEK_SET)) {
        data.resize(static_cast<size_t>(length));
        if (std::fread(data.data(), 1, static_cast<size_t>(length), f) != data.size()) data.clear();
    }
    std::fclose(f);
    return data;
}

// The mod file that would keep the game from starting with the mod, or empty when all is well.
// Without our ddraw.dll the 1998 game starts on Windows' own and stops at SetDisplayMode().
inline std::string BrokenModFile(const std::string& dir) {
    const Bytes shim = Read(dir + "\\ddraw.dll", 16 * 1024 * 1024);
    static const char mark[] = "M1TP2_RecompInit";
    if (std::search(shim.begin(), shim.end(), mark, mark + sizeof mark - 1) == shim.end()) return "ddraw.dll";
    FILE* core = std::fopen((dir + "\\m1tp2_recomp.dll").c_str(), "rb");
    if (!core) return "m1tp2_recomp.dll";
    std::fclose(core);
    return {};
}

inline uint16_t Word(const Bytes& b, size_t off) {
    return static_cast<uint16_t>(b[off] | (uint16_t(b[off + 1]) << 8));
}
inline int16_t SWord(const Bytes& b, size_t off) {
    return static_cast<int16_t>(Word(b, off));
}
inline uint32_t Dword(const Bytes& b, size_t off) {
    return uint32_t(Word(b, off)) | (uint32_t(Word(b, off + 2)) << 16);
}
inline int32_t SDword(const Bytes& b, size_t off) {
    return static_cast<int32_t>(Dword(b, off));
}

// The original menus use single-plane 640x480 PCX with a trailing VGA palette.
inline Bytes MenuArt(const Bytes& b) {
    if (b.size() < 128 + 769 || b[0] != 10 || b[2] != 1 || b[3] != 8 || b[65] != 1 ||
        Word(b, 4) != 0 || Word(b, 6) != 0 || Word(b, 8) != 639 || Word(b, 10) != 479 ||
        Word(b, 66) != 640 || b[b.size() - 769] != 12) return {};
    const size_t end = b.size() - 769;
    Bytes pixels(640 * 480 * 4);
    size_t src = 128, dst = 0;
    while (dst < pixels.size()) {
        if (src >= end) return {};
        unsigned count = 1, index = b[src++];
        if (index >= 192) {
            count = index & 63;
            if (!count || src >= end) return {};
            index = b[src++];
        }
        if (count > (pixels.size() - dst) / 4) return {};
        const auto* color = b.data() + end + 1 + index * 3;
        for (; count; --count) {
            std::memcpy(pixels.data() + dst, color, 3);
            pixels[dst + 3] = 255;
            dst += 4;
        }
    }
    return pixels;
}

struct PcxTexture256 {
    Bytes rgba;                   // 256 x 256 x 4 RGBA (palette index 0 -> alpha=0)
    std::array<uint8_t, 768> pal{}; // 256 RGB entries for flat-colored polygons
    int srcW = 0, srcH = 0;
    bool valid() const { return rgba.size() == 256 * 256 * 4; }
};

// Decode an 8-bit RLE PCX vehicle texture (width<=256, height<=256) into a 256x256 RGBA sheet.
// Index 0 is the in-game chroma key (alpha=0); its RGB is bled from opaque neighbors to prevent
// dark-red bilinear halo fringes around transparent gun barrels, rotors, and track cutouts.
inline PcxTexture256 DecodeVehiclePcx(const Bytes& b) {
    PcxTexture256 out;
    if (b.size() < 128 + 769 || b[0] != 10 || b[2] != 1 || b[3] != 8 || b[65] != 1 ||
        b[b.size() - 769] != 12) return out;
    int x0 = Word(b, 4), y0 = Word(b, 6), x1 = Word(b, 8), y1 = Word(b, 10);
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    int bpl = Word(b, 66);
    if (w <= 0 || h <= 0 || w > 256 || h > 256 || bpl < w || bpl > 512) return out;

    const size_t palOff = b.size() - 768;
    const size_t end = b.size() - 769;
    std::memcpy(out.pal.data(), b.data() + palOff, 768);
    out.srcW = w;
    out.srcH = h;

    std::vector<uint8_t> idxBuf(256 * 256, 0);
    std::vector<uint8_t> row(size_t(bpl), 0);
    size_t src = 128;
    for (int y = 0; y < h; ++y) {
        int col = 0;
        while (col < bpl && src < end) {
            uint8_t v = b[src++];
            if (v >= 192) {
                int cnt = v & 63;
                if (src >= end) break;
                uint8_t val = b[src++];
                for (int k = 0; k < cnt && col < bpl; ++k) row[size_t(col++)] = val;
            } else {
                row[size_t(col++)] = v;
            }
        }
        std::memcpy(idxBuf.data() + size_t(y) * 256, row.data(), size_t(w));
    }

    out.rgba.assign(256 * 256 * 4, 0);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            uint8_t idx = idxBuf[size_t(y) * 256 + size_t(x)];
            size_t p = (size_t(y) * 256 + size_t(x)) * 4;
            if (idx != 0) {
                out.rgba[p + 0] = out.pal[size_t(idx) * 3 + 0];
                out.rgba[p + 1] = out.pal[size_t(idx) * 3 + 1];
                out.rgba[p + 2] = out.pal[size_t(idx) * 3 + 2];
                out.rgba[p + 3] = 255;
            }
        }
    }

    // 1-pass neighbor RGB bleed into transparent pixels (keeps alpha=0, removes bilinear fringe)
    Bytes copy = out.rgba;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t p = (size_t(y) * 256 + size_t(x)) * 4;
            if (copy[p + 3] != 0) continue;
            int sr = 0, sg = 0, sb = 0, n = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                int ny = y + dy;
                if (ny < 0 || ny >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx;
                    if (nx < 0 || nx >= w) continue;
                    size_t np = (size_t(ny) * 256 + size_t(nx)) * 4;
                    if (copy[np + 3] != 0) {
                        sr += copy[np + 0]; sg += copy[np + 1]; sb += copy[np + 2]; ++n;
                    }
                }
            }
            if (n > 0) {
                out.rgba[p + 0] = static_cast<uint8_t>(sr / n);
                out.rgba[p + 1] = static_cast<uint8_t>(sg / n);
                out.rgba[p + 2] = static_cast<uint8_t>(sb / n);
            }
        }
    }
    return out;
}

// Exact M1TP2 Catalog.c 32-bit filename hash (0x427180).
inline uint32_t CatalogHash(const std::string& name) {
    if (name.empty()) return 0;
    std::string norm;
    norm.reserve(name.size());
    for (unsigned char ch : name) {
        if (ch == '/') norm.push_back('\\');
        else norm.push_back(static_cast<char>(std::tolower(ch)));
    }
    uint32_t b0 = static_cast<unsigned char>(norm[0]);
    uint32_t b1 = norm.size() > 1 ? static_cast<unsigned char>(norm[1]) : 0u;
    uint32_t top = ((b1 ^ b0) & 0xFFu) << 24;
    uint32_t odd = 0, even = 0, w = 3;
    for (unsigned char ch : norm) {
        int32_t c = ch < 128 ? int32_t(ch) : int32_t(ch) - 256;
        uint32_t term = static_cast<uint32_t>(int32_t(w) * c);
        if (w & 1u) odd ^= term;
        else even ^= term;
        ++w;
    }
    return top | (((odd << 8) ^ even) & 0x00FFFFFFu);
}

// Lightweight indexed reader for M1TP2 .cat archives (reads only the header directory into RAM;
// fetches individual assets on demand via fseek/fread so 46MB m1.cat loads in <1ms).
struct CatIndex {
    std::string path;
    struct Entry { uint32_t hash, off, size; };
    std::vector<Entry> entries;
    uint64_t fileSize = 0;

    bool open(const std::string& catPath) {
        path = catPath;
        entries.clear();
        FILE* f = std::fopen(catPath.c_str(), "rb");
        if (!f) return false;
        if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
        long sz = std::ftell(f);
        if (sz < 4) { std::fclose(f); return false; }
        fileSize = static_cast<uint64_t>(sz);
        std::fseek(f, 0, SEEK_SET);

        uint32_t count = 0;
        if (std::fread(&count, 4, 1, f) != 1 || count == 0 || count > 25000 ||
            4 + uint64_t(count) * 12 > fileSize) {
            std::fclose(f);
            return false;
        }
        Bytes tbl(size_t(count) * 12);
        if (std::fread(tbl.data(), 1, tbl.size(), f) != tbl.size()) {
            std::fclose(f);
            return false;
        }
        std::fclose(f);

        entries.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            size_t p = size_t(i) * 12;
            uint32_t h = Dword(tbl, p);
            uint32_t off = Dword(tbl, p + 4);
            uint32_t esz = Dword(tbl, p + 8);
            if (uint64_t(off) + uint64_t(esz) <= fileSize) {
                entries.push_back({h, off, esz});
            }
        }
        return !entries.empty();
    }

    Bytes readEntry(const std::string& relPath) const {
        if (entries.empty() || relPath.empty()) return {};
        uint32_t h = CatalogHash(relPath);
        for (const auto& e : entries) {
            if (e.hash == h && e.size > 0 && e.size <= 4 * 1024 * 1024) {
                FILE* f = std::fopen(path.c_str(), "rb");
                if (!f) return {};
                Bytes out(e.size);
                bool ok = (std::fseek(f, long(e.off), SEEK_SET) == 0) &&
                          (std::fread(out.data(), 1, e.size, f) == e.size);
                std::fclose(f);
                return ok ? out : Bytes{};
            }
        }
        return {};
    }
};

struct Vec3f {
    float x = 0, y = 0, z = 0;
};

struct Face3dz {
    std::array<uint16_t, 4> idx{};
    std::array<float, 4> u{};
    std::array<float, 4> v{};
    uint8_t count = 0;
    uint8_t colorIndex = 0;
    bool textured = false;
    bool alphaCutout = false;
};

struct AttachPoint {
    uint8_t slot = 0;
    Vec3f pos{};
};

struct MeshPart3dz {
    std::string textureName;
    PcxTexture256 texture;
    std::vector<Vec3f> verts;
    std::vector<Face3dz> faces;
    std::vector<AttachPoint> attachPoints;
    Vec3f pivot{};
    bool isTurret = false;
    uint8_t spinAxis = 0; // 0=none, 1=Y (main rotor), 2=X (tail rotor)
};

struct Mesh3dz {
    std::vector<MeshPart3dz> parts;
    float radius = 1.0f;
    Vec3f center{};
    int totalPolys = 0;
    bool hasTextures = false;
    bool valid() const { return !parts.empty() && totalPolys > 0; }
};

inline bool Parse3dzPart(const Bytes& data, MeshPart3dz& part, bool isTurret, uint8_t spinAxis, Vec3f attachOffset) {
    if (data.size() < 22) return false;
    auto rd16 = [&](size_t off) -> int16_t {
        return static_cast<int16_t>(data[off] | (uint16_t(data[off + 1]) << 8));
    };
    auto rdu16 = [&](size_t off) -> uint16_t {
        return static_cast<uint16_t>(data[off] | (uint16_t(data[off + 1]) << 8));
    };

    // Embedded texture filename at bytes [2..15]
    part.textureName.clear();
    for (size_t i = 2; i < 16 && data[i] != 0; ++i) {
        if (data[i] >= 32 && data[i] < 127) part.textureName.push_back(static_cast<char>(data[i]));
    }
    while (!part.textureName.empty() && part.textureName.back() == ' ') part.textureName.pop_back();

    int16_t nIns = rd16(16);
    int16_t nPts = rd16(18);
    int16_t nNorms = rd16(20);
    if (nIns < 0 || nIns > 64 || nPts <= 0 || nPts > 2048 || nNorms <= 0 || nNorms > 2048) return false;

    size_t pos = 22;
    struct Ins { float dx, dy, dz; };
    std::vector<Ins> inserts;
    if (nIns > 1) {
        if (pos + size_t(nIns - 1) * 8 > data.size()) return false;
        inserts.reserve(size_t(nIns - 1));
        for (int i = 0; i < nIns - 1; ++i) {
            inserts.push_back({float(rd16(pos + 2)), float(rd16(pos + 4)), float(rd16(pos + 6))});
            pos += 8;
        }
    }

    pos += size_t(nNorms) * 12 + 2 + size_t(nNorms) * 2;
    if (pos + size_t(nPts) * 8 > data.size()) return false;

    part.isTurret = isTurret;
    part.spinAxis = spinAxis;
    part.pivot = attachOffset;
    part.verts.reserve(size_t(nPts));
    for (int i = 0; i < nPts; ++i) {
        float x = float(rd16(pos + 0));
        float y = float(rd16(pos + 2));
        float z = float(rd16(pos + 4));
        uint16_t rawIns = rdu16(pos + 6);
        // Handle both standard insert index (1..nIns-1) and flag-tagged barrel inserts like 0x0252 in m1a1_t.3dz
        size_t insIdx = 0;
        if (rawIns >= 1 && size_t(rawIns) <= inserts.size()) {
            insIdx = rawIns;
        } else if (rawIns > 255) {
            size_t hi = (rawIns >> 8) & 0xFFu;
            if (hi >= 1 && hi <= inserts.size()) insIdx = hi;
        }
        if (insIdx >= 1) {
            x += inserts[insIdx - 1].dx;
            y += inserts[insIdx - 1].dy;
            z += inserts[insIdx - 1].dz;
        }
        part.verts.push_back({x + attachOffset.x, y + attachOffset.y, z + attachOffset.z});
        pos += 8;
    }

    std::vector<uint16_t> elemOffs;
    elemOffs.reserve(size_t(nNorms));
    for (int i = 0; i < nNorms && pos + 2 <= data.size(); ++i) {
        elemOffs.push_back(rdu16(pos));
        pos += 2;
    }

    std::vector<uint8_t> seen(data.size(), 0);
    for (uint16_t startOff : elemOffs) {
        if (startOff >= data.size() || seen[startOff]) continue;
        seen[startOff] = 1;
        size_t ep = startOff;
        while (ep < data.size()) {
            uint8_t b = data[ep];
            if (b == 0xFF) break;
            if (b & 0x80) {
                if (ep + 2 >= data.size()) break;
                ep += 2;
            }
            uint8_t op = data[ep++] & 0x7F;
            if (op == 0) {
                ep += 2;
            } else if (op == 1) {
                ep += 3;
            } else if (op == 2) {
                // Sub-object attach point: (slot_id, vertex_index)
                if (ep + 2 > data.size()) break;
                uint8_t slot = data[ep];
                uint8_t vidx = data[ep + 1];
                if (vidx < part.verts.size()) {
                    bool exists = false;
                    for (auto& ap : part.attachPoints) {
                        if (ap.slot == slot) { ap.pos = part.verts[vidx]; exists = true; break; }
                    }
                    if (!exists) part.attachPoints.push_back({slot, part.verts[vidx]});
                }
                ep += 2;
            } else if (op == 3 || op == 4 || op == 5 || op == 6) {
                if (ep >= data.size()) break;
                uint8_t cnt = data[ep++];
                std::vector<uint16_t> idxs;
                std::vector<float> us, vs;
                uint8_t col = 0;
                bool ok = true;
                if (op == 3) {
                    if (ep + cnt + 1 > data.size()) break;
                    for (uint8_t k = 0; k < cnt; ++k) idxs.push_back(data[ep + k]);
                    col = data[ep + cnt];
                    ep += cnt + 1;
                } else if (op == 4) {
                    if (ep + cnt * 2 > data.size()) break;
                    for (uint8_t k = 0; k < cnt; ++k) idxs.push_back(data[ep + k * 2]);
                    ep += cnt * 2;
                } else {
                    if (ep + cnt * 3 + 2 > data.size()) break;
                    for (uint8_t k = 0; k < cnt; ++k) {
                        idxs.push_back(data[ep + k * 3]);
                        us.push_back((float(data[ep + k * 3 + 1]) + 0.5f) / 256.0f);
                        vs.push_back((float(data[ep + k * 3 + 2]) + 0.5f) / 256.0f);
                    }
                    ep += cnt * 3 + 2;
                }
                for (uint16_t vi : idxs) if (vi >= uint16_t(nPts)) { ok = false; break; }
                if (ok && idxs.size() >= 3) {
                    bool isTex = (op == 5 || op == 6);
                    bool isCut = (op == 6);
                    if (idxs.size() <= 4) {
                        Face3dz f;
                        f.count = static_cast<uint8_t>(idxs.size());
                        for (size_t k = 0; k < idxs.size(); ++k) {
                            f.idx[k] = idxs[k];
                            if (isTex) { f.u[k] = us[k]; f.v[k] = vs[k]; }
                        }
                        f.colorIndex = col;
                        f.textured = isTex;
                        f.alphaCutout = isCut;
                        part.faces.push_back(f);
                    } else {
                        for (size_t k = 1; k + 1 < idxs.size(); ++k) {
                            Face3dz f;
                            f.count = 3;
                            f.idx[0] = idxs[0]; f.idx[1] = idxs[k]; f.idx[2] = idxs[k + 1];
                            if (isTex) {
                                f.u[0] = us[0]; f.u[1] = us[k]; f.u[2] = us[k + 1];
                                f.v[0] = vs[0]; f.v[1] = vs[k]; f.v[2] = vs[k + 1];
                            }
                            f.colorIndex = col;
                            f.textured = isTex;
                            f.alphaCutout = isCut;
                            part.faces.push_back(f);
                        }
                    }
                }
            } else {
                break;
            }
        }
    }
    return !part.verts.empty() && !part.faces.empty();
}

// Armor zone (0..2 = Hull Front/Side/Rear, 3..5 = Turret Front/Side/Rear, 6 = Top)
struct ArmorZone {
    int32_t ke = 0, ce = 0, he = 0;
    int32_t keDefeatPct = 0;
    int32_t eraCePct = 0;
    int32_t eraTandemPct = 0;
    uint32_t subsysMask = 0;
};

struct ArmorProfile {
    int32_t id = 0;
    std::array<ArmorZone, 7> zones{};
    bool hasEra() const {
        for (const auto& z : zones) if (z.eraCePct > 0 || z.eraTandemPct > 0) return true;
        return false;
    }
    int maxEraCe() const {
        int m = 0;
        for (const auto& z : zones) m = std::max(m, int(z.eraCePct));
        return m;
    }
    int maxKeDefeat() const {
        int m = 0;
        for (const auto& z : zones) m = std::max(m, int(z.keDefeatPct));
        return m;
    }
};

enum WeaponGroup {
    WepTankShell = 0,
    WepAutocannon = 1,
    WepAtgmRocket = 2,
    WepSam = 3,
    WepArtyAir = 4,
};

struct WeaponEntry {
    unsigned id = 0;
    int32_t minRangeM = 0;
    int32_t maxRangeM = 0;
    int32_t keClose = 0;
    int32_t keFar = 0;
    int32_t cePen = 0;
    int32_t blast = 0;
    int32_t blastRadiusM = 0;
    int32_t velocityMs = 0;
    int32_t guidance = 0;
    int32_t attackProfile = 0;
    bool tandem = false;
    std::string name;
    bool usedBlue = false;
    bool usedRed = false;

    WeaponGroup group() const {
        if (name.find("SA1") != std::string::npos || name.find("FIM-92") != std::string::npos) return WepSam;
        if (name.find("120mm") != std::string::npos || name.find("125mm") != std::string::npos ||
            name.find("100mm") != std::string::npos || name.find("73mm") != std::string::npos) return WepTankShell;
        if (name.find("155mm") != std::string::npos || name.find("81mm") != std::string::npos ||
            name.find("5in") != std::string::npos || name.find("ROCKEYE") != std::string::npos ||
            name.find("AGM-65") != std::string::npos) return WepArtyAir;
        if (guidance > 0 || name.find("AT4") != std::string::npos || name.find("RPG") != std::string::npos ||
            name.find("ROCKET") != std::string::npos) return WepAtgmRocket;
        return WepAutocannon;
    }
    const char* groupLabel() const {
        switch (group()) {
            case WepTankShell:  return "Tank Gun";
            case WepAutocannon: return "Autocannon / MG";
            case WepAtgmRocket: return "ATGM / Rocket";
            case WepSam:        return "Air Defense SAM";
            default:            return "Artillery / Air Ord.";
        }
    }
    const char* guidanceLabel() const {
        switch (guidance) {
            case 1: return "Wire / SACLOS";
            case 2: return "IR / Fire & Forget";
            case 3: return "Laser Guided";
            case 4: return "Radar Guided";
            case 5: return "Electro-Optical";
            default: return "Ballistic / Direct";
        }
    }
    const char* profileLabel() const {
        if (attackProfile == 1) return "Top-Attack / Airburst";
        if (attackProfile == 2) return (group() == WepArtyAir) ? "Indirect / Lofted" : "Top-Attack (Lofted)";
        return "Direct Fire";
    }
    const char* warheadLabel() const {
        if (keClose > 0 && cePen == 0) {
            if (name.find("APFSDS") != std::string::npos) return "Kinetic Sabot (APFSDS)";
            if (name.find("APDS") != std::string::npos) return "Kinetic Sabot (APDS)";
            return "Kinetic Armor-Piercing";
        }
        if (cePen == 0 && blast > 0) return "Smoke / Obscurant";
        if (tandem) return "Tandem Shaped Charge (HEAT)";
        if (attackProfile != 0 && cePen >= 150) return "Top-Attack Shaped Charge";
        if (cePen >= 200) return "Shaped Charge (HEAT)";
        return "High-Explosive / Frag";
    }
};

enum Domain { Ground = 1, Rotary = 9, Fixed = 14 };

struct LoadoutSlot {
    unsigned weaponId = 0;
    int32_t ammo = 0;
    bool aux = false;
};

struct SubPartRef {
    uint8_t slot = 0;
    std::string file;
};

struct Entry {
    unsigned id = 0, kind = 0, mph = 0, armorClass = 0, role = 0, brewupPct = 50;
    bool blue = false;
    bool variant = false;
    std::string name;
    std::string hull3dz;
    std::string turret3dz;
    std::vector<SubPartRef> subParts;
    std::vector<LoadoutSlot> loadout;

    const char* category() const {
        return kind == Ground ? "Ground" : kind == Rotary ? "Rotorcraft" : "Fixed wing";
    }
    int groundSubGroup() const {
        if (role == 1) return 1;
        if (role == 6) return 2;
        if (role == 11) return 3;
        if (role == 16 || role == 26) return 4;
        if (role == 31 || role == 56 || role == 61 || role == 66) return 5;
        if (role == 41 || role == 46) return 6;
        return 7;
    }
    int airSubGroup() const {
        if (kind == Fixed) return 3;
        if (role == 71) return 1;
        return 2;
    }
    const char* roleLabel() const {
        if (kind == Fixed) return role == 91 ? "Reconnaissance UAV" : "Close Air Support";
        if (kind == Rotary) {
            if (role == 71) return "Attack Helicopter";
            if (role == 76) return "Armed Recon Helicopter";
            return "Transport / Utility Helo";
        }
        switch (role) {
            case 1:  return "Main Battle Tank";
            case 6:  return "Infantry Fighting Vehicle";
            case 11: return "Armored Personnel Carrier";
            case 16: return "Scout / Light Gun Truck";
            case 26: return "Anti-Tank Missile Carrier";
            case 31: return "Mobile Air Defense";
            case 36: return "Command Post (TOC)";
            case 41: return "Self-Propelled Artillery";
            case 46: return "Rocket Artillery / TEL";
            case 51: return "Logistics / Supply";
            case 56: return "Fixed SAM Site";
            case 61: return "Early Warning Radar";
            case 66: return "Anti-Aircraft Artillery";
            default: return "Ground Vehicle";
        }
    }
};

struct GameDb {
    std::vector<Entry> roster;
    std::vector<WeaponEntry> weapons;
    std::vector<ArmorProfile> armor;
    CatIndex cat3dz;
    CatIndex catM1;

    bool valid() const { return !roster.empty() && !weapons.empty() && !armor.empty(); }

    const WeaponEntry* findWeapon(unsigned id) const {
        return id < weapons.size() ? &weapons[id] : nullptr;
    }
    const ArmorProfile* findArmor(unsigned ac) const {
        return ac < armor.size() ? &armor[ac] : nullptr;
    }

    PcxTexture256 loadVehicleTexture(const std::string& texName) const {
        if (texName.empty() || catM1.entries.empty()) return {};
        static const char* prefixes[] = {"vpics\\", "pics\\", "dpics\\", ""};
        for (const char* pref : prefixes) {
            Bytes pcx = catM1.readEntry(std::string(pref) + texName);
            if (!pcx.empty()) {
                PcxTexture256 t = DecodeVehiclePcx(pcx);
                if (t.valid()) return t;
            }
        }
        return {};
    }

    Mesh3dz loadUnitMesh(const Entry& e) const {
        Mesh3dz m;
        if (cat3dz.entries.empty() || e.hull3dz.empty()) return m;

        auto addPart = [&](const std::string& fn, bool isTurret, uint8_t spinAxis, Vec3f offset) -> bool {
            if (fn.empty()) return false;
            Bytes blob = cat3dz.readEntry("3dz\\" + fn);
            if (blob.empty()) return false;
            MeshPart3dz part;
            if (!Parse3dzPart(blob, part, isTurret, spinAxis, offset)) return false;
            part.texture = loadVehicleTexture(part.textureName);
            if (part.texture.valid()) m.hasTextures = true;
            m.totalPolys += int(part.faces.size());
            m.parts.push_back(std::move(part));
            return true;
        };

        if (!addPart(e.hull3dz, false, 0, {0, 0, 0})) return m;
        const auto hullAttach = m.parts[0].attachPoints;
        auto findAttach = [&](uint8_t slot, Vec3f& outPos) -> bool {
            for (const auto& ap : hullAttach) {
                if (ap.slot == slot) { outPos = ap.pos; return true; }
            }
            return false;
        };

        if (e.kind == Ground && !e.turret3dz.empty()) {
            Vec3f att{};
            if (!findAttach(1, att)) {
                // Fallback only if hull has no op=2 attach point
                std::vector<float> ys;
                for (const auto& v : m.parts[0].verts) ys.push_back(v.y);
                if (!ys.empty()) {
                    std::sort(ys.begin(), ys.end());
                    att = {0.0f, ys[(ys.size() * 4) / 5], 0.0f};
                }
            }
            addPart(e.turret3dz, true, 0, att);
        } else if (e.kind != Ground) {
            for (const auto& sp : e.subParts) {
                Vec3f att{};
                if (!findAttach(sp.slot, att)) continue;
                std::string lo = sp.file;
                for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                uint8_t spin = 0;
                if (lo.find("_r") != std::string::npos) {
                    // Main rotors sit near Z~0 (spin around Y); tail rotors sit far aft on tail boom (spin around X)
                    spin = (std::fabs(att.z) > 600.0f) ? 2 : 1;
                }
                bool isGun = lo.find("_g") != std::string::npos;
                addPart(sp.file, isGun, spin, att);
            }
        }

        // Compute bounding sphere across all parts (weight bounding box slightly toward hull)
        bool first = true;
        Vec3f lo{}, hi{};
        for (const auto& p : m.parts) {
            for (const auto& v : p.verts) {
                if (first) { lo = hi = v; first = false; }
                else {
                    lo.x = std::min(lo.x, v.x); hi.x = std::max(hi.x, v.x);
                    lo.y = std::min(lo.y, v.y); hi.y = std::max(hi.y, v.y);
                    lo.z = std::min(lo.z, v.z); hi.z = std::max(hi.z, v.z);
                }
            }
        }
        if (!first) {
            m.center = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
            float r2 = 1.0f;
            for (const auto& p : m.parts) {
                for (const auto& v : p.verts) {
                    float dx = v.x - m.center.x, dy = v.y - m.center.y, dz = v.z - m.center.z;
                    r2 = std::max(r2, dx * dx + dy * dy + dz * dz);
                }
            }
            m.radius = std::sqrt(r2);
        }
        return m;
    }
};

// Read unit, armor, weapon, and model tables directly from the owned retail M1TP2.exe v1.2.
inline GameDb LoadGameDb(const std::string& dir) {
    GameDb db;
    Bytes b = Read(dir + "\\M1TP2.exe", 8 * 1024 * 1024);
    if (b.size() < 64 || Word(b, 0) != 0x5a4d) return db;
    size_t pe = Dword(b, 60);
    if (pe > b.size() - 64 || Dword(b, pe) != 0x4550 || Word(b, pe + 24) != 0x10b) return db;
    size_t sections = pe + 24 + Word(b, pe + 20), count = Word(b, pe + 6);
    if (sections > b.size() || count > 96 || count > (b.size() - sections) / 40) return db;
    const auto base = Dword(b, pe + 52);

    auto offset = [&](uint32_t addr, unsigned len) -> size_t {
        if (addr < base) return 0;
        for (size_t i = 0; i < count; ++i) {
            size_t s = sections + i * 40;
            uint32_t start = Dword(b, s + 12), size = Dword(b, s + 16);
            if (addr - base < start || size < len || addr - base - start > size - len) continue;
            uint64_t pos = uint64_t(Dword(b, s + 20)) + (addr - base - start);
            if (pos + len <= b.size()) return size_t(pos);
        }
        return 0;
    };

    auto readStr = [&](uint32_t va, bool allowNewline) -> std::string {
        size_t o = offset(va, 1);
        if (!o) return {};
        std::string s;
        for (size_t n = 0; n < 40 && o + n < b.size(); ++n) {
            unsigned char ch = b[o + n];
            if (ch == 0) break;
            if (ch == '\n' && allowNewline) {
                if (!s.empty()) s.push_back(' ');
                continue;
            }
            if (ch < 32 || ch >= 127) return {};
            s.push_back(static_cast<char>(ch));
        }
        while (!s.empty() && s.front() == ' ') s.erase(s.begin());
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    };

    // 1. ArmorTable[30] at 0x4696C8
    size_t armorOff = offset(0x4696C8, 30 * 200);
    if (!armorOff) return db;
    db.armor.reserve(30);
    for (unsigned ac = 0; ac < 30; ++ac) {
        size_t row = armorOff + size_t(ac) * 200;
        if (Dword(b, row) != ac) { db.armor.clear(); return db; }
        ArmorProfile prof;
        prof.id = int32_t(ac);
        for (int z = 0; z < 7; ++z) {
            size_t zo = row + 4 + size_t(z) * 28;
            ArmorZone& az = prof.zones[size_t(z)];
            az.ke = SDword(b, zo + 0);
            az.ce = SDword(b, zo + 4);
            az.he = SDword(b, zo + 8);
            az.keDefeatPct = SDword(b, zo + 12);
            az.eraCePct = SDword(b, zo + 16);
            az.eraTandemPct = SDword(b, zo + 20);
            az.subsysMask = Dword(b, zo + 24);
        }
        db.armor.push_back(prof);
    }

    // 2. WeaponTable[69] at 0x46AE38
    size_t wepOff = offset(0x46AE38, 69 * 112);
    if (!wepOff) { db.armor.clear(); return db; }
    db.weapons.reserve(69);
    for (unsigned wid = 0; wid < 69; ++wid) {
        size_t row = wepOff + size_t(wid) * 112;
        if (Dword(b, row) != wid) { db.armor.clear(); db.weapons.clear(); return db; }
        WeaponEntry w;
        w.id = wid;
        w.minRangeM = SDword(b, row + 4) / 256;
        w.maxRangeM = SDword(b, row + 8) / 256;
        w.keClose = SDword(b, row + 12);
        w.keFar = SDword(b, row + 16);
        w.cePen = SDword(b, row + 20);
        w.blast = SDword(b, row + 24);
        w.blastRadiusM = SDword(b, row + 28) / 256;
        w.velocityMs = SDword(b, row + 36) / 256;
        w.guidance = SDword(b, row + 40);
        w.attackProfile = SDword(b, row + 44);
        w.tandem = SDword(b, row + 48) != 0;
        w.name = readStr(Dword(b, row + 100), true);
        if (w.name.empty()) { db.armor.clear(); db.weapons.clear(); return db; }
        db.weapons.push_back(std::move(w));
    }

    // 3. UnitTypeTable[94] at 0x479A08
    size_t row = offset(0x479A08, 94 * 128);
    if (!row) { db.armor.clear(); db.weapons.clear(); return db; }
    for (unsigned id = 0; id < 94; ++id, row += 128) {
        if (Dword(b, row) != id) { db.roster.clear(); return db; }
        unsigned kind = Dword(b, row + 4);
        unsigned side = Dword(b, row + 64) & 0xc000u;
        if (kind == 13) {
            if (side == 0x8000u || side == 0x4000u) {
                bool isBlue = (side == 0x8000u);
                for (int slot = 0; slot < 6; ++slot) {
                    int32_t wid = SDword(b, row + 12 + size_t(slot) * 4);
                    if (wid >= 0 && wid < int32_t(db.weapons.size())) {
                        if (isBlue) db.weapons[size_t(wid)].usedBlue = true;
                        else        db.weapons[size_t(wid)].usedRed  = true;
                    }
                }
            }
            continue;
        }
        if ((kind != Ground && kind != Rotary && kind != Fixed) || (side != 0x8000u && side != 0x4000u)) {
            db.roster.clear();
            return db;
        }
        std::string name = readStr(Dword(b, row + 120), false);
        uint32_t speed = Dword(b, row + 72);
        if (name.empty() || speed > 114u * 1000u || speed % 114u) {
            db.roster.clear();
            return db;
        }

        Entry e;
        e.id = id;
        e.kind = kind;
        e.armorClass = Dword(b, row + 8);
        e.mph = speed / 114u;
        e.blue = (side == 0x8000u);
        e.variant = (id >= 80);
        e.brewupPct = std::clamp<unsigned>(Dword(b, row + 108), 1u, 100u);
        e.role = Dword(b, row + 116);
        e.name = std::move(name);

        for (int slot = 0; slot < 6; ++slot) {
            int32_t wid = SDword(b, row + 12 + size_t(slot) * 4);
            int32_t ammo = SDword(b, row + 36 + size_t(slot) * 4);
            if (wid >= 0 && wid < int32_t(db.weapons.size())) {
                e.loadout.push_back({static_cast<unsigned>(wid), ammo, false});
                if (!e.variant) {
                    if (e.blue) db.weapons[size_t(wid)].usedBlue = true;
                    else db.weapons[size_t(wid)].usedRed = true;
                }
            }
        }
        int32_t auxWep = SDword(b, row + 60);
        if (auxWep >= 0 && auxWep < int32_t(db.weapons.size())) {
            bool dup = false;
            for (const auto& ls : e.loadout) if (ls.weaponId == static_cast<unsigned>(auxWep)) { dup = true; break; }
            if (!dup) {
                e.loadout.push_back({static_cast<unsigned>(auxWep), 0, true});
                if (!e.variant) {
                    if (e.blue) db.weapons[size_t(auxWep)].usedBlue = true;
                    else db.weapons[size_t(auxWep)].usedRed = true;
                }
            }
        }

        // Model table at 0x4EADF0 + modelId * 0x38
        uint32_t mid = Dword(b, row + 84);
        size_t mOff = offset(0x4EADF0 + mid * 0x38u, 0x38);
        if (mOff) {
            uint32_t arrVa = Dword(b, mOff);
            size_t arrOff = offset(arrVa, 32);
            if (arrOff) {
                auto is3dz = [](const std::string& s) {
                    if (s.size() < 5) return false;
                    std::string tail = s.substr(s.size() - 4);
                    for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    return tail == ".3dz";
                };
                std::string s0 = readStr(Dword(b, arrOff + 0), false);
                if (is3dz(s0)) e.hull3dz = s0;
                if (e.kind == Ground) {
                    uint32_t p1 = Dword(b, arrOff + 4);
                    uint32_t p2 = Dword(b, arrOff + 8);
                    std::string t = p1 ? readStr(p1, false) : (p2 ? readStr(p2, false) : std::string{});
                    if (is3dz(t)) e.turret3dz = t;
                } else {
                    // Aircraft sub-parts at ptrs[1..7] map 1:1 to op=2 slots 1..7 (stop at first NULL)
                    for (uint8_t k = 1; k <= 7; ++k) {
                        uint32_t pk = Dword(b, arrOff + size_t(k) * 4);
                        if (!pk) break;
                        std::string sk = readStr(pk, false);
                        if (!is3dz(sk)) break;
                        e.subParts.push_back({k, sk});
                    }
                }
            }
        }

        db.roster.push_back(std::move(e));
    }

    // Index 3dz.cat and m1.cat (header only, instant startup)
    db.cat3dz.open(dir + "\\Game\\3dz.cat");
    db.catM1.open(dir + "\\Game\\m1.cat");
    return db;
}

// Match an entire sha256sum record, including the exact release file name.
inline std::string Checksum(const std::string& sums, const std::string& file) {
    std::string result;
    for (size_t pos = 0; pos < sums.size();) {
        size_t end = sums.find('\n', pos);
        auto line = sums.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() == 66 + file.size() && line.compare(66, std::string::npos, file) == 0 &&
            line[64] == ' ' && (line[65] == ' ' || line[65] == '*')) {
            if (!result.empty() || line.find_first_not_of("0123456789abcdefABCDEF") != 64) return {};
            result = line.substr(0, 64);
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return result;
}
} // namespace launcher
