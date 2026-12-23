#pragma once
#include <cstdint>

namespace m1 {

// Feedback when the player's tank takes fire: positional stock hit sounds (TNKHTLRG/TNKHTSML/ShellDirt4),
// a directional hull rock (stock RockVehicle, as gun recoil uses), a short render-only sight-picture jolt
// toward the struck side, a faint edge tint, crew intercom callouts (stock phrase 15:
// "<target type>, <direction>") and hull-clock subtitles, for direct hits, deflections, machine-gun
// plinks, blast damage and near misses.

// Pure round classification helpers (also unit-tested in foliage_test.cpp):
// burst = weapon table +0x54 (1 for single-shot tank/ATGM ordnance, >=3 for rapid-fire autocannons/MGs).
inline bool HitFeedbackIsAutocannon(int32_t ke, int32_t ce, int32_t splash, int32_t burst) {
    return burst > 1 && splash <= 1024 && (ke >= 40 || ce >= 25);
}
inline bool HitFeedbackIsHeavyRound(int32_t ke, int32_t ce, int32_t splash, int32_t burst) {
    return !HitFeedbackIsAutocannon(ke, ce, splash, burst) && (ke >= 100 || ce >= 100);
}

void HitFeedbackInstallHooks();      // ImpactExplosion near-miss call sites (artillery site is radio's)
void HitFeedbackOnMissionStart();

// From the radio ApplyHit hook, which owns all six ApplyHit(0x408FC0) call sites. Called after the hit
// was applied; aliveBefore/dmgBefore are the target's state before it.
void HitFeedbackOnApplyHit(int32_t targetId, int32_t projectileId, int32_t weaponId,
                           int32_t dx, int32_t dy, int32_t dz, bool splash,
                           bool aliveBefore, uint32_t dmgBefore, bool simulatedDamage, bool penetrated);

// Before ImpactExplosion(round, hitVehicleId) runs (round still valid).
// Draw the impact of a round, after the game placed it on the ground or the target.
void HitFeedbackShowImpact(const uint8_t* round, int32_t hitVehicleId);
void HitFeedbackOnImpact(const uint8_t* round, int32_t hitVehicleId, bool artillery);

// Co-op: a round that another PC flew has landed. Draws it and gives the crew the same warning.
void HitFeedbackRemoteImpact(int32_t weapon, uint32_t shooter, uint32_t struck, int32_t x, int32_t y, int32_t z,
                             bool artillery);
// Co-op: tell the other PCs where this round landed. Call it after the impact.
void HitFeedbackShareImpact(const uint8_t* round, int32_t hitVehicleId, bool artillery);

// Once per presented frame: speaks a queued crew callout as soon as the intercom/radio is quiet.
void HitFeedbackOnFrame();

// Current sight-picture jolt in 640x480 virtual pixels (+y = down); 0,0 when idle.
void HitFeedbackGetViewShake(float& x, float& y);

// Overlay (inside an ImGui frame, in 3D only).
bool HitFeedbackHasVisuals();
void HitFeedbackDrawOverlay(int winW, int winH);

} // namespace m1
