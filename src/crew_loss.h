#pragma once
#include "crew.h"

// Somebody in the player's own tank is down: another man of the crew says who, and what it means for the tank.
namespace m1::crew_loss {
enum { C = 1 << crew::Commander, G = 1 << crew::Gunner, D = 1 << crew::Driver, L = 1 << crew::Loader };

struct Call {
    const char* clip; // as in SpatialAudioPlayVoiceFile
    const char* text; // subtitle
};
struct Calls {
    Call call[4]{};
    int count = 0;
    void add(const char* clip, const char* text) { call[count++] = {clip, text}; }
};

// The men alive before and now. The turret stands still only when both the gunner and the commander are down: either of
// them can lay the gun (0x435957). Nobody replaces the driver.
constexpr Calls calls(int before, int now, bool russian) {
    Calls out;
    const int lost = before & ~now;
    if (!now || !lost) return out;
    const bool commander = now & C, gunner = now & G;
    if ((lost & (C | G)) && !commander && !gunner) {
        if (now & D) russian ? out.add("ru/drv_no_crew", "Driver: No gunner! No commander! Nobody on the gun!")
                             : out.add("turret_dead.wav", "Driver: Gunner and commander down! Turret's dead!");
        return out;
    }
    if (lost & G) {
        russian ? out.add("ru/cmd_gnr_lost+cmd_have_gun", "Commander: We lost the gunner! I take the gun!")
                : (out.add("gunner_down.wav", "Commander: Gunner's down!"), out.add("i_have_gun.wav", "Commander: I've got the gun!"));
    }
    if (lost & C) out.add(russian ? "ru/gnr_tc_hit" : "tc_hit.wav", russian ? "Gunner: Commander is hit!" : "Gunner: Commander's hit!");
    if (lost & D) {
        if (!commander) out.add(russian ? "ru/gnr_drv_hit" : "driver_down_g.wav", russian ? "Gunner: Driver is hit!" : "Gunner: Driver's down!");
        else if (russian) out.add("ru/cmd_drv_hit+cmd_no_move", "Commander: Driver is hit! We cannot move!");
        else out.add("driver_down.wav", "Commander: Driver's down!"), out.add("cant_move.wav", "Commander: We can't move!");
    }
    if ((lost & L) && !russian && out.count < 4)
        out.add(commander ? "loader_down.wav" : "loader_down_g.wav", commander ? "Commander: Loader's down!" : "Gunner: Loader's down!");
    return out;
}

void frame();
void reset();
void turretTried(); // the player moves the mouse in the sight and nobody is left to turn the turret
} // namespace m1::crew_loss
