#pragma once
#include <cstdint>

namespace m1 {

// Platoon-net radio calls from friendly units, using the V5 phrases the game ships but never plays
// (PHRASE.txt 37-45): CONTACT/SPOTREP, SHELLREP, CASREP, "taking heavy fire", "cease fire, you just shot
// a friendly" and "FRAGO received, wilco". See docs/radio_chatter_plan.md.

void RadioInstallHooks();
void RadioOnMissionStart();
void RadioOnMissionEnd();
void RadioOnFrame();                   // game thread (grBufferSwap)
void RadioNoteProjectile(void* obj);   // from the SpawnObject hook, for shell/missile objects

// F12 debug requests; executed on the next RadioOnFrame().
void RadioRequestUnitDump();
void RadioRequestTestCall();

struct RadioStats {
    uint32_t callsSent;     // this mission
    uint32_t callsDropped;  // expired in the queue (radio busy) or speaker gone
    uint32_t queued;        // currently waiting
    char     lastCall[96];
};
void RadioGetStats(RadioStats& out);

// Radio subtitles: the last few calls as text, newest first (valid until the next RadioOnFrame).
struct RadioSubtitle { const char* text; float ageSeconds; };
int RadioGetSubtitles(RadioSubtitle* out, int max);

} // namespace m1
