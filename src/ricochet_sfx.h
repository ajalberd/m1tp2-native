#pragma once

namespace m1 {

// Synthesized ricochet (the stock game has no such sample): the deep ringing "klang" of a round glancing
// off the hull and its falling whine. Inside (crew views) it rings with the steel compartment's reverb
// and the whine is muffled; outside it is brighter with a terrain slap-back. Played through SDL audio,
// mixed alongside the game's own sound output.
//   pan: -1 = hard left, 0 = centre, +1 = hard right (direction of the strike relative to the view);
//   the whine drifts further out to that side as the round flies away.
//   gain: 0..1 relative loudness.
//   internal: listener inside the tank (crew optics / turret views).
void RicochetPlay(float pan, float gain, bool internal);
// One rifle-calibre bullet striking the armor. Outside it is a hard knock on plate, inside the same blow
// muffled by the hull. Returns false when the recordings in SOUND\armor_hits are missing.
bool BulletStrikePlay(float pan, float gain, bool internal);
void RicochetShutdown();
void RicochetSetPaused(bool paused); // game pause: hold the ricochet voices where they are

} // namespace m1
