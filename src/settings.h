#pragma once
// The settings a player can change, read and written in one place for the game and the launcher.
// Everything else in Config is fixed in v2.0: missions, spotting and balance are built around it.
#include "campaign_styles.h"
#include "loadout.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace m1::settings {

inline void assign(std::string& to, const char* v) { to = v; }
template <size_t N> void assign(char (&to)[N], const char* v) { std::snprintf(to, N, "%s", v); }
inline const char* text(const std::string& s) { return s.c_str(); }
inline const char* text(const char* s) { return s; }

// Splits "Key = value". The value may be empty.
inline bool split(const char* line, char (&key)[128], char (&val)[128]) {
    key[0] = val[0] = 0;
    if (line[0] == '#' || line[0] == ';' ||
        std::sscanf(line, " %127[^= \t\r\n] = %127[^\r\n]", key, val) < 1) return false;
    for (size_t n = std::strlen(val); n && (val[n - 1] == ' ' || val[n - 1] == '\t');) val[--n] = 0;
    return true;
}

// Bump when settings from an older release no longer fit. The file is then replaced with defaults.
inline constexpr int kVersion = 2;

inline bool current(FILE* f) {
    char line[256], key[128], val[128];
    bool ok = false;
    while (!ok && std::fgets(line, sizeof line, f))
        ok = split(line, key, val) && _stricmp(key, "SettingsVersion") == 0 && std::atoi(val) >= kVersion;
    std::rewind(f);
    return ok;
}

template <class C> void read(C& c, const char* key, const char* val) {
    auto is = [&](const char* name) { return _stricmp(key, name) == 0; };
    if (is("NetPlayerName"))  { assign(c.netPlayerName, val); return; }
    if (is("NetJoinAddress")) { assign(c.netJoinAddress, val); return; }
    if (!val[0]) return;
    auto on     = [&](const char* name, bool& v) { if (is(name)) v = std::atoi(val) != 0; };
    auto number = [&](const char* name, int& v, int lo, int hi) { if (is(name)) v = std::clamp(std::atoi(val), lo, hi); };
    auto real   = [&](const char* name, float& v, float lo, float hi) {
        if (is(name)) v = std::clamp(static_cast<float>(std::atof(val)), lo, hi);
    };
    number("WindowWidth", c.windowWidth, 0, 7680);
    number("WindowHeight", c.windowHeight, 0, 4320);
    on("Fullscreen", c.fullscreen);
    on("VSync", c.vsync);
    number("MSAA", c.msaaSamples, 0, 8);
    on("LightGraphics", c.lightGraphics);
    on("LinearFilter2D", c.linearFilter2D);
    real("Gamma", c.gamma, .7f, 1.6f);
    on("ShowStatsHud", c.showStatsHud);
    on("SkipIntro", c.skipIntro);
    on("ShowLauncherOnStartup", c.showLauncherOnStartup);
    on("CheckForUpdates", c.checkForUpdates);
    on("ReleaseCandidates", c.releaseCandidates);
    on("EnableMods", c.enableMods);
    if (is("CampaignMode")) c.campaignMode = std::atoi(val) ? 2 : 0; // 1 was Enhanced
    number("CampaignStyle", c.campaignStyle, 0, campaign_ui::StyleCount - 1);
    number("CampaignZoom", c.campaignZoom, 80, 150);
    if (loadout::Load load; is("AmmoLoad") && loadout::parse(val, load)) std::copy_n(load.n, 4, c.ammoLoad);
    if (is("GunnerMouseMode")) c.gunnerMouseMode = std::atoi(val) == 1; // 2 was the 1998 stick
    real("GunnerMouseSens", c.gunnerMouseSens, .25f, 3.f);
    on("LockMouse", c.lockMouse);
    number("TurretHandle", c.turretHandle, 0, 1005);
    on("AudioMute", c.audioMute);
    real("AudioMasterVol", c.audioMasterVol, 0.f, 1.f);
    real("AudioMusicVol", c.audioMusicVol, 0.f, 1.f);
    real("AudioSfxVol", c.audioSfxVol, 0.f, 1.f);
    real("AudioEngineVol", c.audioEngineVol, 0.f, 1.f);
    real("AudioVoiceVol", c.audioVoiceVol, 0.f, 1.f);
    on("CommanderGun", c.commanderGun);
    on("CommanderVoice", c.commanderVoice);
    number("MuteCrewOutside", c.muteCrewOutside, 0, 2);
    on("RadioSubtitles", c.radioSubtitles);
    on("DisableJoystick", c.disableJoystick);
    if (is("JoyDeviceName")) assign(c.joyDeviceName, val);
    number("JoyAxisX", c.joyAxisX, -1, 15);
    number("JoyAxisY", c.joyAxisY, -1, 15);
    number("JoyAxisZ", c.joyAxisZ, -1, 15);
    number("JoyAxisR", c.joyAxisR, -1, 15);
    on("JoyInvertX", c.joyInvertX);
    on("JoyInvertY", c.joyInvertY);
    on("JoyInvertZ", c.joyInvertZ);
    on("JoyInvertR", c.joyInvertR);
    real("JoyDeadzone", c.joyDeadzone, 0.f, .4f);
    number("JoyBtn1", c.joyBtn1, -1, 31);
    number("JoyBtn2", c.joyBtn2, -1, 31);
    number("JoyBtn3", c.joyBtn3, -1, 31);
    number("JoyBtn4", c.joyBtn4, -1, 31);
    number("NetPort", c.netPort, 1024, 65535);
    on("LanPlayerTags", c.lanPlayerTags);
}

