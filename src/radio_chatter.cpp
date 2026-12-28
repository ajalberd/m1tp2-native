#include "bunker.h"
#include "fieldworks.h"
#include "coop_field.h"
#include "net_lan.h"
#include "proving_grounds.h"
#include "radio_chatter.h"
#include "forest_cover.h"
#include "vehicle_shape.h"
#include "spatial_audio.h"
#include "realistic_sight.h"
#include "crew.h"
#include "crew_loss.h"
#include "tc_gun.h"
#include "threat.h"
#include "gunship.h"
#include "helicopter.h"
#include "evasion.h"
#include "action_cam.h"
#include "bailout.h"
#include "vehicle_driving.h"
#include "vehicle_damage.h"
#include "campaign_tactics.h"
#include "strongpoint.h"
#include "objectives.h"
#include "common.h"
#include "diagnostics.h"
#include "patch.h"
#include "hit_feedback.h"
#include "gunfire.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

// Friendly-unit radio calls built from the platoon-net (V5) phrases M1TP2 ships but never plays.
//
// Event sources (all hooks forward to the original call first or right after sampling state):
//   - 0x416F12  AI vehicle picked a new target (game's own crew "target type / direction" voice call)
//   - 6 calls of ApplyHit 0x408FC0 (hit/damage resolution for one vehicle)
//   - 0x42DDE4  artillery round impact
//   - 2 calls of SpawnShell 0x4069C0 + the SpawnObject hook (who fired each shell)
//   - player platoon orders in the keyboard command handler 0x437FC0
// Calls are queued and played through PlayPhrase(g_PlayerSide, ...) only when every speech slot is idle,
// so they never talk over the crew or each other.
//
// Object layout: +0x00 id, +0x38 object type (1 vehicle, 8 group, 13 dismount), +0x40/+0x48 x/z,
// +0x74 model, +0x88 current target id, +0x17C platoon callsign (0..23), +0x288 TankData*.
// TankData: +0x30 low byte alive (0 = destroyed), & 0xC000 side; +0xB4 damage bits. Group objects:
// TankData +0x7C = 12 member ids; member slot = vehicle number - 1.

namespace m1 {

namespace {

// ---- Game functions ------------------------------------------------------------------------------
using FindObjectFn = uint8_t*(__cdecl*)(int32_t id);
using PlayPhraseFn = void(__cdecl*)(uint32_t sender, int32_t phrase, ...);
using Fwd8Fn = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using Fwd9Fn = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using Fwd4Fn = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t);
using ImpactFn = void(__cdecl*)(uint8_t* round, int32_t hitVehicleId);

constexpr uint32_t kApplyHit     = 0x408FC0; // (targetId, projectileId, weapon, dx, dy, dz, dist, flags)
constexpr uint32_t kSpawnShell   = 0x4069C0; // (..., param_7 = firing Vehicle*, ...) 9 args
constexpr uint32_t kPlatoonOrder = 0x419630; // (playerVehicleId, order, x, z)
constexpr uint32_t kPostToGroup  = 0x457820; // (groupId, msg, ...) 8 args
constexpr uint32_t kPhraseTable  = 0x4F0C58; // 128 rows x 16 dwords; 0x8000 = VAR token

constexpr uint32_t kApplyHitSites[]     = { 0x409837, 0x409906, 0x421AE7, 0x42BE43, 0x42D1A5, 0x450F18 };
constexpr uint32_t kApplyHitSplashSite  = 0x409906; // blast damage to nearby vehicles (not a direct hit)
constexpr uint32_t kSpawnShellSites[]   = { 0x4166C3, 0x416899 };
constexpr uint32_t kPlatoonOrderSites[] = { 0x438040, 0x43805A, 0x438074, 0x43808E, 0x4380BA, 0x4380D4, 0x4380EE,
                                            0x438199, 0x4381B3, 0x4381CD, 0x4381E7, 0x438201, 0x43821B };
constexpr uint32_t kEngageSectorSites[] = { 0x438113, 0x438135, 0x43815A, 0x43817F };

// ---- Phrases (PHRASE.txt ids) and custom rows we add ------------------------------------------------
enum : int32_t {
    kPhSpotrep = 37, kPhShellrep = 38, kPhContact = 39, kPhFragoAck = 40,
    kPhHeavyFire2 = 41, kPhHeavyFire3 = 42, kPhCasrep2 = 43, kPhCasrep3 = 44, kPhFriendlyFire = 45,
    kPhCasrep1 = 70, kPhHeavyFire1 = 71, kPhHeavyFire0 = 72,
    // Shortened copies without "grid reference updated on IVIS" (kept only on CONTACT, the first report).
    kPhSpotrepShort = 73, kPhShellrepShort = 74, kPhCasrep2Short = 75, kPhCasrep3Short = 76,
    kPhContactNoDir = 77,
    kPhUpOnly       = 78,
    kPhGoodJob = 79, kPhObjective = 80,
};
constexpr uint32_t V = 0x8000; // VAR token flag
// Loader brief confirmation after same round is loaded twice: "<click> Up!" (uses native V2005 = file 10)
constexpr uint32_t kRowUpOnly[] = { 378, 10, 0 };
// "All <company> elements, this is <cs> six. Good job!" and "All <battalion> elements, this is <battalion>
// six. Objectives achieved." Both last clips go on to order everyone home, so RadioObjectiveComplete ends
// the line after the opening words.
constexpr uint32_t kRowGoodJob[]   = { 379, 136, V|137, 143, 125, V|77, 126, 144, 0 };
constexpr uint32_t kRowObjective[] = { 379, 362, V|363, 366, V|367, 370, 372, 0 };
// "<six>, <cs> <n>, CASREP, <cs> <a> <damaged|destroyed>, out"
constexpr uint32_t kRowCasrep1[]    = { 379, V|148, 176, V|148, V|172, 194, V|196, V|172, V|225, 185, 0 };
// "<six>, <cs> <n>, SPOTREP, enemy <type>, out"
constexpr uint32_t kRowSpotrepShort[]  = { 379, V|148, 176, V|148, V|172, 178, 180, V|181, 185, 0 };
// "<six>, <cs> <n>, SHELLREP, <HE|cluster> rounds impacting, out"
constexpr uint32_t kRowShellrepShort[] = { 379, V|148, 176, V|148, V|172, 228, V|229, 231, 185, 0 };
// "<six>, <cs> <n>, CASREP, <cs> <a> and <b> <damaged|destroyed>, out"
constexpr uint32_t kRowCasrep2Short[]  = { 379, V|148, 176, V|148, V|172, 194, V|196, V|172, 224, V|172, V|225, 185, 0 };
// "<six>, <cs> <n>, CASREP, <cs> <a> <b> and <c> <damaged|destroyed>, out"
constexpr uint32_t kRowCasrep3Short[]  = { 379, V|148, 176, V|148, V|172, 194, V|196, V|172, V|172, 224, V|172, V|225, 185, 0 };
// "<six>, <cs> <n>, contact, enemy <type>, grid reference updated on IVIS, out" -- no direction: the radio
// direction clips v5043-v5048 hold only their first word ("direct", "right", "left"); only left flank
// (v5048C) and left front (v5048D) are complete, so phrase 39 is used for those two only.
constexpr uint32_t kRowContactNoDir[]  = { 379, V|148, 176, V|148, V|172, 179, 180, V|181, 184, 185, 0 };
constexpr bool DirectionClipComplete(uint32_t dir) { return dir == 6 || dir == 7; }
// "<six>, <cs> <n>, we are taking heavy fire, <cs> <a>, we need help NOW"
constexpr uint32_t kRowHeavyFire1[] = { 379, V|148, 176, V|148, V|172, 195, V|196, V|172, 227, 0 };
// "<six>, <cs> <n>, we are taking heavy fire, we need help NOW"
constexpr uint32_t kRowHeavyFire0[] = { 379, V|148, 176, V|148, V|172, 195, 227, 0 };

const char* const kCallsign[24] = {
    "Red", "Iron", "Eagle", "Dragon", "Sword", "Cougar", "White", "Steel", "Hawk", "Hydra", "Saber", "Lion",
    "Green", "Bronze", "Raven", "Troll", "Scimitar", "Tiger", "Blue", "Brass", "Falcon", "Medusa", "Rapier", "Jaguar",
};

// ---- Timing (game ticks, 1/100 s) ----------------------------------------------------------------
constexpr int32_t kGapBetweenCalls   = 300;   // after one radio call, before the next
constexpr int32_t kContactQuiet      = 12000; // platoon silent this long -> next contact is a CONTACT report
constexpr int32_t kSpotrepCooldown   = 6000;
constexpr int32_t kShellrepCooldown  = 6000;
constexpr int32_t kHeavyFireCooldown = 9000;
constexpr int32_t kHeavyFireWindow   = 2000;  // hits counted over the last 20 s
constexpr int     kHeavyFireHits     = 4;
constexpr int32_t kCasrepGather      = 600;   // collect losses for 6 s, then report them together
constexpr int32_t kFragoCooldown     = 2000;
constexpr int32_t kFriendlyFireCooldown = 3000;
constexpr int32_t kContactReportGap  = 3000;  // any platoon: at most one CONTACT/SPOTREP per 30 s
constexpr int64_t kShellrepRadius    = 64000; // ~250 m (world units are ~256 per metre)

constexpr uint32_t kMobilityFirepowerBits = 0x07; // track, engine, fire-control computer

constexpr int kMaxPlatoons = 64;
constexpr int kMaxQueue    = 12;
constexpr int kGroupSlots  = 12;

// ---- Small helpers ----------------------------------------------------------------------------------
bool Valid(const void* p) {
    uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v >= 0x10000 && v < 0x80000000u;
}
template <class T> T Rd(const uint8_t* p, uint32_t off) { return *reinterpret_cast<const T*>(p + off); }

uint8_t* FindObject(int32_t id) {
    if (id == 0 || id == -1) return nullptr;
    uint8_t* o = reinterpret_cast<FindObjectFn>(addr::FindObjectById)(id);
    return Valid(o) ? o : nullptr;
}
uint8_t* TankDataOf(const uint8_t* obj) {
    uint8_t* td = Rd<uint8_t*>(obj, 0x288);
    return Valid(td) ? td : nullptr;
}
uint32_t SideOf(const uint8_t* obj) {
    const uint8_t* td = TankDataOf(obj);
    return td ? (Rd<uint32_t>(td, 0x30) & 0xC000u) : 0xFFFFFFFFu;
}
bool AliveOf(const uint8_t* obj) {
    const uint8_t* td = TankDataOf(obj);
    return td && Rd<uint8_t>(td, 0x30) != 0;
}
uint32_t DamageOf(const uint8_t* obj) {
    const uint8_t* td = TankDataOf(obj);
    return td ? Rd<uint32_t>(td, 0xB4) : 0;
}
int32_t ObjType(const uint8_t* obj) { return Rd<int32_t>(obj, 0x38); }
int32_t Now() { return mem<int32_t>(addr::g_GameTicks); }
int32_t PlayerId() { return mem<int32_t>(addr::g_PlayerVehicleId); }
uint32_t PlayerSide() { return mem<uint32_t>(addr::g_PlayerSide); }
bool IsLocal(uint32_t id) { return (id >> 24) == (mem<uint32_t>(addr::g_LocalMachineId) & 0xFF); }

int ObjectCount() {
    int c = mem<int32_t>(addr::g_ObjectCount);
    return (c < 0 || c > 512) ? 512 : c;
}
const uint8_t* SlotObject(int i) {
    const uint32_t* slots = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(addr::g_ObjectSlots));
    const uint8_t* o = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(slots[i]));
    return Valid(o) ? o : nullptr;
}

