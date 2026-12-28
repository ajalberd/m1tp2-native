#include "crew_loss.h"
#include "audio_mixer.h"
#include "common.h"
#include "overlay_ui.h"
#include "radio_chatter.h"
#include "spatial_audio.h"
#include <deque>

namespace m1::crew_loss {
namespace {
unsigned tank, sayAt, saidAt;
int men;
std::deque<Call> waiting;
} // namespace

void reset() {
    waiting.clear();
    tank = sayAt = saidAt = 0;
    men = 0;
}

void frame() {
    if (mem<int>(addr::g_GamePaused) || !g_stats.inGlide3D || !mem<int>(0x4810c0) || mem<int>(0x4810f8)) return;
    const unsigned id = mem<unsigned>(addr::g_PlayerVehicleId), now = mem<unsigned>(addr::g_GameTicks);
    const unsigned p = id ? reinterpret_cast<unsigned(__cdecl*)(unsigned)>(addr::FindObjectById)(id) : 0;
    const unsigned td = p && mem<int>(p + 0x38) == 1 ? mem<unsigned>(p + 0x288) : 0;
    if (!td || !mem<uint8_t>(td + 0x30)) { reset(); return; }
    constexpr bool russian = false;
    if (id != tank) { // a new battle or another tank of the platoon: also tells who is already missing there
        reset();
        tank = id;
        men = russian ? C | G | D : C | G | D | L;
    }
    int alive = 0;
    for (int role = 0; role < (russian ? 3 : 4); ++role)
        if (mem<int>(td + crew::seat(role)) != -1) alive |= 1 << role;
    if (alive != men) {
        const auto next = calls(men, alive, russian);
        LogPrintf("[CREW LOSS] alive %X, was %X, %d call(s)\n", alive, men, next.count);
        if (!alive || (alive & (C | G)) == 0) waiting.clear(); // what they were going to say is out of date
        for (int i = 0; i < next.count; ++i) waiting.push_back(next.call[i]);
        men = alive;
        sayAt = now + 80; // after the bang
    }
    if (waiting.empty() || int(now - sayAt) < 0) return;
    // This matters more than the radio, but it does not cut off a word. After four seconds it no longer waits.
    if (int(now - sayAt) < 400 && (SpeechCrewTalking(20) || SpatialAudioVoiceTicksLeft() > 0)) return;
    const Call call = waiting.front();
    waiting.pop_front();
    RadioPushSubtitle(call.text);
    LogPrintf("[CREW LOSS] %s\n", call.text);
    if (!AudioCrewMuted()) SpatialAudioPlayVoiceFile(call.clip);
    sayAt = now;
}

void turretTried() {
    const unsigned now = mem<unsigned>(addr::g_GameTicks);
    if (!men || (men & (C | G)) || (saidAt && now - saidAt < 1500)) return;
    saidAt = now;
    OverlayShowToast("Gunner and commander are down. Nobody can turn the turret or fire.", 5000);
}
} // namespace m1::crew_loss