template <class C> void write(FILE* f, const C& c) {
    auto num  = [&](const char* name, int v) { std::fprintf(f, "%s = %d\n", name, v); };
    auto real = [&](const char* name, float v) { std::fprintf(f, "%s = %.2f\n", name, v); };
    auto str  = [&](const char* name, const char* v) { std::fprintf(f, "%s = %s\n", name, v); };
    auto note = [&](const char* s) { std::fprintf(f, "# %s\n", s); };
    note("M1 Tank Platoon II settings. Change them in the launcher or with F12 in the game.");
    note("A file without this version is replaced with the defaults.");
    num("SettingsVersion", kVersion);
    note("Display. Window size 0 = the whole screen. MSAA: 0, 2, 4, 8. LightGraphics: 1 = no shadows, for slow PCs.");
    num("WindowWidth", c.windowWidth);
    num("WindowHeight", c.windowHeight);
    num("Fullscreen", c.fullscreen);
    num("VSync", c.vsync);
    num("MSAA", c.msaaSamples);
    num("LightGraphics", c.lightGraphics);
    num("LinearFilter2D", c.linearFilter2D);
    real("Gamma", c.gamma);
    num("ShowStatsHud", c.showStatsHud);
    note("Sound, 0 to 1");
    num("AudioMute", c.audioMute);
    real("AudioMasterVol", c.audioMasterVol);
    real("AudioMusicVol", c.audioMusicVol);
    real("AudioSfxVol", c.audioSfxVol);
    real("AudioEngineVol", c.audioEngineVol);
    real("AudioVoiceVol", c.audioVoiceVol);
    num("CommanderVoice", c.commanderVoice);
    num("MuteCrewOutside", c.muteCrewOutside);
    num("RadioSubtitles", c.radioSubtitles);
    note("Controls. GunnerMouseMode: 0 = smooth stick, 1 = direct mouse. LockMouse: 1 = the mouse cannot leave the game while aiming");
    num("GunnerMouseMode", c.gunnerMouseMode);
    real("GunnerMouseSens", c.gunnerMouseSens);
    num("LockMouse", c.lockMouse);
    note("TurretHandle: turns the turret to where you look in the hatch view. 1002 = middle mouse button, 1004 and 1005 = side buttons, 0 = none, others are SDL key codes");
    num("TurretHandle", c.turretHandle);
    num("CommanderGun", c.commanderGun);
    num("DisableJoystick", c.disableJoystick);
    str("JoyDeviceName", text(c.joyDeviceName)[0] ? text(c.joyDeviceName) : "Auto");
    num("JoyAxisX", c.joyAxisX);
    num("JoyAxisY", c.joyAxisY);
    num("JoyAxisZ", c.joyAxisZ);
    num("JoyAxisR", c.joyAxisR);
    num("JoyInvertX", c.joyInvertX);
    num("JoyInvertY", c.joyInvertY);
    num("JoyInvertZ", c.joyInvertZ);
    num("JoyInvertR", c.joyInvertR);
    real("JoyDeadzone", c.joyDeadzone);
    num("JoyBtn1", c.joyBtn1);
    num("JoyBtn2", c.joyBtn2);
    num("JoyBtn3", c.joyBtn3);
    num("JoyBtn4", c.joyBtn4);
    note("Campaign. CampaignMode: 0 = Original 1998, 2 = Dynamic");
    num("CampaignMode", c.campaignMode);
    num("CampaignStyle", c.campaignStyle);
    num("CampaignZoom", c.campaignZoom);
    note("Sabot, HEAT, MPAT and STAFF per tank, 40 in all");
    std::fprintf(f, "AmmoLoad = %d %d %d %d\n", c.ammoLoad[0], c.ammoLoad[1], c.ammoLoad[2], c.ammoLoad[3]);
    note("Start-up");
    num("SkipIntro", c.skipIntro);
    num("ShowLauncherOnStartup", c.showLauncherOnStartup);
    num("CheckForUpdates", c.checkForUpdates);
    num("ReleaseCandidates", c.releaseCandidates);
    num("EnableMods", c.enableMods);
    note("LAN co-op. NetJoinAddress: extra hosts to look for, e.g. 10.0.0.5, 192.168.2.20:47710");
    str("NetPlayerName", text(c.netPlayerName));
    num("NetPort", c.netPort);
    str("NetJoinAddress", text(c.netJoinAddress));
    num("LanPlayerTags", c.lanPlayerTags);
}

// The stock game.cfg opens with music, detail, renderer (1 = Glide) and smoke blending.
// The last three are fixed. music < 0 keeps the player's choice.
inline void fixGameCfg(const char* path, int music = -1) {
    FILE* f = std::fopen(path, "r+b");
    if (!f) return;
    int v[4];
    if (std::fread(v, 4, 4, f) == 4) {
        const int want[4] = {music < 0 ? v[0] : music, 1, 1, 1};
        if (std::memcmp(v, want, sizeof v)) {
            std::rewind(f);
            std::fwrite(want, 4, 4, f);
        }
    }
    std::fclose(f);
}

} // namespace m1::settings
