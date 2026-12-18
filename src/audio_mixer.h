#pragma once
#include <cstdint>

namespace m1 {

void AudioMixerInstallHooks();
void AudioApplySettings();
void AudioSetPaused(bool paused); // game pause entered/left

} // namespace m1