bool SpeechIdle() {
    for (int i = 0; i < 8; ++i) {
        if (mem<int32_t>(addr::g_SpeechSlots + i * 200) != 0) return false;
    }
    return SpatialAudioVoiceTicksLeft() == 0;
}

const char* CsName(int32_t cs) { return (cs >= 0 && cs < 24) ? kCallsign[cs] : "?"; }

// ---- Platoons (friendly vehicle groups), rebuilt every second -----------------------------------
struct Platoon {
    int32_t groupId;
    int32_t cs;
    int32_t members[kGroupSlots];     // vehicle ids by slot (0 = empty)
    // radio state
    int32_t lastContact, lastSpotrep, lastShellrep, lastHeavyFire, lastFrago;
    int32_t hitTick[16];
    int8_t  hitSlot[16];
    int     hitHead;
    int32_t lossWindowEnd;            // 0 = no losses being gathered
    uint16_t pendingDestroyed, pendingDamaged;  // slot bitmasks waiting for the CASREP
    uint16_t reportedDestroyed, reportedDamaged;
    bool    seen;                     // still present at the last rebuild
};

Platoon g_platoons[kMaxPlatoons];
int     g_platoonCount = 0;
int32_t g_platoonsBuiltAt = -100000;

Platoon* PlatoonById(int32_t gid) {
    for (int i = 0; i < g_platoonCount; ++i) if (g_platoons[i].groupId == gid) return &g_platoons[i];
    return nullptr;
}

void RebuildPlatoons() {
    uint32_t side = PlayerSide();
    for (int i = 0; i < g_platoonCount; ++i) g_platoons[i].seen = false;
    int count = ObjectCount();
    for (int i = 0; i < count; ++i) {
        const uint8_t* g = SlotObject(i);
        if (!g || ObjType(g) != 8) continue;
        const uint8_t* gtd = TankDataOf(g);
        if (!gtd) continue;
        // A friendly vehicle platoon: at least one member is a vehicle (type 1) on the player's side.
        int32_t ids[kGroupSlots];
        bool friendlyVehicles = false;
        for (int m = 0; m < kGroupSlots; ++m) {
            ids[m] = Rd<int32_t>(gtd, 0x7C + 4 * m);
            const uint8_t* mo = ids[m] ? FindObject(ids[m]) : nullptr;
            if (mo && ObjType(mo) == 1 && SideOf(mo) == side) friendlyVehicles = true;
        }
        if (!friendlyVehicles) continue;
        int32_t gid = Rd<int32_t>(g, 0x00);
        Platoon* p = PlatoonById(gid);
        if (!p) {
            if (g_platoonCount >= kMaxPlatoons) continue;
            p = &g_platoons[g_platoonCount++];
            std::memset(p, 0, sizeof(*p));
            p->groupId = gid;
            p->lastContact = p->lastSpotrep = p->lastShellrep = p->lastHeavyFire = p->lastFrago = -1000000;
        }
        p->cs = Rd<int32_t>(g, 0x17C);
        std::memcpy(p->members, ids, sizeof(ids));
        p->seen = true;
    }
    g_platoonsBuiltAt = Now();
}

Platoon* PlatoonOf(int32_t vehId, int* slotOut) {
    if (Now() - g_platoonsBuiltAt > 100 || Now() < g_platoonsBuiltAt) RebuildPlatoons();
    for (int i = 0; i < g_platoonCount; ++i) {
        for (int m = 0; m < kGroupSlots; ++m) {
            if (g_platoons[i].members[m] == vehId) {
                if (slotOut) *slotOut = m;
                return &g_platoons[i];
            }
        }
    }
    return nullptr;
}

bool CanSpeak(const Platoon* p, int slot) {
    if (slot < 0 || slot > 3 || p->cs < 0 || p->cs > 23) return false;  // phrases only have One..Four
    int32_t id = p->members[slot];
    if (!id || id == PlayerId()) return false;
    const uint8_t* v = FindObject(id);
    return v && ObjType(v) == 1 && AliveOf(v);
}

// Speaker for a platoon-level call: `preferred` if able, else the first able member not in `avoidMask`,
// else any able member. -1 if nobody can talk.
int PickSpeaker(const Platoon* p, int preferred, uint32_t avoidMask) {
    if (preferred >= 0 && CanSpeak(p, preferred)) return preferred;
    for (int s = 0; s < 4; ++s) if (!(avoidMask & (1u << s)) && CanSpeak(p, s)) return s;
    for (int s = 0; s < 4; ++s) if (CanSpeak(p, s)) return s;
    return -1;
}

// ---- Radio queue -----------------------------------------------------------------------------------
enum Prio { kPrioFriendlyFire = 6, kPrioCasrep = 5, kPrioHeavyFire = 4, kPrioContact = 3,
            kPrioShellrep = 2, kPrioSpotrep = 1, kPrioFrago = 1 };

struct Call {
    bool    used;
    int     prio;
    int32_t phrase;
    int32_t groupId;      // speaking platoon
    int     speakerSlot;  // re-validated when sent
    int32_t args[8];      // args[1] = speaker callsign, args[2] = speaker number (filled at send time)
    int     nargs;
    int32_t notBefore, expires;
    int32_t targetId;     // contact reports: enemy that must still be alive and shown on the map
    char    desc[64];
    char    more[96];     // for the subtitle only, after the spoken words
};

// The map (0x455840) shows an enemy only while it was spotted in the last 20 s (Object+0x148 = tick of the
// last sighting), and shows no spotted enemies at all during the first 20 s of the game clock. Contact
// reports follow the same rule so the radio never talks about something the map can't show.
constexpr int32_t kMapSpottedWindow = 2000;
// A report also needs a fresh sighting, so the enemy stays on the map for a good while after the call.
constexpr int32_t kFreshSighting = 500;
bool ShownOnMap(const uint8_t* tgt) {
    int32_t now = Now();
    return now > kMapSpottedWindow && Rd<int32_t>(tgt, 0x148) > now - kMapSpottedWindow;
}
bool FreshlySpotted(const uint8_t* tgt) {
    return ShownOnMap(tgt) && Rd<int32_t>(tgt, 0x148) > Now() - kFreshSighting;
}

// Diagnostics: follow each reported contact for a while and log whether the map can still show it.
struct ContactTrace { int32_t targetId; int32_t sentAt; int checks; };
ContactTrace g_traces[4];

int32_t DistMetres(const uint8_t* a, const uint8_t* b) {
    double dx = static_cast<double>(Rd<int32_t>(a, 0x40)) - Rd<int32_t>(b, 0x40);
    double dz = static_cast<double>(Rd<int32_t>(a, 0x48)) - Rd<int32_t>(b, 0x48);
    return static_cast<int32_t>(std::sqrt(dx * dx + dz * dz) / 256.0);  // ~256 world units per metre
}

void TraceContacts() {
    int32_t now = Now();
    for (ContactTrace& t : g_traces) {
        if (!t.targetId) continue;
        int32_t due = t.sentAt + (t.checks + 1) * 500;  // every 5 s for 25 s
        if (now < due) continue;
        const uint8_t* tgt = FindObject(t.targetId);
        if (!tgt) {
            LogPrintf("[RADIO]   contact %08X +%ds: gone\n", t.targetId, (now - t.sentAt) / 100);
            t.targetId = 0;
            continue;
        }
        int32_t age = now - Rd<int32_t>(tgt, 0x148);
        LogPrintf("[RADIO]   contact %08X +%ds: alive=%d last seen %d.%ds ago -> %s\n", t.targetId,
                  (now - t.sentAt) / 100, AliveOf(tgt) ? 1 : 0, age / 100, (age % 100) / 10,
                  ShownOnMap(tgt) ? "on map" : "NOT on map");
        if (++t.checks >= 5) t.targetId = 0;
    }
}

Call     g_queue[kMaxQueue];
int32_t  g_lastSent = -1000000;
int32_t  g_lastContactReport = -1000000;
RadioStats g_radioStats{};
bool     g_rowsInstalled = false;

std::atomic<bool> g_reqDump{false};
std::atomic<bool> g_reqTest{false};

Call* Enqueue(int prio, int32_t phrase, const Platoon* p, int speakerSlot, const int32_t* tail, int ntail,
              int32_t delay, const char* desc) {
    Call* slot = nullptr;
    for (Call& c : g_queue) if (!c.used) { slot = &c; break; }
    if (!slot) {  // full: replace the lowest-priority call if this one matters more
        for (Call& c : g_queue) if (!slot || c.prio < slot->prio) slot = &c;
        if (slot->prio >= prio) { g_radioStats.callsDropped++; return nullptr; }
        g_radioStats.callsDropped++;
    }
    Call c{};
    c.used = true;
    c.prio = prio;
    c.phrase = phrase;
    c.groupId = p->groupId;
    c.speakerSlot = speakerSlot;
    c.nargs = 3 + ntail;
    for (int i = 0; i < ntail && i < 5; ++i) c.args[3 + i] = tail[i];
    c.notBefore = Now() + delay;
    c.expires = c.notBefore + 1500;
    std::snprintf(c.desc, sizeof(c.desc), "%s", desc);
    *slot = c;
    return slot;
}

// Your own crew already announces targets your tank picks up (phrase 15 from the player's vehicle).
// Don't repeat those on the radio.
int32_t g_crewTargetCallAt = -1000000;
constexpr int32_t kCrewCallQuiet = 1000;
bool CrewHasTarget(int32_t tgtId) {
    const uint8_t* player = FindObject(PlayerId());
    return player && tgtId && Rd<int32_t>(player, 0x88) == tgtId;
}

// ---- Subtitles: the call as text, built from the same phrase row and args the game speaks -----------
enum TokKind { kTkWord, kTkCallsign, kTkNumber, kTkSix, kTkEnemy, kTkEnType, kTkAnd, kTkStatus, kTkShell, kTkRounds };

