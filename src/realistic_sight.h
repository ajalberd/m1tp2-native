#pragma once
#include <cmath>
#include <cstdint>

namespace m1 {

// Optional "Realistic Sight" for the gunner's primary sight (view 3, F4):
//  - true optical field: ~18 deg across the eyepiece at 3x, ~6 deg at 10x (stock: ~8 / ~2.4 deg)
//  - a larger eyepiece circle (slightly taller than the screen, as a real eyepiece fills your vision)
//    with a soft field stop, lens vignette and a dark eyecup instead of the stock cockpit art
//  - the stock reticle kept (rescaled with the circle); arcade HUD (ammo list, turret dial) hidden
//  - the GPS data line along the bottom of the field: ammo, 4-digit laser range, ready-to-fire
//  - exit-pupil behaviour: the eye is knocked off-axis by hull pitch/roll, main-gun recoil and hits,
//    shading the image from one side until it settles back

constexpr float kSightStockRadius = 212.f; // stock eyepiece opening, 640x480 units (centre 320,240)
constexpr float kSightRadius      = 262.f; // realistic eyepiece radius, 640x480 units

// The commander's M22 7x50 binoculars, Z in the hatch view. The game already magnifies 7 times there. The real field
// of 7.1 degrees at that power is a circle of 222. Both eyes together see it a little wider than high, as one oval.
constexpr float kBinocularZoom   = 7.f;
constexpr float kBinocularHigh   = 200.f; // half the height and half the width of the oval, 640x480 units
constexpr float kBinocularWide   = 280.f;
inline bool InBinoculars(float x, float y) { // from the centre, in the same units
    return x * x / (kBinocularWide * kBinocularWide) + y * y / (kBinocularHigh * kBinocularHigh) < 1;
}
constexpr float kBinocularMil    = 512.f * kBinocularZoom * 6.2831853f / 6400.f; // one mil in the same units
bool BinocularsActive();                             // same option, view 7
void BinocularsDrawOverlay(int winW, int winH);      // mil reticle
void BinocularsSway(float& x, float& y);             // the hands holding them, 640x480 units
// How far off the picture is, in mils, after `t` seconds at `speed` m/s. He braces in the hatch, so that most of
// the ride goes into his arms: about half a mil standing still and one and a half at full speed.
inline void BinocularWander(float t, float speed, float& x, float& y) {
    const float ride = .045f * (speed < 0 ? 0 : speed > 18 ? 18 : speed);
    x = .22f * (std::sin(t * .9f) + .5f * std::sin(t * 2.1f + 1)) + ride * .5f * (std::sin(t * 3.1f) + .4f * std::sin(t * 5.3f + 2));
    y = .22f * (std::sin(t * 1.1f + 2) + .5f * std::sin(t * 1.9f)) + ride * (std::sin(t * 3.7f + 1) + .4f * std::sin(t * 6.1f));
}

bool RealisticSightActive(); // option on, in 3D, GPS view
// 0 = normal live view, 1 = vehicle destroyed (blackout), 2 = thermal damaged while thermal on
int  RealisticSightBlankState();

// Aim point (projection centre, 640x480 units) of the stock sight and of the widened realistic view.
// The stock reticle is drawn around the stock centre and is moved to the new one.
struct SightGeometry { float stockCx = 320, stockCy = 240, cx = 320, cy = 240; };
void RealisticSightSetGeometry(const SightGeometry& g);
SightGeometry RealisticSightGetGeometry();

// Eye offset from the exit pupil in units of the eyepiece radius (+x right, +y down) and the
// resulting shading 0..1. Advanced once per presented frame by RealisticSightOnFrame.
struct SightEye { float x = 0, y = 0, shade = 0; };
SightEye RealisticSightEye();
void RealisticSightOnFrame(int32_t lastPlayerShotTick);
void RealisticSightKickEye(float vx, float vy); // direct brow-pad impulse from hits / ricochets

void RealisticSightInstallHooks();                 // GPS camera zoom (0x435B72 -> 0x43F6F0)
void RealisticSightDrawOverlay(int winW, int winH); // GPS data line (inside an ImGui frame)

// TC spotter: watch the player's main-gun rounds so a line miss gets "Over!" / "Short!".
void TcSpotterOnShot(int32_t shellId, int32_t shooterId, int32_t weapon);
void TcSpotterWatch(int32_t vehicleId); // hit by our main gun: the crew calls the kill or the fire
void TcSpotterOnImpact(const uint8_t* round, int32_t hitVehicleId); // before the impact resolves

} // namespace m1
