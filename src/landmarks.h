#pragma once
// Shared named major cities & strategic landmarks loader (World\<Theater>\landmarks.txt).
// Pipe-delimited format written by tools/map_studio.py and read by both campaign_map.cpp
// and campaign_director.cpp:
//   # tier|kind|gx|gz|name|bonus
//   tier: 1 = Notable Landmark, 2 = Key City / Hub, 3 = Major City
//   kind: city, crossing, airbase, sam, depot, industrial, ridge, monument
//   gx, gz: world grid coordinates in 100m units (0..1920)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace m1::landmarks {

struct Landmark {
    int  tier = 1;           // 1=Landmark, 2=Key City/Hub, 3=Major City
    char kind[16] = {};      // city, crossing, airbase, sam, depot, industrial, ridge, monument
    int  gx = 0;             // 0..1920 (100m units)
    int  gz = 0;             // 0..1920 (100m units)
    char name[48] = {};
    char bonus[112] = {};
};

inline void trimInPlace(std::string& s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i > 0) s.erase(0, i);
}

inline std::vector<Landmark> loadFile(const std::string& path) {
    std::vector<Landmark> out;
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return out;
    char buf[384];
    while (std::fgets(buf, sizeof buf, f)) {
        std::string line(buf);
        trimInPlace(line);
        if (line.empty() || line[0] == '#') continue;
        // Split on '|' into up to 6 fields.
        std::string flds[6];
        int count = 0;
        size_t start = 0;
        while (count < 6) {
            size_t sep = line.find('|', start);
            if (sep == std::string::npos) {
                flds[count++] = line.substr(start);
                break;
            }
            flds[count++] = line.substr(start, sep - start);
            start = sep + 1;
        }
        if (count < 5) continue;
        Landmark lm{};
        lm.tier = std::clamp(std::atoi(flds[0].c_str()), 1, 3);
        trimInPlace(flds[1]);
        std::snprintf(lm.kind, sizeof lm.kind, "%s", flds[1].c_str());
        lm.gx = std::atoi(flds[2].c_str());
        lm.gz = std::atoi(flds[3].c_str());
        if (lm.gx < 0 || lm.gz < 0 || lm.gx > 1920 || lm.gz > 1920) continue;
        trimInPlace(flds[4]);
        if (flds[4].empty()) continue;
        std::snprintf(lm.name, sizeof lm.name, "%s", flds[4].c_str());
        if (count >= 6) {
            trimInPlace(flds[5]);
            // The game font has no long dash and shows a question mark.
            for (size_t at; (at = flds[5].find(" \xe2\x80\x94")) != std::string::npos;) flds[5].replace(at, 4, ",");
            std::snprintf(lm.bonus, sizeof lm.bonus, "%s", flds[5].c_str());
        }
        out.push_back(lm);
        if (out.size() >= 256) break;
    }
    std::fclose(f);
    return out;
}

// Find the highest-stakes landmark inside/near the active battle box around (gx, gz).
// Prefers higher tier (Major City > Key Hub > Landmark), breaking ties by closeness.
inline const Landmark* findNearest(const std::vector<Landmark>& list, int gx, int gz,
                                   int maxDistGrid = 65, float* outDistKm = nullptr) {
    const Landmark* best = nullptr;
    int bestTier = 0;
    float bestDist = 1e9f;
    for (const auto& lm : list) {
        float d = std::hypot(float(lm.gx - gx), float(lm.gz - gz));
        if (d > float(maxDistGrid)) continue;
        if (lm.tier > bestTier || (lm.tier == bestTier && d < bestDist)) {
            best = &lm;
            bestTier = lm.tier;
            bestDist = d;
        }
    }
    if (best && outDistKm) *outDistKm = bestDist * 0.1f;
    return best;
}

inline const char* tierBadge(int tier) {
    if (tier >= 3) return "MAJOR CITY";
    if (tier == 2) return "KEY LANDMARK";
    return "LANDMARK";
}

} // namespace m1::landmarks