// Text for the game's own radio clips (your requests, artillery, air, HQ), from the FILE list in
// PHRASE.txt. A leading '+' joins the word to the one before with a space instead of ", "; a trailing
// '+' does the same for the word after. Clips whose description in PHRASE.txt is cut off end in "...".
const char* GameRadioText(uint32_t f, TokKind& kind) {
    static const char* const kCos[]  = { "Liberty", "Gunslinger", "Ripper" };
    static const char* const kCsar[] = { "Hammer", "Thumper", "Maul", "Mace", "Flail", "Shotgun", "Sniper",
                                         "Sledge", "Haymaker", "Roundhouse" };
    static const char* const kCsac[] = { "Musket", "Arrow", "Crossbow", "Specter", "Javelin", "Catapult",
                                         "Ghostrider", "Marlin", "Bayraider", "Reaper" };
    static const char* const kTrp[]  = { "+Alpha", "+Bravo", "+Charlie" };
    static const char* const kEn8[]  = { "armor", "vehicles", "troops" };
    static const char* const kShell8[] = { "HE", "cluster" };
    struct Range { uint16_t from, to; const char* const* names; TokKind kind; };
    static const Range kRanges[] = {
        { 77, 100, kCallsign, kTkCallsign }, { 102, 104, kCos, kTkWord },  { 105, 114, kCsar, kTkWord },
        { 115, 124, kCsac, kTkWord },        { 132, 134, kTrp, kTkWord },  { 137, 142, kCallsign, kTkCallsign },
        { 234, 239, kCallsign, kTkCallsign },{ 241, 250, kCsar, kTkWord }, { 255, 260, kCallsign, kTkCallsign },
        { 262, 271, kCsac, kTkWord },        { 278, 283, kCallsign, kTkCallsign }, { 287, 296, kCsac, kTkWord },
        { 298, 303, kCallsign, kTkCallsign },{ 305, 307, kCos, kTkWord },  { 317, 340, kCallsign, kTkCallsign },
        { 343, 344, kShell8, kTkWord },{ 348, 350, kEn8, kTkWord },  { 355, 360, kCallsign, kTkCallsign },
        { 363, 365, kCos, kTkWord },         { 367, 369, kCos, kTkWord },
    };
    kind = kTkWord;
    for (const Range& r : kRanges)
        if (f >= r.from && f <= r.to) { kind = r.kind; return r.names[f - r.from]; }
    switch (f) {
        case 101: case 126: case 341: case 370: return "+six";
        case 125: return "this is+";
        case 127: return "stand by for FRAGO";
        case 128: return "request fire mission";
        case 129: return "request air strike";
        case 130: return "request air support";
        case 131: return "TRP";
        case 135: case 351: return "grid reference updated on IVIS";
        case 136: case 362: return "all+";
        case 143: return "+elements";
        case 144: return "good job!...";
        case 145: return "you heard the man...";
        case 146: case 254: case 285: case 352: case 376: return "out";
        case 147: return "cease fire...";
        case 240: case 261: case 304: return "+six, this is+";
        case 251: return "fire request received";
        case 252: return "splash!";
        case 253: return "on the way";
        case 272: return "vectoring in";
        case 273: return "rolling in hot";
        case 274: return "engaging";
        case 275: return "target destroyed...";
        case 276: return "inbound";
        case 277: return "no dice";
        case 284: return "+six, we are RTB";
        case 286: return "Mayday, Mayday, this is+";
        case 297: return "we're hit!";
        case 308: return "SPOTREP";
        case 309: return "contact";
        case 310: return "SHELLREP";
        case 311: return "no air available...";
        case 312: return "all artillery committed...";
        case 313: return "artillery now on call...";
        case 314: return "our data shows...";
        case 315: return "you just shot a friendly...";
        case 316: return "air unit+";
        case 342: return "+reports+";
        case 345: return "+rounds impacting";
        case 346: return "+reports engaging enemy+";
        case 347: return "+reports enemy+";
        case 353: return "over, I repeat";
        case 354: return "come in+";
        case 361: return "report your status, over";
        case 366: return "+elements, this is+";
        case 371: return "FRAGO";
        case 372: return "objectives achieved...";
        case 373: return "all units break off...";
        case 374: return "be aware...";
        case 375: return "+six, assume...";
        default:  return nullptr;  // squelch / static / intercom clips
    }
}

const char* TokenText(uint32_t f, TokKind& kind) {
    static const char* const kNum[] = { "one", "two", "three", "four" };
    static const char* const kEnT[] = { "armor", "vehicles", "troops" };
    static const char* const kDirT[] = { "direct front", "right front", "right flank", "right rear",
                                         "direct rear", "left rear", "left flank", "left front" };
    kind = kTkWord;
    if (f >= 148 && f <= 171) { kind = kTkCallsign; return kCallsign[f - 148]; }
    if (f >= 196 && f <= 219) { kind = kTkCallsign; return kCallsign[f - 196]; }
    if (f >= 172 && f <= 175) { kind = kTkNumber; return kNum[f - 172]; }
    if (f >= 220 && f <= 223) { kind = kTkNumber; return kNum[f - 220]; }
    if (f >= 181 && f <= 183) { kind = kTkEnType; return kEnT[f - 181]; }
    if (f >= 186 && f <= 193) return kDirT[f - 186];
    switch (f) {
        case 176: kind = kTkSix; return "six";
        case 178: return "SPOTREP";
        case 179: return "contact";
        case 180: kind = kTkEnemy; return "enemy";
        case 184: return "grid reference updated on IVIS";
        case 185: return "out";
        case 194: return "CASREP";
        case 195: return "we are taking heavy fire";
        case 224: kind = kTkAnd; return "and";
        case 225: kind = kTkStatus; return "damaged";
        case 226: kind = kTkStatus; return "destroyed";
        case 227: return "we need help NOW!";
        case 228: return "SHELLREP";
        case 229: kind = kTkShell; return "HE";
        case 230: kind = kTkShell; return "cluster";
        case 231: kind = kTkRounds; return "rounds impacting";
        case 232: return "six, FRAGO received, wilco";
        case 233: return "cease fire, you just shot a friendly!";
        default:  break;
    }
    return GameRadioText(f, kind);
}

void BuildTranscript(int32_t phrase, const int32_t* args, int nargs, char* out, size_t cap) {
    const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(kPhraseTable + phrase * 0x40));
    size_t n = 0;
    out[0] = 0;
    int argi = 0;
    TokKind prev = kTkWord;
    bool first = true;
    bool glueNext = false;
    for (int i = 0; i < 16 && row[i]; ++i) {
        uint32_t f = row[i] & 0x7FFF;
        if (row[i] & 0x8000) f += argi < nargs ? static_cast<uint32_t>(args[argi++]) : 0;
        TokKind kind;
        const char* w = TokenText(f, kind);
        if (!w) continue;
        bool glue = (kind == kTkNumber && (prev == kTkCallsign || prev == kTkAnd)) ||
                    (kind == kTkSix && prev == kTkCallsign) || (kind == kTkEnType && prev == kTkEnemy) ||
                    kind == kTkAnd || kind == kTkStatus || kind == kTkRounds || glueNext;
        if (*w == '+') { glue = true; ++w; }
        size_t len = std::strlen(w);
        glueNext = len > 0 && w[len - 1] == '+';
        if (glueNext) --len;
        int w2 = std::snprintf(out + n, cap - n, "%s%.*s", first ? "" : (glue ? " " : ", "), static_cast<int>(len), w);
        if (w2 < 0 || n + w2 >= cap) break;
        n += static_cast<size_t>(w2);
        prev = kind;
        first = false;
    }
    if (n > 0 && n + 1 < cap && out[n - 1] != '!' && out[n - 1] != '.') { out[n++] = '.'; out[n] = 0; }
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
}

constexpr int kSubtitleLines = 5;
struct Subtitle { char text[200]; int32_t tick; };
Subtitle g_subtitles[kSubtitleLines];
int      g_subtitleCount = 0;

void AddSubtitle(const char* text) {
    for (int i = kSubtitleLines - 1; i > 0; --i) g_subtitles[i] = g_subtitles[i - 1];
    std::snprintf(g_subtitles[0].text, sizeof(g_subtitles[0].text), "%s", text);
    g_subtitles[0].tick = Now();
    if (g_subtitleCount < kSubtitleLines) ++g_subtitleCount;
}

// ---- Speech queue ----------------------------------------------------------------------------------
// The stock speech system (PlayPhrase 0x456D30, processor 0x456FB0) starts every phrase the moment it is
// asked for, so one hit that knocks out four systems plays "Laser damaged / Thermal out / Viewer hit /
// GPS out" on top of each other, and radio calls talk over the crew. Each phrase owns a 200-byte slot:
// +0 active, +4 end tick, +8 sixteen tokens {sound handle, start tick, played}, ticks on the real-time
// clock 0x4810C4 (1/100 s). We line new slots up behind the ones already queued by moving their ticks.
constexpr uint32_t kRealClock   = 0x4810C4;
constexpr int32_t  kSpeechGap   = 25;   // breath between lines
constexpr int      kSlotBytes   = 200;
int32_t RealNow() { return mem<int32_t>(kRealClock); }
uint8_t* SpeechSlot(int i) { return reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(addr::g_SpeechSlots + i * kSlotBytes)); }
bool SlotActive(int i) { return *reinterpret_cast<int32_t*>(SpeechSlot(i)) != 0; }
int32_t& SlotEnd(int i) { return *reinterpret_cast<int32_t*>(SpeechSlot(i) + 4); }
int32_t& TokenTick(int i, int t) { return *reinterpret_cast<int32_t*>(SpeechSlot(i) + 8 + 12 * t + 4); }
// "On the way!" ends with FIRNGSEQ, 4.4 s of the breech and the loader at work. That is noise, not talk,
// so the crew may speak over it: a kill called after it would come too late.
constexpr uint32_t kClipTable = 0x563300; // rows of 16 bytes, length in ticks at +12
constexpr int      kLoadingNoise = 382;
int32_t TalkEnd(int i) {
    const int32_t noise = mem<int32_t>(kClipTable + kLoadingNoise * 16 + 12);
    for (int t = 15; t > 0; --t)
        if (*reinterpret_cast<int32_t*>(SpeechSlot(i) + 8 + 12 * t))
            return noise > 0 && SlotEnd(i) - TokenTick(i, t) == noise ? TokenTick(i, t) : SlotEnd(i);
    return SlotEnd(i);
}
uint32_t SpeechBusyMask() {
    uint32_t m = 0;
    for (int i = 0; i < 8; ++i) if (SlotActive(i)) m |= 1u << i;
    return m;
}
int NewSlot(uint32_t busyBefore) {
    for (int i = 0; i < 8; ++i) if (!(busyBefore & (1u << i)) && SlotActive(i)) return i;
    return -1;
}

// Subtitles waiting for their line to start (slot = speech slot they belong to, -1 for none).
struct PendingSub { char text[200]; int32_t at; int slot; bool used; };
PendingSub g_pendingSubs[16];

void ShiftSlot(int i, int32_t d) {
    if (d == 0) return;
    for (int t = 0; t < 16; ++t) TokenTick(i, t) += d;
    SlotEnd(i) += d;
    for (PendingSub& p : g_pendingSubs) if (p.used && p.slot == i) p.at += d;
}

// Latest end among the other active slots (only those already talking when startedOnly).
int32_t SpeechTail(int except, bool startedOnly) {
    int32_t now = RealNow(), tail = now - kSpeechGap;
    for (int i = 0; i < 8; ++i) {
        if (i == except || !SlotActive(i)) continue;
        if (startedOnly && TokenTick(i, 0) > now) continue;
        tail = std::max(tail, TalkEnd(i));
    }
    // The TC's spotter lines go through our own mixer, not a speech slot.
    if (int32_t left = SpatialAudioVoiceTicksLeft()) tail = std::max(tail, now + left);
    return tail;
}

// Line slot i up after everything queued (or, urgent, right after the line now being spoken, pushing the
// waiting ones back). Returns its start tick on the real clock.
int32_t QueueSlot(int i, bool urgent) {
    int32_t now = RealNow();
    int32_t start = std::max(now, SpeechTail(i, urgent) + kSpeechGap);
    ShiftSlot(i, start - TokenTick(i, 0));
    if (urgent) {
        int32_t firstWaiting = INT32_MAX;
        for (int k = 0; k < 8; ++k)
            if (k != i && SlotActive(k) && TokenTick(k, 0) > now) firstWaiting = std::min(firstWaiting, TokenTick(k, 0));
        int32_t push = SlotEnd(i) + kSpeechGap - firstWaiting;
        if (firstWaiting != INT32_MAX && push > 0)
            for (int k = 0; k < 8; ++k)
                if (k != i && SlotActive(k) && TokenTick(k, 0) > now) ShiftSlot(k, push);
    }
    return start;
}

void AddSubtitleAt(const char* text, int32_t at, int slot) {
    if (at <= RealNow()) { AddSubtitle(text); return; }
    PendingSub* dst = nullptr;
    for (PendingSub& p : g_pendingSubs) if (!p.used) { dst = &p; break; }
    if (!dst) { AddSubtitle(text); return; }
    std::snprintf(dst->text, sizeof(dst->text), "%s", text);
    dst->at = at;
    dst->slot = slot;
    dst->used = true;
}

