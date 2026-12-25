#pragma once
#include <cstdint>

namespace m1 {

// Platoon-net radio calls from friendly units, using the V5 phrases the game ships but never plays
// (PHRASE.txt 37-45): CONTACT/SPOTREP, SHELLREP, CASREP, "taking heavy fire", "cease fire, you just shot
// a friendly" and "FRAGO received, wilco". See docs/radio_chatter_plan.md.

bool RadioInstallHooks(); // true when all six vehicle hit sites are instrumented
bool RadioRangeMissileHook(bool enable);
void RadioOnMissionStart();
void RadioOnDelayedLoss(unsigned id,unsigned priorDamage,unsigned projectile);
void RadioOnMissionEnd();
void RadioOnFrame();                   // game thread (grBufferSwap)
void RadioSpawnShell(uint32_t yaw, uint32_t pitch, uint32_t x, uint32_t y, uint32_t z, uint32_t range,
                     uint32_t shooterVeh, uint32_t weapon, uint32_t moving); // a round with a known shooter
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
void RadioPushSubtitle(const char* text);

// A helicopter sets down troops. A friendly crew that sees it calls it in. False while nobody does.
bool RadioTroopLanding(uint32_t helicopter);

// Plays a stock phrase queued behind whatever the crew/radio is already saying (urgent: right after the
// line now being spoken, ahead of waiting ones). The subtitle appears when the line starts. Returns the
// delay in 1/100 s until it starts, or -1 when the queue is longer than maxWait (subtitle shown at once).
int32_t SpeechPlayQueued(uint32_t sender, int32_t phrase, const int32_t* args, int nargs, int32_t maxWait,
                         bool urgent, const char* subtitle);

// Command congratulates the company on an objective; won: battalion, on the one that wins the mission.
void RadioObjectiveComplete(bool won);
// Co-op: the host's batteries and flights speak on every PC, and shells that land near our units are reported.
void RadioHear(uint32_t side, uint32_t phrase, const int32_t args[8]);
void RadioArtilleryImpact(const uint8_t* round);

// True while the crew or radio is talking, or is about to within aheadTicks (1/100 s).
bool SpeechCrewTalking(int32_t aheadTicks);

// Game pause (0x4810F0) entered/left: queued speech and subtitles wait out the pause.
void RadioOnPauseChanged(bool paused);

// Firing vehicle id of a shell/missile object id (0 if unknown, e.g. off-map artillery).
int32_t RadioShooterOf(int32_t projectileId);
// Current plan position in metres of whoever fired this shell/missile object.
bool RadioShooterPosition(uint32_t round, float& x, float& z);
uint32_t RadioShooter(uint32_t round); // vehicle that fired it, 0 if gone or unknown

} // namespace m1
