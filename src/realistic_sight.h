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

// The commander's M22 7x50 binoculars, Z in the hatch view. The game already magnifies 7 times there. One large
// circle fills the screen and runs off its top and bottom, as with the eyes close to the eyepieces. Its soft edge
// is a sixth of the radius. The field is about 12 degrees wide, the real glasses have 7.1.
constexpr float kBinocularZoom   = 7.f;
constexpr float kBinocularSoft   = .16f;
// Radius for a screen this wide from its centre, 640x480 units. Narrow screens still show the sides of the circle.
inline float BinocularRadius(float halfWidth) { return std::fmax(200.f, std::fmin(400.f, halfWidth * .95f)); }
inline bool InBinoculars(float x, float y, float halfWidth) { // the clear part. From the centre, in the same units
    const float r = BinocularRadius(halfWidth) * (1 - kBinocularSoft * .6f);
    return x * x + y * y < r * r;
}
constexpr float kBinocularMil    = 512.f * kBinocularZoom * 6.2831853f / 6400.f; // one mil in the same units
// He holds what he looks at while the tank tilts under him. The stock camera took 5/8 of the slope under the tank and
// all of its lean straight into the picture, seven times enlarged. Angles in degrees, up is positive.
struct SteadyView {
    float pitch = 0, ground = 0, lean = 0;
    bool on = false;
    void step(float stock, float slope, float roll, float turned, float dt) {
        if (!on) { *this = {stock, slope, .15f * roll, true}; return; }
        ground += (slope - ground) * (1 - std::exp(-dt / .7f));
        lean += (.15f * roll - lean) * (1 - std::exp(-dt / .7f)); // he keeps the horizon nearly level
        pitch = std::fmax(ground - 10, std::fmin(ground + 20, pitch + turned)); // as far as he can lean
    }
};
void BinocularsTurn(float degrees);                  // the mouse, up is positive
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

// The dial of the gunner's sights with north up: the hull, the turret with its gun, and also what the player sees. In the
// hatch, at the binoculars and at the vision blocks, where the game draws none.
bool LookDialActive();
void LookDialDraw(int winW, int winH);
// Where a point `ahead` and `right` of the middle goes on the dial (y down) when it is turned `left` radians.
inline void LookDialPoint(float left, float ahead, float right, float& x, float& y) {
    x = -std::sin(left) * ahead + std::cos(left) * right;
    y = -std::cos(left) * ahead - std::sin(left) * right;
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