void FlushPendingSubtitles() {
    int32_t now = RealNow();
    for (;;) {  // oldest first so the list keeps speaking order
        PendingSub* next = nullptr;
        for (PendingSub& p : g_pendingSubs)
            if (p.used && p.at <= now && (!next || p.at < next->at)) next = &p;
        if (!next) break;
        AddSubtitle(next->text);
        next->used = false;
    }
}

// Crew intercom lines worth a subtitle (the damage reports); text as in PHRASE.txt.
const char* IntercomText(uint32_t phrase) {
    switch (phrase) {
        case 2:  return "Driver: Track hit!";
        case 3:  return "Driver: They hit the engine!";
        case 4:  return "Driver: We're not going anywhere!";
        case 16: return "Gunner: GPS out!";
        case 17: return "Gunner: Thermal out!";
        case 18: return "Gunner: Computer out!";
        case 19: return "Gunner: Laser damaged!";
        case 25: return "TC: Viewer hit!";
        case kPhUpOnly: return "Loader: Up!";
        default: return nullptr;
    }
}
// Quick gunnery chatter ("SABOT up!", "On the way!", "Target!") is said over other talk rather than
// waiting behind a long report; everything else queues.
int32_t MaxQueueWait(uint32_t phrase) {
    if (phrase <= 1 || (phrase >= 5 && phrase <= 15) || (phrase >= 20 && phrase <= 24) || (phrase >= 26 && phrase <= 28))
        return 150;
    return 1500;
}

void ShareCall(uint32_t side, uint32_t phrase, const std::array<uint32_t, 8>& args);

void SendCall(Call& c) {
    if (c.targetId) {
        const uint8_t* tgt = FindObject(c.targetId);
        bool crew = tgt && (CrewHasTarget(c.targetId) || Now() - g_crewTargetCallAt < kCrewCallQuiet);
        if (!tgt || !AliveOf(tgt) || !FreshlySpotted(tgt) || crew) {
            g_radioStats.callsDropped++;
            LogPrintf("[RADIO] dropped %s: target %08X %s\n", c.desc, c.targetId,
                      !tgt || !AliveOf(tgt) ? "already destroyed"
                      : crew ? "your crew is already calling it" : "not seen in the last 5 s");
            c.used = false;
            return;
        }
    }
    Platoon* p = PlatoonById(c.groupId);
    int speaker = p ? PickSpeaker(p, c.speakerSlot, 0) : -1;
    if (speaker < 0) {
        g_radioStats.callsDropped++;
        LogPrintf("[RADIO] dropped %s: nobody left to make the call\n", c.desc);
        c.used = false;
        return;
    }
    const uint8_t* player = FindObject(PlayerId());
    c.args[0] = player ? Rd<int32_t>(player, 0x17C) : p->cs;
    c.args[1] = p->cs;
    c.args[2] = speaker;
    int32_t* a = c.args;
    auto play = reinterpret_cast<PlayPhraseFn>(addr::PlayPhrase);
    uint32_t side = PlayerSide();
    if (c.phrase == kPhFragoAck) play(side, c.phrase, a[0], a[1]);  // no vehicle number in this phrase
    else play(side, c.phrase, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    std::array<uint32_t, 8> shared;
    std::copy_n(a, 8, shared.begin());
    ShareCall(side, c.phrase, shared);
    g_lastSent = Now();
    g_radioStats.callsSent++;
    std::snprintf(g_radioStats.lastCall, sizeof(g_radioStats.lastCall), "%s %d: %s", CsName(p->cs), speaker + 1, c.desc);
    {
        char text[200];
        BuildTranscript(c.phrase, a, c.phrase == kPhFragoAck ? 2 : 8, text, sizeof(text));
        if (c.more[0]) {
            const size_t n = std::strlen(text);
            std::snprintf(text + n, sizeof(text) - n, " %s", c.more);
        }
        AddSubtitle(text);
    }
    LogPrintf("[RADIO] %s %d -> %s six: %s (phrase %d) tick=%d\n", CsName(p->cs), speaker + 1, CsName(a[0]),
              c.desc, c.phrase, Now());
    if (c.targetId) {
        const uint8_t* tgt = FindObject(c.targetId);
        const uint8_t* rep = FindObject(p->members[speaker]);
        if (tgt) {
            int32_t age = Now() - Rd<int32_t>(tgt, 0x148);
            LogPrintf("[RADIO]   target %08X type=%d model=%d last seen %d.%ds ago, %dm from you, %dm from reporter, pos=(%d,%d)\n",
                      c.targetId, ObjType(tgt), Rd<int32_t>(tgt, 0x74), age / 100, (age % 100) / 10,
                      player ? DistMetres(tgt, player) : -1, rep ? DistMetres(tgt, rep) : -1,
                      Rd<int32_t>(tgt, 0x40), Rd<int32_t>(tgt, 0x48));
            for (ContactTrace& t : g_traces) {
                if (!t.targetId) { t = ContactTrace{ c.targetId, Now(), 0 }; break; }
            }
        }
    }
    c.used = false;
}

void PumpQueue() {
    int32_t now = Now();
    int waiting = 0;
    Call* best = nullptr;
    for (Call& c : g_queue) {
        if (!c.used) continue;
        if (now > c.expires) {
            g_radioStats.callsDropped++;
            LogPrintf("[RADIO] dropped %s: radio busy too long\n", c.desc);
            c.used = false;
            continue;
        }
        ++waiting;
        if (now >= c.notBefore && (!best || c.prio > best->prio)) best = &c;
    }
    g_radioStats.queued = static_cast<uint32_t>(waiting);
    if (!best || now - g_lastSent < kGapBetweenCalls || !SpeechIdle()) return;
    SendCall(*best);
}

void InstallCustomRows() {
    struct Row { int32_t id; const uint32_t* toks; int n; };
    const Row rows[] = {
        { kPhCasrep1,    kRowCasrep1,    static_cast<int>(sizeof(kRowCasrep1) / 4) },
        { kPhHeavyFire1, kRowHeavyFire1, static_cast<int>(sizeof(kRowHeavyFire1) / 4) },
        { kPhHeavyFire0, kRowHeavyFire0, static_cast<int>(sizeof(kRowHeavyFire0) / 4) },
        { kPhSpotrepShort,  kRowSpotrepShort,  static_cast<int>(sizeof(kRowSpotrepShort) / 4) },
        { kPhShellrepShort, kRowShellrepShort, static_cast<int>(sizeof(kRowShellrepShort) / 4) },
        { kPhCasrep2Short,  kRowCasrep2Short,  static_cast<int>(sizeof(kRowCasrep2Short) / 4) },
        { kPhCasrep3Short,  kRowCasrep3Short,  static_cast<int>(sizeof(kRowCasrep3Short) / 4) },
        { kPhContactNoDir,  kRowContactNoDir,  static_cast<int>(sizeof(kRowContactNoDir) / 4) },
        { kPhUpOnly,        kRowUpOnly,        static_cast<int>(sizeof(kRowUpOnly) / 4) },
        { kPhGoodJob,       kRowGoodJob,       static_cast<int>(sizeof(kRowGoodJob) / 4) },
        { kPhObjective,     kRowObjective,     static_cast<int>(sizeof(kRowObjective) / 4) },
    };
    int ok = 0;
    for (const Row& r : rows) {
        uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(kPhraseTable + r.id * 0x40));
        bool empty = true, ours = true;
        for (int i = 0; i < 16; ++i) {
            uint32_t want = i < r.n ? r.toks[i] : 0;
            if (row[i] != 0) empty = false;
            if (row[i] != want) ours = false;
        }
        if (!empty && !ours) {
            LogPrintf("[RADIO] phrase row %d is already used by PHRASE.txt; single-vehicle variant disabled\n", r.id);
            continue;
        }
        for (int i = 0; i < 16; ++i) row[i] = i < r.n ? r.toks[i] : 0;
        ++ok;
    }
    LogPrintf("[RADIO] custom phrase rows installed: %d/%d\n", ok, static_cast<int>(sizeof(rows) / sizeof(rows[0])));
}

bool RowAvailable(int32_t id) {
    const uint32_t* row = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(kPhraseTable + id * 0x40));
    return row[0] == 379;
}

// The shortened copy when it could be installed, else the game's original phrase.
int32_t Short(int32_t shortId, int32_t originalId) { return RowAvailable(shortId) ? shortId : originalId; }


// ---- Event handlers --------------------------------------------------------------------------------
bool Enabled() { return g_cfg.radioChatter; }

void OnNewTarget(uint32_t vehId, uint32_t tgtType, uint32_t tgtDir) {
    if (static_cast<int32_t>(vehId) == PlayerId()) {  // your own crew just called a target
        g_crewTargetCallAt = Now();
        return;
    }
    if (!Enabled() || !IsLocal(vehId)) return;
    const uint8_t* veh = FindObject(static_cast<int32_t>(vehId));
    if (!veh || SideOf(veh) != PlayerSide()) return;
    int32_t tgtId = Rd<int32_t>(veh, 0x88);
    const uint8_t* tgt = FindObject(tgtId);
    if (!tgt || SideOf(tgt) == PlayerSide() || !AliveOf(tgt)) return;
    int32_t now = Now();
    if (now - g_lastContactReport < kContactReportGap) return;  // one contact/spot report at a time
    if (CrewHasTarget(tgtId) || now - g_crewTargetCallAt < kCrewCallQuiet) return;  // crew is already on it
    int32_t entype;
    switch (tgtType) {
        case 0:  entype = 2; break;  // troops
        case 1:
        case 2:  entype = 0; break;  // tank, BMP/IFV -> armor
        case 3:  entype = 1; break;  // other vehicle
        default: return;             // aircraft/helo: no radio phrase for those
    }
    if (tgtDir > 7) return;
    int slot = -1;
    Platoon* p = PlatoonOf(static_cast<int32_t>(vehId), &slot);
    if (!p || !CanSpeak(p, slot)) return;
    static const char* const kEn[] = { "armor", "vehicles", "troops" };
    static const char* const kDir[] = { "direct front", "right front", "right flank", "right rear",
                                         "direct rear", "left rear", "left flank", "left front" };
    // Before the map can show spotted enemies (first 20 s), hold the report until it can.
    int32_t wait = now < kMapSpottedWindow + 50 ? kMapSpottedWindow + 50 - now : 0;
    char desc[64];
    Call* c = nullptr;
    if (now - p->lastContact >= kContactQuiet) {
        int32_t tail[2] = { entype, static_cast<int32_t>(tgtDir) };
        bool withDir = DirectionClipComplete(tgtDir) || !RowAvailable(kPhContactNoDir);
        std::snprintf(desc, sizeof(desc), "CONTACT, enemy %s, %s%s", kEn[entype], kDir[tgtDir],
                      withDir ? "" : " (direction not spoken)");
        c = Enqueue(kPrioContact, withDir ? kPhContact : kPhContactNoDir, p, slot, tail, withDir ? 2 : 1,
                    wait + 100, desc);
        if (c) p->lastContact = p->lastSpotrep = now;
    } else if (now - p->lastSpotrep >= kSpotrepCooldown) {
        int32_t tail[1] = { entype };
        std::snprintf(desc, sizeof(desc), "SPOTREP, enemy %s", kEn[entype]);
        c = Enqueue(kPrioSpotrep, Short(kPhSpotrepShort, kPhSpotrep), p, slot, tail, 1, wait + 150, desc);
        if (c) p->lastSpotrep = now;
    }
    if (c) {
        c->targetId = tgtId;
        g_lastContactReport = now;
    }
}

