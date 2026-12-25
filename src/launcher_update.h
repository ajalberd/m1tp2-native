#pragma once
// Release numbers and the GitHub release list, for the launcher's updater.
#include <array>
#include <climits>
#include <cstdlib>
#include <string>

namespace launcher {

// "v2.0.3" or "2.0.3-rc.1" as {major, minor, patch, candidate}. A final release ranks above its candidates.
// Anything else is not one of our releases and returns false.
inline bool ParseVersion(const std::string& tag, std::array<int, 4>& v) {
    const char* p = tag.c_str();
    if (*p == 'v') ++p;
    auto number = [&](int& n) {
        const char* start = p;
        for (n = 0; *p >= '0' && *p <= '9' && p - start < 5; ++p) n = n * 10 + (*p - '0');
        return p != start;
    };
    for (int i = 0; i < 3; ++i)
        if ((i && *p++ != '.') || !number(v[i])) return false;
    v[3] = INT_MAX;
    if (!*p) return true;
    for (const char* rc = "-rc."; *rc; ++rc)
        if (*p++ != *rc) return false;
    return number(v[3]) && !*p;
}

inline bool IsNewerVersion(const std::string& a, const std::string& b) {
    std::array<int, 4> va, vb;
    return ParseVersion(a, va) && ParseVersion(b, vb) && va > vb;
}

inline bool ExtractJsonStringField(const std::string& json, const std::string& key, size_t startPos,
                                   std::string& outVal, size_t* outNextPos = nullptr) {
    std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat, startPos);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return false;
    ++pos;
    std::string val;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) ++pos;
        val.push_back(json[pos++]);
    }
    outVal = val;
    if (outNextPos) *outNextPos = (pos < json.size()) ? (pos + 1) : pos;
    return true;
}

struct Release {
    std::string tag, pageUrl, setupUrl, setupName, sumsUrl;
};

// The highest version in GitHub's answer, which is one release or a list of them. Empty tag: none found.
inline Release NewestRelease(const std::string& json, const std::string& releasesUrl) {
    Release best;
    size_t from = std::string::npos, to = 0;
    std::string tag, url;
    for (size_t pos = 0; ExtractJsonStringField(json, "tag_name", pos, tag, &pos);) {
        std::array<int, 4> v;
        if (!ParseVersion(tag, v) || tag[0] != 'v' || (!best.tag.empty() && !IsNewerVersion(tag, best.tag))) continue;
        best.tag = tag;
        from = pos;
        to = json.find("\"tag_name\"", pos);
    }
    if (best.tag.empty()) return best;
    const std::string prefix = releasesUrl + "download/" + best.tag + "/";
    best.pageUrl = releasesUrl + "tag/" + best.tag;
    best.setupName = "M1TP2-Native-Setup-" + best.tag + ".exe";
    while (ExtractJsonStringField(json, "browser_download_url", from, url, &from) && from <= to) {
        if (url == prefix + best.setupName) best.setupUrl = url;
        if (url == prefix + "SHA256SUMS.txt") best.sumsUrl = url;
    }
    return best;
}

} // namespace launcher
