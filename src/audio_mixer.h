#pragma once
#include <cstdint>

namespace m1 {

void AudioMixerInstallHooks();
void AudioApplySettings();
void AudioFollowView(bool inBattle); // once per frame: silences crew and radio outside the tank, as set
bool AudioCrewMuted();
void AudioSetPaused(bool paused); // game pause entered/left

} // namespace m1