void OnArtilleryImpact(const uint8_t* round) {
    if (!Enabled() || (NetLanSessionActive() && !NetLanIsHost())) return; // the host's platoons call it in for everyone
    int32_t weapon = Rd<int32_t>(round, 0x74);
    int32_t shell;
    if (weapon == 52 || weapon == 53 || weapon == 61) shell = 0;       // 155mm HE, 81mm HE, 5in/54 DP
    else if (weapon == 58 || weapon == 59) shell = 1;                  // Rockeye, 155mm DPICM
    else return;
    if (Now() - g_platoonsBuiltAt > 100 || Now() < g_platoonsBuiltAt) RebuildPlatoons();
    int64_t rx = Rd<int32_t>(round, 0x40), rz = Rd<int32_t>(round, 0x48);
    Platoon* best = nullptr;
    int bestSlot = -1;
    int64_t bestD2 = kShellrepRadius * kShellrepRadius;
    for (int i = 0; i < g_platoonCount; ++i) {
        Platoon& p = g_platoons[i];
        for (int s = 0; s < 4; ++s) {
            if (!CanSpeak(&p, s)) continue;
            const uint8_t* v = FindObject(p.members[s]);
            int64_t dx = Rd<int32_t>(v, 0x40) - rx, dz = Rd<int32_t>(v, 0x48) - rz;
            int64_t d2 = dx * dx + dz * dz;
            if (d2 < bestD2) { bestD2 = d2; best = &p; bestSlot = s; }
        }
    }
    if (!best || Now() - best->lastShellrep < kShellrepCooldown) return;
    best->lastShellrep = Now();
    int32_t tail[1] = { shell };
    Enqueue(kPrioShellrep, Short(kPhShellrepShort, kPhShellrep), best, bestSlot, tail, 1, 200, shell ? "SHELLREP, cluster" : "SHELLREP, HE");
}

void OnHit(int32_t targetId, bool aliveBefore, uint32_t dmgBefore, int32_t projectileId, bool splash);

// Projectile -> shooter, for friendly-fire detection.
struct ProjOwner { int32_t proj; int32_t shooter; };
ProjOwner g_projOwners[256];
int       g_projHead = 0;
int32_t   g_currentShooter = 0;
bool      g_shellAllocated = false;
int       g_currentAmmo = -1;
int32_t   g_lastFriendlyFire = -1000000;

int32_t ShooterOf(int32_t proj) {
    if (!proj) return 0;
    for (const ProjOwner& o : g_projOwners) if (o.proj == proj) return o.shooter;
    return 0;
}

void OnHit(int32_t targetId, bool aliveBefore, uint32_t dmgBefore, int32_t projectileId, bool splash) {
    if (!Enabled() || !IsLocal(static_cast<uint32_t>(targetId))) return;
    const uint8_t* v = FindObject(targetId);
    if (!v || ObjType(v) != 1 || SideOf(v) != PlayerSide()) return;
    int slot = -1;
    Platoon* p = PlatoonOf(targetId, &slot);
    int32_t now = Now();
    bool destroyed = aliveBefore && !AliveOf(v);
    bool newDamage = ((DamageOf(v) & ~dmgBefore) & kMobilityFirepowerBits) != 0;

    // Friendly fire: the player's own round hit (or wrecked) a friendly vehicle.
    if (targetId != PlayerId() && ShooterOf(projectileId) == PlayerId() && (!splash || destroyed || newDamage) &&
        now - g_lastFriendlyFire >= kFriendlyFireCooldown && p) {
        g_lastFriendlyFire = now;
        Enqueue(kPrioFriendlyFire, kPhFriendlyFire, p, slot, nullptr, 0, 80, "CEASE FIRE, you just shot a friendly");
    }
    if (!p || slot < 0 || slot > 3) return;

    // Losses for the CASREP (the player's own tank is never listed).
    if (targetId != PlayerId()) {
        uint16_t bit = static_cast<uint16_t>(1u << slot);
        bool queuedLoss = false;
        if (destroyed && !(p->reportedDestroyed & bit)) { p->pendingDestroyed |= bit; queuedLoss = true; }
        else if (newDamage && aliveBefore && !(p->reportedDamaged & bit) && !(p->reportedDestroyed & bit)) {
            p->pendingDamaged |= bit; queuedLoss = true;
        }
        if (queuedLoss && p->lossWindowEnd == 0) p->lossWindowEnd = now + kCasrepGather;
    }

    // Heavy fire: hits (including near misses' blast) on the platoon over the last 20 s.
    if (!aliveBefore) return;
    p->hitTick[p->hitHead] = now;
    p->hitSlot[p->hitHead] = static_cast<int8_t>(slot);
    p->hitHead = (p->hitHead + 1) & 15;
    if (now - p->lastHeavyFire < kHeavyFireCooldown) return;
    int hits = 0;
    uint32_t hitMask = 0;
    for (int i = 0; i < 16; ++i) {
        if (p->hitTick[i] && now - p->hitTick[i] <= kHeavyFireWindow) {
            ++hits;
            if (p->members[p->hitSlot[i]] != PlayerId()) hitMask |= 1u << p->hitSlot[i];
        }
    }
    if (hits < kHeavyFireHits) return;
    p->lastHeavyFire = now;
    int speaker = PickSpeaker(p, -1, hitMask);
    if (speaker < 0) return;
    int32_t listed[3];
    int n = 0;
    for (int s = 0; s < 4 && n < 3; ++s) {
        if (s != speaker && (hitMask & (1u << s)) && FindObject(p->members[s]) && AliveOf(FindObject(p->members[s]))) listed[n++] = s;
    }
    int32_t tail[5] = { p->cs, 0, 0, 0, 0 };
    for (int i = 0; i < n; ++i) tail[1 + i] = listed[i];
    char desc[64];
    std::snprintf(desc, sizeof(desc), "TAKING HEAVY FIRE (%d hits, %d tanks named)", hits, n);
    int32_t phrase = n == 3 ? kPhHeavyFire3 : n == 2 ? kPhHeavyFire2 : n == 1 ? kPhHeavyFire1 : kPhHeavyFire0;
    if (!RowAvailable(phrase)) return;
    Enqueue(kPrioHeavyFire, phrase, p, speaker, n ? tail : nullptr, n ? 1 + n : 0, 120, desc);
}

void FlushCasreps() {
    int32_t now = Now();
    for (int i = 0; i < g_platoonCount; ++i) {
        Platoon& p = g_platoons[i];
        if (!p.lossWindowEnd || now < p.lossWindowEnd) continue;
        p.lossWindowEnd = 0;
        for (int kind = 0; kind < 2; ++kind) {  // destroyed first, then damaged
            uint16_t mask = kind == 0 ? p.pendingDestroyed : static_cast<uint16_t>(p.pendingDamaged & ~p.pendingDestroyed);
            if (!mask) continue;
            int32_t listed[3];
            int n = 0;
            for (int s = 0; s < 4 && n < 3; ++s) if (mask & (1u << s)) listed[n++] = s;
            int speaker = PickSpeaker(&p, -1, p.pendingDestroyed | p.pendingDamaged);
            if (n == 0 || speaker < 0) continue;
            int32_t phrase = n == 3 ? Short(kPhCasrep3Short, kPhCasrep3) : n == 2 ? Short(kPhCasrep2Short, kPhCasrep2) : kPhCasrep1;
            if (!RowAvailable(phrase)) continue;
            int32_t status = kind == 0 ? 1 : 0;   // VAR 225: 0 damaged, 1 destroyed
            int32_t tail[5] = { p.cs, listed[0], n > 1 ? listed[1] : 0, n > 2 ? listed[2] : 0, 0 };
            tail[1 + n] = status;
            char desc[64];
            std::snprintf(desc, sizeof(desc), "CASREP, %d %s", n, kind == 0 ? "destroyed" : "damaged");
            Enqueue(kPrioCasrep, phrase, &p, speaker, tail, 2 + n, 0, desc);
            if (kind == 0) p.reportedDestroyed |= mask; else p.reportedDamaged |= mask;
        }
        p.pendingDestroyed = p.pendingDamaged = 0;
    }
}

int32_t g_orderPendingAt = 0;

void OnPlayerPlatoonOrder() {
    if (!Enabled()) return;
    g_orderPendingAt = Now();  // acknowledged once the orders stop coming for a moment (see RadioOnFrame)
}

void FlushFragoAck() {
    if (!g_orderPendingAt || Now() - g_orderPendingAt < 120) return;
    g_orderPendingAt = 0;
    int slot = -1;
    Platoon* p = PlatoonOf(PlayerId(), &slot);
    if (!p || Now() - p->lastFrago < kFragoCooldown) return;
    int speaker = PickSpeaker(p, -1, 0);
    if (speaker < 0) return;
    p->lastFrago = Now();
    Enqueue(kPrioFrago, kPhFragoAck, p, speaker, nullptr, 0, 30, "FRAGO received, wilco");
}

// ---- Hooks ----------------------------------------------------------------------------------------
// 0x416F12: PlayPhrase(vehicleId, 15, type, direction, ...) right after an AI vehicle picks a new target.
// PlayPhrase reads its VAR args straight off the caller's stack, so forward 6 dwords as they are.
void __cdecl Hook_NewTargetVoice(uint32_t sender, uint32_t phrase, uint32_t a0, uint32_t a1,
                                 uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5) {
    uint32_t busyBefore = SpeechBusyMask();
    reinterpret_cast<Fwd8Fn>(addr::PlayPhrase)(sender, phrase, a0, a1, a2, a3, a4, a5);
    int slot = NewSlot(busyBefore);
    if (slot >= 0 && SpeechTail(slot, false) + kSpeechGap - RealNow() <= MaxQueueWait(phrase)) QueueSlot(slot, false);
    OnNewTarget(sender, a0, a1);
}

// Every other place the game plays a phrase. Radio phrases (anything not on the intercom, i.e. rows that
// don't start with the intercom click 378) that really got a speech slot are added to the subtitles.
constexpr uint32_t kGameVoiceSites[] = {
    0x4094FE, 0x409629, 0x409648, 0x409667, 0x409686, 0x4096A5, 0x4096C4, 0x4096E3, 0x40AF54, 0x40F29C,
    0x40F2CA, 0x415978, 0x4159AF, 0x4159FB, 0x415A87, 0x4163DE, 0x416541, 0x416C63, 0x416CD8, 0x416E32,
    0x41CBCC, 0x4203E6, 0x4204DF, 0x420558, 0x4207DE, 0x4216DC, 0x42BF43, 0x42D767, 0x42D9A2, 0x42D9C1,
    0x42D9FA, 0x42DAA3, 0x42DAD8, 0x42DE41, 0x42DE95, 0x42DEE9, 0x43515E, 0x438484,
};
using Fwd10Fn = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                               uint32_t, uint32_t);
constexpr uint32_t kIntercomClick = 378;

uint32_t g_lastLoadedAmmo = 0xFFFFFFFFu;
int      g_sameAmmoCount  = 0;

// The callers push as many arguments as the phrase has open words. The rest of what a hook reads is not ours to send.
void ShareCall(uint32_t side, uint32_t phrase, const std::array<uint32_t, 8>& args) {
    if (phrase >= 128) return;
    coop::Call c;
    c.side = side;
    c.phrase = phrase;
    size_t n = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        const auto word = mem<uint32_t>(kPhraseTable + phrase * 0x40 + 4 * i);
        if (!(word & 0x7FFF)) break;
        if ((word & 0x8000) && n < args.size()) { c.args[n] = int32_t(args[n]); ++n; }
    }
    coop::shareCall(c);
}

