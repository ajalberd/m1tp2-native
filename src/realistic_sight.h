#pragma once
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
// of 7.1 degrees at that power is a circle of this radius, and both eyes see one circle, not the film's figure eight.
constexpr float kBinocularZoom   = 7.f;
constexpr float kBinocularRadius = 222.f; // 512 * 7 * tan(3.55 degrees), 640x480 units
constexpr float kBinocularMil    = 512.f * kBinocularZoom * 6.2831853f / 6400.f; // one mil in the same units
bool BinocularsActive();                             // same option, view 7
void BinocularsDrawOverlay(int winW, int winH);      // mil reticle
void BinocularsSway(float& x, float& y);             // the hands holding them, 640x480 units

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
