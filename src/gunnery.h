#pragma once
#include <cstdint>

struct SDL_Window;

namespace m1 {

// A machine gun for as long as the trigger is held. It keeps its rate whatever the frame rate is.
struct FullAuto {
    double due = 0;
    bool fires(uint32_t now, double perMinute) {
        const double gap = 6000 / perMinute; // 1/100 s
        if (now < due && due - now <= gap) return false;
        due = (now - due < gap && now >= due ? due : now) + gap;
        return true;
    }
};
// The player's own guns. The AI crews keep the bursts of the original.
constexpr double kCoaxRate = 800; // M240, 750 to 950 rounds a minute
constexpr double kRoofRate = 750; // the M2 makes 450 to 600, quickened for the game

// Looking around with the binoculars and through the vision blocks: the picture follows the mouse, as in a first
// person game. Degrees for one step of the mouse. The binoculars magnify, so they turn less for the same movement.
constexpr double lookStep(bool binoculars, double sensitivity) { return (binoculars ? .011 : .055) * sensitivity; }

struct GunneryTelemetry {
    bool  sightActive      = false;
    bool  zoom10x          = false;
    float instOmegaDegS    = 0.0f;
    float smoothOmegaDegS  = 0.0f;
    float lastLeadMps      = 0.0f;
    float lastStockLeadMps = 0.0f;
    float lastLasedRangeM  = 0.0f;
    float tankSpeedMps     = 0.0f;
    float stickNormX       = 0.0f;
    float stickNormY       = 0.0f;
    uint32_t ammoKeptCount = 0;     // times a round was kept selected after the AI gunner fired
    int32_t  lastKeptAmmo  = -1;    // ammo type id kept selected last time
    uint32_t coaxRounds    = 0;     // fired by the player
};

void GunneryInstallHooks();
void GunneryOnMouseMotion(float gameFloatX, float gameFloatY, float relDx, float relDy);
void GunnerySyncRelativeMouse(SDL_Window* win, bool overlayOpen);
void GunneryGetTelemetry(GunneryTelemetry& out);

} // namespace m1