constexpr int32_t kStuckRepeat = 6000;  // 60 s
void __cdecl Hook_GameVoice(uint32_t sender, uint32_t phrase, uint32_t a0, uint32_t a1, uint32_t a2,
                            uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
    // The game says "We're not going anywhere!" on every drive order to a tank with a broken track or engine.
    if (phrase == 4) {
        if (driving::turnsOnTrack(sender)) return; // it does what he asks
        static int32_t last = -kStuckRepeat;
        const int32_t now = Now();
        if (now >= last && now - last < kStuckRepeat) return;
        last = now;
    }
    // After the same round is loaded twice in a row, shorten loader callout "<ammo> Up!" (phrase 5) -> "Up!" (kPhUpOnly).
    if (phrase == 5 && static_cast<int32_t>(sender) == PlayerId()) {
        if (a0 == g_lastLoadedAmmo) {
            ++g_sameAmmoCount;
        } else {
            g_lastLoadedAmmo = a0;
            g_sameAmmoCount  = 1;
        }
        if (g_sameAmmoCount >= 3 && mem<uint32_t>(kPhraseTable + kPhUpOnly * 0x40) == kIntercomClick) {
            phrase = kPhUpOnly;
        }
    }
    // Batteries and flights answer on the PC that owns them, the host, whoever called.
    const uint32_t site = reinterpret_cast<uint32_t>(__builtin_return_address(0)) - 5;
    const bool support = (site >= 0x42D767 && site <= 0x42DEE9) || (site >= 0x4203E6 && site <= 0x4216DC);
    if (support && !(sender >> 24) && (sender & 0xC000u) == PlayerSide() && NetLanSessionActive())
        ShareCall(sender & 0xC000u, phrase, {a0, a1, a2, a3, a4, a5, a6, a7});
    uint32_t busyBefore = SpeechBusyMask();
    reinterpret_cast<Fwd10Fn>(addr::PlayPhrase)(sender, phrase, a0, a1, a2, a3, a4, a5, a6, a7);
    int slot = NewSlot(busyBefore);
    if (slot < 0) return;
    int32_t start = RealNow();
    if (SpeechTail(slot, false) + kSpeechGap - start <= MaxQueueWait(phrase)) start = QueueSlot(slot, false);
    if (phrase >= 128) return;
    uint32_t first = mem<uint32_t>(kPhraseTable + phrase * 0x40) & 0x7FFF;
    if (first == 0) return;
    if (first == kIntercomClick) {
        if (const char* t = IntercomText(phrase)) AddSubtitleAt(t, start, slot);
        return;
    }
    const int32_t args[8] = { static_cast<int32_t>(a0), static_cast<int32_t>(a1), static_cast<int32_t>(a2),
                              static_cast<int32_t>(a3), static_cast<int32_t>(a4), static_cast<int32_t>(a5),
                              static_cast<int32_t>(a6), static_cast<int32_t>(a7) };
    char text[200];
    BuildTranscript(static_cast<int32_t>(phrase), args, 8, text, sizeof(text));
    if (!text[0]) return;
    AddSubtitleAt(text, start, slot);
    LogPrintf("[RADIO] game radio (phrase %u, +%.1fs): %s\n", phrase, (start - RealNow()) / 100.0, text);
}

void __cdecl Hook_ArtilleryImpact(uint8_t* round, int32_t hitVehicleId) {
    if (Valid(round)) OnArtilleryImpact(round);
    if (Valid(round)) HitFeedbackOnImpact(round, hitVehicleId, true);
    g_diagImpact = true;
    reinterpret_cast<ImpactFn>(addr::ImpactExplosion)(round, hitVehicleId);
    g_diagImpact = false;
    HitFeedbackShowImpact(round, hitVehicleId);
    HitFeedbackShareImpact(round, hitVehicleId, true);
}

// ApplyHit(targetId, projectileId, weapon, dx, dy, dz, dist, flags). Some callers push only 7 args; the
// 8th is whatever the caller has on its stack, forwarded unchanged.
void __cdecl Hook_ApplyHit(uint32_t target, uint32_t proj, uint32_t a2, uint32_t a3,
                           uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
    // The shell trace resolves damage to the shelter. Native splash must not
    // independently kill the protected crew on the same explosion.
    if (bunker::find(target)) return;
    uint32_t site = reinterpret_cast<uint32_t>(__builtin_return_address(0)) - 5;
    const uint8_t* v = FindObject(static_cast<int32_t>(target));
    if (v && ObjType(v) == 13 && !fieldworks::active.empty()) {
        if (const auto* round = FindObject(static_cast<int32_t>(proj))) {
            auto at = [](const uint8_t* p) {
                return plants::Vec{Rd<int32_t>(p,0x40)/256.f, 0, Rd<int32_t>(p,0x48)/256.f};
            };
            const bool safe = fieldworks::shelters(at(v), at(round));
            if (range::automated()) LogPrintf("[COVER] infantry %u burst x=%d z=%d sheltered=%d\n", target,
                                              Rd<int32_t>(round,0x40)/256, Rd<int32_t>(round,0x48)/256, safe);
            if (safe) return;
        }
    }
    bool aliveBefore = v && AliveOf(v);
    uint32_t dmgBefore = v ? DamageOf(v) : 0;
    range::Hit impact{};
    // In co-op a hit on another PC's vehicle is forwarded there. It arrives through a message site.
    const bool relayed = NetLanSessionActive() && site != 0x409837 && site != kApplyHitSplashSite;
    const bool mine = !NetLanSessionActive() || IsLocal(target);
    bool direct = (site == 0x409837 || relayed) && a7 == 7 && a2<69 && int(a6)>=0;
    // Offset that decides the armor face. The real one still places the hit and picks the armor panel.
    uint32_t fx = a3, fy = a4, fz = a5;
    if (site == 0x409837 && v) {
        const auto* round = FindObject(static_cast<int32_t>(proj));
        shape::V3 o{double(int(a3)), double(int(a4)), double(int(a5))};
        bool turned = CoverLongHit(proj, target, fx, fy, fz);
        if (turned) o = {double(int(fx)), double(int(fy)), double(int(fz))};
        else if (round && ObjType(v) == 1) {
            double x = Rd<int32_t>(round,0x8c), z = Rd<int32_t>(round,0x94); // where it was fired
            float sx = 0, sz = 0;
            turned = ObjType(round) != 6;
            if (!turned && RadioShooterPosition(uint32_t(reinterpret_cast<uintptr_t>(round)), sx, sz)) { // missile
                x = sx * 256.; z = sz * 256.;
                turned = true;
            }
            if (turned) o = shape::turnToward(o, x - Rd<int32_t>(round,0x40), z - Rd<int32_t>(round,0x48));
        }
        if (turned) {
            // Never dead square: the stock code overflows at exactly 180 degrees and calls it the front.
            const double least = std::max(1., std::hypot(o.x, o.z) * .02);
            auto off = [&](double c) { return uint32_t(int(std::abs(c) < least ? least : c)); };
            fx = off(o.x); fz = off(o.z);
        }
    }
    bool inspect = mine && (range::active() || (direct && damage::enabled())) && v && aliveBefore &&
                   (ObjType(v) == 1 || (range::active() && (ObjType(v) == 9 || ObjType(v) == 14)));
    if (inspect) {
        impact.projectile = proj;
        impact.vehicle = reinterpret_cast<uint32_t>(v);
        impact.owner = ShooterOf(proj);
        if (!impact.owner) {
            const auto* missile = FindObject(proj);
            if (missile && ObjType(missile) == 6) impact.owner = Rd<uint32_t>(missile, 0x158);
        }
        impact.weapon = static_cast<int>(a2);
        impact.splash = site == kApplyHitSplashSite;
        if (direct && damage::enabled()) {
            auto& d=impact.detail;
            d.direct=true;
            d.relayed=relayed;
            d.travel=int(a6);
            d.dx=int(a3);
            d.dz=int(a5);
            d.offset=reinterpret_cast<int(__cdecl*)(uint32_t,uint32_t,uint32_t)>(0x458da7)(fx,fy,fz);
            d.seed=mem<unsigned>(0x511700)^target^(proj*0x9e3779b9u);
        }
        if (range::automated() && TankDataOf(v)) {
            // Preserve the exact inputs before ApplyHit consumes any random rolls.
            auto dist = reinterpret_cast<int(__cdecl*)(uint32_t,uint32_t,uint32_t)>(0x458da7);
            LogPrintf("[RANGE-INPUT] projectile=%u unit=%d armor=%d ammo=%u travel=%d offset=%d flags=%u rng=%u dx=%d dy=%d dz=%d hull=%u turret=%u\n",
                      proj,Rd<int>(v,0x74),Rd<int>(TankDataOf(v),0x84),a2,int(a6),dist(fx,fy,fz),a7,
                      mem<unsigned>(0x511700),int(fx),int(fy),int(fz),Rd<unsigned>(v,0x4c),Rd<unsigned>(v,0x78));
        }
        range::beginHit(impact);
    }
    if (direct && v && aliveBefore && ObjType(v)==1)
        crew::hit(ShooterOf(proj),reinterpret_cast<unsigned>(v),int(a2));
    // The stock kill roll lets four in ten aircraft fly on after a tank round goes through them.
    int32_t* killRow = nullptr;
    int32_t killChance = 0;
    if (direct && v && aliveBefore && damage::tankRound(int(a2)) && (ObjType(v)==9 || ObjType(v)==14) &&
        Rd<uint32_t>(v,0x74) < uint32_t(addr::kUnitTypeCount) && mine) {
        killRow = &mem<int32_t>(0x479a74 + Rd<uint32_t>(v,0x74)*128);
        killChance = std::exchange(*killRow, 100);
    }
    uint32_t launcher = uint32_t(ShooterOf(proj)); // a missile carries it, and is gone after the hit
    if (const auto* round = launcher || !proj ? nullptr : FindObject(int32_t(proj)); Valid(round) && ObjType(round) == 6) launcher = Rd<uint32_t>(round, 0x158);
    reinterpret_cast<Fwd8Fn>(kApplyHit)(target, proj, a2, fx, fy, fz, a6, a7);
    if (v && aliveBefore && int(a2) == tc_gun::weapon) tc_gun::hit(uint32_t(ShooterOf(proj)), !AliveOf(v));
    if (v && aliveBefore) threat::struck(reinterpret_cast<uint32_t>(v), launcher, int(a2));
    if (v && aliveBefore) action_cam::hit(uint32_t(target), uint32_t(ShooterOf(proj)), int(a2), !AliveOf(v));
    if (killRow) {
        *killRow = killChance;
        LogPrintf("[AIRKILL] unit=%u weapon=%u alive=%d\n", Rd<uint32_t>(v,0x74), a2, AliveOf(v));
    }
    bool simulatedDamage = inspect && range::endHit(impact, !AliveOf(v), DamageOf(v) & ~dmgBefore);
    if (v) OnHit(static_cast<int32_t>(target), aliveBefore, dmgBefore, static_cast<int32_t>(proj), site == kApplyHitSplashSite);
    if (v) HitFeedbackOnApplyHit(static_cast<int32_t>(target), static_cast<int32_t>(proj), static_cast<int32_t>(a2),
                                 static_cast<int32_t>(a3), static_cast<int32_t>(a4), static_cast<int32_t>(a5),
                                 site == kApplyHitSplashSite, aliveBefore, dmgBefore, simulatedDamage, impact.detail.penetrated && !impact.protectedHit);
}

