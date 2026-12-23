#pragma once
#include <cstdint>

namespace m1::smoke {

// Pure AI smoke-grenade decision at ApplyHit (0x409711 -> PopSmoke 0x408DF0).
// Stock v1.2 saved old td+0xB4, overwrote that slot with (old ^ new), and
// zeroed it on any new bit 0..6 phrase, turning the check into `if (td->dmg != 0)`.
// That popped a bank of 6 grenades on every hit (even 0-damage bounces) with no
// cooldown and no check of whether the crew could still shoot back.
constexpr int32_t kCooldownTicks = 1200; // 12 s between bank 1 and bank 2 (non-emergency)

// Matches vehicle_damage.cpp outOfAction(td, false): AI crew is about to abandon.
inline bool isOutOfAction(int aliveCrew, bool driverAlive, bool gunnerAlive, bool hasAmmo, uint32_t dmg) {
    if (aliveCrew < 2) return true;
    const bool moves = !(dmg & 3u) && driverAlive;
    return !moves && !(hasAmmo && gunnerAlive);
}

// Trucks, launchers on truck chassis, BRDM and MT-LB types carry no smoke grenades. Stock gives them to everything.
inline bool hasLaunchers(int unit) {
    switch (unit) {
    case 5: case 6: case 7: case 8: case 90:            // HMMWV and Avenger
    case 20: case 21: case 22: case 23:                 // MLRS and trucks
    case 24: case 25: case 26:                          // SA-3, radar, ZPU-23
    case 36: case 37: case 38: case 39: case 49: case 85: // MT-LB, BRDM, SA-13
    case 42: case 43: case 46: case 47: case 48:        // ZIL, missile and rocket trucks
        return false;
    default: return true;
    }
}

enum class Reason : uint8_t {
    No,
    Player,
    NoCommander,
    Abandoned,
    NoSmoke,
    Cooldown,
    CanFight,
    OnFire,
    OutOfAction,
    CantShootBack,
    PullingBack,
    CantSeeShooter,
    CantReachShooter,
    UnknownThreat,
    Doubtful,
};

inline const char* reasonName(Reason r) {
    switch (r) {
        case Reason::No:               return "no";
        case Reason::Player:           return "player";
        case Reason::NoCommander:      return "no_cmdr";
        case Reason::Abandoned:        return "abandoned";
        case Reason::NoSmoke:          return "no_smoke";
        case Reason::Cooldown:         return "cooldown";
        case Reason::CanFight:         return "can_fight";
        case Reason::OnFire:           return "on_fire";
        case Reason::OutOfAction:      return "out_of_action";
        case Reason::CantShootBack:    return "cant_shoot";
        case Reason::PullingBack:      return "pulling_back";
        case Reason::CantSeeShooter:   return "cant_see";
        case Reason::CantReachShooter: return "cant_reach";
        case Reason::UnknownThreat:    return "unknown_threat";
        case Reason::Doubtful:         return "doubtful";
    }
    return "?";
}

struct Context {
    bool     isPlayer            = false;
    bool     abandoned           = false; // lost or given up, nobody is in it
    bool     hasCommander        = false;
    bool     banksLeft           = false;
    bool     hasGunner           = false;
    bool     hasDriver           = false;
    int      aliveCrew           = 0;
    bool     hasAmmo             = false;
    uint32_t dmg                 = 0;     // td+0xB4: 0x01 track, 0x02 engine, 0x04 LRF, 0x08 thermal, 0x10 viewer, 0x20 comp, 0x40 GPS
    bool     dmgChanged          = false; // true when td+0xB4 changed from the vehicle's last seen hit
    bool     onFire              = false; // already burning or fire started by this hit
    bool     pullingBack         = false; // reversing or heading away from the threat
    bool     hasTarget           = false; // obj+0x88 != 0
    bool     knowsShooter        = false; // shooter is current target, recently spotted, or in clear LOS
    bool     cantSeeShooter      = false; // known shooter object with blocked LOS and not recently spotted
    bool     cantReachShooter    = false; // known shooter beyond remaining weapon reach
    bool     unknownThreat       = false; // no known shooter id (e.g. off-map artillery)
    bool     penetrated          = false; // armor score > 100
    bool     splash              = false; // blast/splash hit
    int32_t  sinceLastSmokeTicks = -1;    // < 0 if no bank fired yet
    int      roll                = 0;     // 0..99
};

struct Decision {
    bool   pop    = false;
    Reason reason = Reason::No;
};

inline Decision decide(const Context& c) {
    if (c.isPlayer)      return {false, Reason::Player};
    if (c.abandoned)     return {false, Reason::Abandoned};
    if (!c.hasCommander) return {false, Reason::NoCommander};
    if (!c.banksLeft)    return {false, Reason::NoSmoke};

    const bool outOfAction = isOutOfAction(c.aliveCrew, c.hasDriver, c.hasGunner, c.hasAmmo, c.dmg);

    // Fires and impending bailouts bypass the bank cooldown.
    if (c.onFire)    return {true, Reason::OnFire};
    if (outOfAction) return {true, Reason::OutOfAction};

    if (c.sinceLastSmokeTicks >= 0 && c.sinceLastSmokeTicks < kCooldownTicks) {
        return {false, Reason::Cooldown};
    }

    // Cannot shoot back (gunner dead or out of ammunition).
    if (!c.hasGunner || !c.hasAmmo) {
        return {true, Reason::CantShootBack};
    }

    // Tactical withdrawal or ambush by an unseen / unreachable threat.
    if (c.pullingBack)      return {c.roll < 75, c.roll < 75 ? Reason::PullingBack      : Reason::CanFight};
    if (c.cantSeeShooter)   return {c.roll < 75, c.roll < 75 ? Reason::CantSeeShooter   : Reason::CanFight};
    if (c.cantReachShooter) return {c.roll < 70, c.roll < 70 ? Reason::CantReachShooter : Reason::CanFight};
    if (c.unknownThreat && !c.hasTarget) {
        return {c.roll < 55, c.roll < 55 ? Reason::UnknownThreat : Reason::CanFight};
    }

    // Crew can still fight and knows the threat: hold smoke on routine hits and
    // harmless repeat bounces. Keep it occasional in doubtful cases.
    if (!c.penetrated && !c.dmgChanged) {
        return {false, Reason::CanFight};
    }

    const bool immobilized = (c.dmg & 0x03u) != 0 || !c.hasDriver;
    const bool opticsBad   = (c.dmg & 0x78u) != 0; // thermal, viewer, computer, GPS
    if (c.penetrated && (immobilized || opticsBad)) {
        return {c.roll < 20, c.roll < 20 ? Reason::Doubtful : Reason::CanFight};
    }
    if (c.penetrated || (c.dmgChanged && opticsBad && !c.splash)) {
        return {c.roll < 10, c.roll < 10 ? Reason::Doubtful : Reason::CanFight};
    }

    return {false, Reason::CanFight};
}

} // namespace m1::smoke