// A shot from under a net gives the place away, on every PC.
void giveAway(const uint8_t* s) {
    const float x = Rd<int32_t>(s,0x40)/256.f, z = Rd<int32_t>(s,0x48)/256.f;
    if (fieldworks::reveal(x, z, mem<uint32_t>(addr::g_GameTicks))) coop::shareShot(x, z);
}

// SpawnShell(..., param_7 = firing Vehicle*, ...): remember the shooter while the shell object is created.
void __cdecl Hook_SpawnShell(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
                             uint32_t a5, uint32_t shooterVeh, uint32_t a7, uint32_t a8) {
    const uint8_t* s = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(shooterVeh));
    g_currentShooter = Valid(s) ? Rd<int32_t>(s, 0x00) : 0;
    g_shellAllocated = false;
    g_currentAmmo = static_cast<int>(a7);
    // a5 is the range on the sight. Leave it alone: every gun, coax included, fires at the lased range.
    // The .50 cal has a fixed 600 m setting. The commander sets the range to his own target.
    const bool heavy = int(a7) == tc_gun::weapon && Valid(s);
    if (heavy) {
        a5 = uint32_t(tc_gun::range(shooterVeh, int(a5)));
        tc_gun::muzzle(shooterVeh, a0, a1, a2, a3, a4);
    }
    const auto* fort = bunker::beltFed(a7) ? bunker::find(unsigned(g_currentShooter)) : nullptr;
    if (fort && !fort->reinforced) {
        static uint32_t seed = 0x2545f491;
        auto off = [](float degrees) { // most rounds near the middle
            auto draw = [] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return int(seed % 2001) - 1000; };
            return uint32_t(int((draw() + draw()) / 2000.f * degrees * 11930465.f));
        };
        a0 += off(bunker::scatter);
        a1 += off(bunker::scatter * .6f);
    }
    reinterpret_cast<Fwd9Fn>(kSpawnShell)(a0, a1, a2, a3, a4, a5, shooterVeh, a7, a8);
    if (g_shellAllocated && Valid(s)) { giveAway(s); action_cam::shot(uint32_t(g_currentShooter), int(a7)); threat::shot(shooterVeh, int(a7), a0); }
    if (g_shellAllocated && heavy && uint32_t(g_currentShooter) == mem<uint32_t>(addr::g_PlayerVehicleId)) coop::shareHeavyGun(uint32_t(g_currentShooter));
    if (g_shellAllocated && damage::tankRound(int(a7))) coop::shareFlash(uint32_t(g_currentShooter));
    // SpawnShell receives the transformed muzzle and the actual ammo row.
    // Its nested SpawnObject callback confirms the shot survived pool pressure.
    if (g_shellAllocated && fort)
        gunfire::pool.record(mem<uint32_t>(addr::g_GameTicks),g_currentShooter,13,a7,fort->barrel(2.37f,1.38f));
    else if (g_shellAllocated && !bunker::beltFed(a7))
        gunfire::pool.record(mem<uint32_t>(addr::g_GameTicks), g_currentShooter, Rd<int32_t>(s, 0x38), a7,
                             {int32_t(a2) / 256.f, int32_t(a3) / 256.f, int32_t(a4) / 256.f});
    g_currentShooter = 0;
}

void __cdecl Hook_SpawnMissile(uint32_t yaw, uint32_t pitch, uint32_t x, uint32_t y,
                                uint32_t z, uint32_t shooter, uint32_t weapon, uint32_t flags) {
    const auto* s = reinterpret_cast<const uint8_t*>(shooter);
    if (range::active() && Valid(s)) {
        g_currentShooter = Rd<int32_t>(s, 0);
        g_currentAmmo = static_cast<int>(weapon);
    }
    reinterpret_cast<Fwd8Fn>(0x407530)(yaw,pitch,x,y,z,shooter,weapon,flags);
    if (Valid(s)) giveAway(s);
    g_currentShooter = 0;
}

void __cdecl Hook_PlatoonOrder(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    reinterpret_cast<Fwd4Fn>(kPlatoonOrder)(a0, a1, a2, a3);
    strongpoint::ordered(a0, a1);
    range::ordered(a1);
    OnPlayerPlatoonOrder();
}

void __cdecl Hook_EngageSector(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                               uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7) {
    reinterpret_cast<Fwd8Fn>(kPostToGroup)(a0, a1, a2, a3, a4, a5, a6, a7);
    OnPlayerPlatoonOrder();
}

// ---- Map / IVIS platoon box: show the radio callsign ---------------------------------------------
// The platoon info box (0x4302B0) draws its title with DrawText(surface, font, x, y, flags, "%s %d",
// name, number), e.g. "MBT PLT 3". For friendly platoons that have a radio callsign we draw
// "TROLL (MBT 3)" instead, so the map matches what is heard on the radio.
constexpr uint32_t kPlatoonInfoBox      = 0x4302B0;
constexpr uint32_t kCallPlatoonInfoBox  = 0x430FFC;
constexpr uint32_t kDrawText            = 0x412E80;
constexpr uint32_t kCallPlatoonTitle    = 0x4303C4;
using Fwd6Fn = void(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using DrawTextFn = void(__cdecl*)(uint32_t surface, uint32_t font, int32_t x, int32_t y, uint32_t flags,
                                  const char* fmt, ...);

int32_t g_infoBoxGroup = 0;

void __cdecl Hook_PlatoonInfoBox(uint32_t a0, uint32_t groupId, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5) {
    g_infoBoxGroup = static_cast<int32_t>(groupId);
    reinterpret_cast<Fwd6Fn>(kPlatoonInfoBox)(a0, groupId, a2, a3, a4, a5);
    g_infoBoxGroup = 0;
}

void __cdecl Hook_PlatoonTitle(uint32_t surface, uint32_t font, int32_t x, int32_t y, uint32_t flags,
                               const char* fmt, const char* name, int32_t number) {
    auto draw = reinterpret_cast<DrawTextFn>(kDrawText);
    if (g_infoBoxGroup && Valid(name)) {
        if (!PlatoonById(g_infoBoxGroup) || Now() - g_platoonsBuiltAt > 100 || Now() < g_platoonsBuiltAt) {
            RebuildPlatoons();
        }
        const Platoon* p = PlatoonById(g_infoBoxGroup);
        if (p && p->seen && p->cs >= 0 && p->cs < 24) {
            char type[16];
            int n = 0;
            while (name[n] && name[n] != ' ' && n < static_cast<int>(sizeof(type)) - 1) { type[n] = name[n]; ++n; }
            type[n] = 0;
            char title[48];
            int len = std::snprintf(title, sizeof(title), "%s (%s %d)", kCallsign[p->cs], type, number);
            for (char* c = title; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = static_cast<char>(*c - 'a' + 'A');
            // The original title is centred on x=100 for "MBT PLT n" (9 chars, ~12.6 units each); keep the
            // same centre for the longer text so it stays between the two icons.
            int32_t cx = x + 57;
            int32_t nx = cx - static_cast<int32_t>(len * 6.3f);
            if (nx < 34) nx = 34;
            draw(surface, font, nx, y, flags, "%s", title);
            return;
        }
    }
    draw(surface, font, x, y, flags, fmt, name, number);
}

// ---- Debug ------------------------------------------------------------------------------------------
void DumpUnits() {
    RebuildPlatoons();
    LogPrintf("[RADIO] ---- Friendly platoons: player=%08X side=%04X tick=%d ----\n", PlayerId(), PlayerSide(), Now());
    for (int i = 0; i < g_platoonCount; ++i) {
        const Platoon& p = g_platoons[i];
        if (!p.seen) continue;
        char buf[256];
        int n = 0;
        for (int s = 0; s < kGroupSlots && n < static_cast<int>(sizeof(buf)) - 32; ++s) {
            if (!p.members[s]) continue;
            const uint8_t* v = FindObject(p.members[s]);
            n += std::snprintf(buf + n, sizeof(buf) - n, " %d:%08X%s%s", s + 1, p.members[s],
                               p.members[s] == PlayerId() ? "(you)" : "", v && AliveOf(v) ? "" : "(dead)");
        }
        LogPrintf("[RADIO] %s (cs %d, group %08X):%s\n", CsName(p.cs), p.cs, p.groupId, buf);
    }
}

void PlayTestCall() {
    int slot = -1;
    Platoon* p = PlatoonOf(PlayerId(), &slot);
    int speaker = p ? PickSpeaker(p, -1, 0) : -1;
    if (speaker < 0) {
        LogPrintf("[RADIO] Test call skipped: no living platoon mate found\n");
        return;
    }
    int32_t tail[1] = { 0 };
    Enqueue(kPrioFriendlyFire, Short(kPhSpotrepShort, kPhSpotrep), p, speaker, tail, 1, 0, "TEST: SPOTREP, enemy armor");
}

} // namespace

int32_t RadioShooterOf(int32_t projectileId) { return ShooterOf(projectileId); }
uint32_t RadioShooter(uint32_t round) {
    const auto* p = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(round));
    if (!Valid(p)) return 0;
    const uint8_t* shooter = FindObject(ObjType(p) == 6 ? Rd<int32_t>(p, 0x158) : ShooterOf(Rd<int32_t>(p, 0)));
    return Valid(shooter) && Valid(TankDataOf(shooter)) ? uint32_t(reinterpret_cast<uintptr_t>(shooter)) : 0;
}

bool RadioShooterPosition(uint32_t round, float& x, float& z) {
    const auto* shooter = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(RadioShooter(round)));
    if (!shooter) return false;
    x = Rd<int32_t>(shooter, 0x40) / 256.f;
    z = Rd<int32_t>(shooter, 0x48) / 256.f;
    return true;
}

void RadioNoteProjectile(void* obj) {
    if (!g_currentShooter || !Valid(obj)) return;
    g_shellAllocated = true;
    crew::shot(g_currentShooter,g_currentAmmo);
    range::nestShot(g_currentShooter, g_currentAmmo);
    if (range::active()) range::shot(g_currentShooter, Rd<uint32_t>(static_cast<const uint8_t*>(obj),0), g_currentAmmo);
    g_projOwners[g_projHead] = ProjOwner{ Rd<int32_t>(static_cast<const uint8_t*>(obj), 0x00), g_currentShooter };
    g_projHead = (g_projHead + 1) & 255;
    TcSpotterOnShot(Rd<int32_t>(static_cast<const uint8_t*>(obj), 0x00), g_currentShooter, g_currentAmmo);
    if (g_currentAmmo == 24) {
        damage::noteMpatShell(Rd<uint32_t>(static_cast<const uint8_t*>(obj), 0x00),
                              static_cast<uint32_t>(g_currentShooter));
    }
}

bool RadioRangeMissileHook(bool enable) {
    constexpr uint32_t site = 0x416674, original = 0x407530;
    auto hook = reinterpret_cast<uint32_t>(&Hook_SpawnMissile);
    return InstallCallVerified(site,enable ? original : hook,reinterpret_cast<void*>(enable ? hook : original));
}

bool RadioInstallHooks() {
    int ok = 0, total = 0;
    auto add = [&](uint32_t site, uint32_t expected, void* fn) {
        ++total;
        if (InstallCallVerified(site, expected, fn)) ++ok;
    };
    add(addr::CallNewTargetVoice, addr::PlayPhrase, reinterpret_cast<void*>(&Hook_NewTargetVoice));
    add(addr::CallArtilleryImpact, addr::ImpactExplosion, reinterpret_cast<void*>(&Hook_ArtilleryImpact));
    for (uint32_t s : kGameVoiceSites)    add(s, addr::PlayPhrase, reinterpret_cast<void*>(&Hook_GameVoice));
    int beforeHits = ok;
    for (uint32_t s : kApplyHitSites)     add(s, kApplyHit, reinterpret_cast<void*>(&Hook_ApplyHit));
    bool hitsReady = (ok - beforeHits == int(sizeof(kApplyHitSites) / sizeof(*kApplyHitSites)));
    for (uint32_t s : kSpawnShellSites)   add(s, kSpawnShell, reinterpret_cast<void*>(&Hook_SpawnShell));
    for (uint32_t s : kPlatoonOrderSites) add(s, kPlatoonOrder, reinterpret_cast<void*>(&Hook_PlatoonOrder));
    for (uint32_t s : kEngageSectorSites) add(s, kPostToGroup, reinterpret_cast<void*>(&Hook_EngageSector));
    add(kCallPlatoonInfoBox, kPlatoonInfoBox, reinterpret_cast<void*>(&Hook_PlatoonInfoBox));
    add(kCallPlatoonTitle, kDrawText, reinterpret_cast<void*>(&Hook_PlatoonTitle));
    LogPrintf("[RADIO] Radio chatter hooks installed on %d/%d call sites (%s)\n", ok, total,
              g_cfg.radioChatter ? "enabled" : "disabled in INI");
    return hitsReady;
}

void RadioOnDelayedLoss(unsigned id,unsigned priorDamage,unsigned projectile) {
    OnHit(int32_t(id),true,priorDamage,int32_t(projectile),false);
}

void RadioOnMissionStart() {
    tactics::start();
    threat::reset();
    gunship::reset();
    helicopter::reset();
    evasion::reset();
    crew::start();
    crew_loss::reset();
    tc_gun::reset();
    bailout::reset();
    action_cam::reset();
    damage::start();
    std::memset(g_queue, 0, sizeof(g_queue));
    std::memset(g_projOwners, 0, sizeof(g_projOwners));
    g_platoonCount = 0;
    g_platoonsBuiltAt = -100000;
    g_lastSent = -1000000;
    g_lastContactReport = -1000000;
    g_lastLoadedAmmo = 0xFFFFFFFFu;
    g_sameAmmoCount = 0;
    std::memset(g_traces, 0, sizeof(g_traces));
    g_crewTargetCallAt = -1000000;
    g_lastFriendlyFire = -1000000;
    g_orderPendingAt = 0;
    g_rowsInstalled = false;
    g_radioStats = RadioStats{};
    g_subtitleCount = 0;
    for (PendingSub& p : g_pendingSubs) p.used = false;
}

void RadioHear(uint32_t side, uint32_t phrase, const int32_t args[8]) {
    // The game looks each word up in a table of 512 clips and checks nothing.
    if (phrase >= 128) return;
    for (uint32_t i = 0, n = 0; i < 16; ++i) {
        const auto word = mem<uint32_t>(kPhraseTable + phrase * 0x40 + 4 * i);
        if (!(word & 0x7FFF)) break;
        if ((word & 0x8000) && (n >= 8 || (word & 0x7FFF) + uint32_t(args[n++]) >= 512)) return;
    }
    Hook_GameVoice(side, phrase, args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]);
}
bool RadioTroopLanding(uint32_t helicopter) {
    const uint8_t* helo = FindObject(static_cast<int32_t>(helicopter));
    const uint8_t* player = FindObject(PlayerId());
    if (!Enabled() || !helo || !player || SideOf(helo) == PlayerSide()) return true; // nothing to say
    if (Now() - g_platoonsBuiltAt > 100 || Now() < g_platoonsBuiltAt) RebuildPlatoons();
    const auto metres = [](const uint8_t* o, int at) { return Rd<int32_t>(o, at) / 256.f; };
    const float to[3] = {metres(helo, 0x40), metres(helo, 0x44) + 2, metres(helo, 0x48)};
    Platoon* best = nullptr;
    int slot = -1, nearest = 3500;
    for (int i = 0; i < g_platoonCount; ++i) for (int s = 0; s < 4; ++s) {
        if (!CanSpeak(&g_platoons[i], s)) continue;
        const uint8_t* v = FindObject(g_platoons[i].members[s]);
        const int d = DistMetres(v, helo);
        const float from[3] = {metres(v, 0x40), metres(v, 0x44) + 2.4f, metres(v, 0x48)};
        if (d >= nearest || !CoverSeesPoint(from, to, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(helo)))) continue;
        nearest = d; best = &g_platoons[i]; slot = s;
    }
    if (!best) return false;
    const float dx = to[0] - metres(player, 0x40), dz = to[2] - metres(player, 0x48);
    // Clock directions as the crews use them, from the player's hull. A positive heading turns to -x.
    const double off = std::remainder(std::atan2(-dx, -dz) - Rd<int32_t>(player, 0x4C) * (6.283185307179586 / 4294967296.), 6.283185307179586);
    const int dir = int(std::lround(-off / .78539816339)) & 7;
    const bool withDir = DirectionClipComplete(dir) || !RowAvailable(kPhContactNoDir);
    const int32_t tail[2] = {2, dir}; // troops
    Call* c = Enqueue(kPrioHeavyFire, withDir ? kPhContact : kPhContactNoDir, best, slot, tail, withDir ? 2 : 1, 0, "CONTACT, helicopter landing troops");
    if (!c) return false;
    std::snprintf(c->more, sizeof(c->more), "Hind landing troops %d m %s of you, grid %03d %03d.", int(std::lround(std::hypot(dx, dz) / 50)) * 50,
                  objectives::compass(dx, dz), int(to[0] / 100), int(to[2] / 100));
    g_lastContactReport = Now();
    // On the map as well, the way a crew reports what it sees.
    reinterpret_cast<Fwd8Fn>(0x457740)(helicopter, 0x47, 0, 0, 0, 0, 0, 0);
    LogPrintf("[RADIO] %s %d sees %08X land troops at %d m\n", CsName(best->cs), slot + 1, helicopter, nearest);
    return true;
}
void RadioArtilleryImpact(const uint8_t* round) { OnArtilleryImpact(round); }

void RadioOnMissionEnd() {
    tactics::end();
    tc_gun::reset();
    bailout::reset();
    action_cam::reset();
    LogPrintf("[RADIO] Mission summary: %u radio calls made, %u dropped\n", g_radioStats.callsSent, g_radioStats.callsDropped);
}

void RadioOnFrame() {
    threat::frame();
    tactics::frame();
    crew::frame();
    crew_loss::frame();
    tc_gun::frame();
    action_cam::frame();
    damage::frame();
    bailout::frame();
    if (!FindObject(PlayerId())) return;  // not in a mission scene
    if (!g_rowsInstalled) {
        g_rowsInstalled = true;
        InstallCustomRows();
    }
    // The game clock can restart between missions; keep our timestamps sane.
    if (Now() < g_lastSent) g_lastSent = -1000000;

    if (g_reqDump.exchange(false)) DumpUnits();
    if (g_reqTest.exchange(false)) PlayTestCall();
    if (Enabled()) {
        FlushCasreps();
        FlushFragoAck();
    }
    FlushPendingSubtitles();
    PumpQueue();  // when disabled, only F12 test calls are ever queued
    TraceContacts();
}

void RadioRequestUnitDump() { g_reqDump = true; }
void RadioRequestTestCall() { g_reqTest = true; }
void RadioGetStats(RadioStats& out) { out = g_radioStats; }

int RadioGetSubtitles(RadioSubtitle* out, int max) {
    int n = g_subtitleCount < max ? g_subtitleCount : max;
    int32_t now = Now();
    for (int i = 0; i < n; ++i) {
        out[i].text = g_subtitles[i].text;
        int32_t age = now - g_subtitles[i].tick;
        out[i].ageSeconds = age < 0 ? 0.0f : static_cast<float>(age) / 100.0f;
    }
    return n;
}

void RadioPushSubtitle(const char* text) {
    if (text && text[0]) AddSubtitle(text);
}

int32_t SpeechPlayQueued(uint32_t sender, int32_t phrase, const int32_t* args, int nargs, int32_t maxWait,
                         bool urgent, const char* subtitle) {
    int32_t a[8] = {};
    for (int i = 0; i < nargs && i < 8; ++i) a[i] = args[i];
    int32_t wait = SpeechTail(-1, urgent) + kSpeechGap - RealNow();
    int32_t start = -1;
    if (wait <= maxWait) {
        uint32_t busyBefore = SpeechBusyMask();
        reinterpret_cast<Fwd10Fn>(addr::PlayPhrase)(sender, static_cast<uint32_t>(phrase), a[0], a[1], a[2], a[3], a[4],
                                                    a[5], a[6], a[7]);
        int slot = NewSlot(busyBefore);
        if (slot >= 0) {
            start = QueueSlot(slot, urgent);
            if (subtitle && subtitle[0]) AddSubtitleAt(subtitle, start, slot);
            return start - RealNow();
        }
    }
    if (subtitle && subtitle[0]) AddSubtitle(subtitle);
    return -1;
}

void RadioObjectiveComplete(bool won) {
    if (!Enabled()) return;
    const int32_t phrase = won ? kPhObjective : kPhGoodJob;
    const uint8_t* player = FindObject(PlayerId());
    if (!player || !RowAvailable(phrase)) return;
    static const char* const kBattalion[] = { "Liberty", "Gunslinger", "Ripper" };
    const int32_t cs = std::clamp(Rd<int32_t>(player, 0x17C), 0, 23);
    const int32_t battalion = std::clamp(mem<int32_t>(0x486E54), 0, 2);
    int32_t args[2] = { cs % 6, cs };
    if (won) args[0] = args[1] = battalion;
    char text[160];
    std::snprintf(text, sizeof text, "All %s elements, this is %s six. %s", won ? kBattalion[battalion] : kCallsign[args[0]],
                  won ? kBattalion[battalion] : kCallsign[cs], won ? "Objectives achieved." : "Good job!");
    const uint32_t busyBefore = SpeechBusyMask();
    const int32_t delay = SpeechPlayQueued(PlayerSide(), phrase, args, 2, 1000, true, text);
    const int slot = NewSlot(busyBefore);
    // A slot's sounds are cut off at its end tick.
    if (slot >= 0) SlotEnd(slot) = TokenTick(slot, won ? 6 : 7) + (won ? 105 : 75);
    LogPrintf("[RADIO] objective call (phrase %d) in %d ms: %s\n", phrase, delay * 10, text);
}

bool SpeechCrewTalking(int32_t aheadTicks) {
    for (int i = 0; i < 8; ++i)
        if (SlotActive(i) && TokenTick(i, 0) <= RealNow() + aheadTicks && TalkEnd(i) > RealNow()) return true;
    return false;
}

int32_t g_pausedAt = 0;
void RadioOnPauseChanged(bool paused) {
    if (paused) { g_pausedAt = RealNow(); return; }
    // 0x4810C4 is wall time and is not advanced while paused; read the real clock afresh.
    using ClockFn = uint32_t(__cdecl*)();
    int32_t d = static_cast<int32_t>(reinterpret_cast<ClockFn>(0x438CB0u)()) - g_pausedAt;
    if (d <= 0 || d > 360000) return;
    for (int i = 0; i < 8; ++i) if (SlotActive(i)) ShiftSlot(i, d);
    for (PendingSub& p : g_pendingSubs) if (p.used && p.slot < 0) p.at += d;
}

void RadioSpawnShell(uint32_t yaw, uint32_t pitch, uint32_t x, uint32_t y, uint32_t z, uint32_t range,
                     uint32_t shooterVeh, uint32_t weapon, uint32_t moving) {
    Hook_SpawnShell(yaw, pitch, x, y, z, range, shooterVeh, weapon, moving);
}
} // namespace m1
