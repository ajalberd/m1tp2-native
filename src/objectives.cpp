#include "objectives.h"
#include "common.h"
#include "campaign_hud.h"
#include "net_lan.h"
#include "overlay_ui.h"
#include "patch.h"
#include "proving_grounds.h"
#include "radio_chatter.h"
#include "strongpoint.h"
#include "campaign_spending.h"
#include <string>

namespace m1::objectives {
namespace {
constexpr uint32_t kScore = 0x40eb20, kDrawObjective = 0x455600, kDrawShape = 0x4554b0, kDrawMapUnits = 0x431900;
constexpr uint32_t kNextCheck = 0x4810f4, kBlueWon = 0x87aa90, kPlayerWon = 0x87a590, kPlatoonDead = 0x46edf4;
constexpr float unitsPerGrid = 25600;

unsigned lastLook = 0;
Line line;
bool breaking = false, broken = false, halfTold = false, mostTold = false;
unsigned warned = 0, lastComing = 0;

bool valid(uint32_t p) { return p >= 0x10000 && p < 0x80000000; }
struct Count { int inside = 0, ours = 0; };

// Same tests as the stock scoring: vehicles only, alive while the low byte is set.
template <class F> void vehicles(F f) {
    const int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const auto p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (!valid(p) || mem<int>(p + 0x38) != 1) continue;
        const auto td = mem<uint32_t>(p + 0x288);
        if (!valid(td)) continue;
        const auto flags = mem<uint32_t>(td + 0x30), side = flags & 0xc000;
        if (side == 0x8000 || side == 0x4000) f(p, side == 0x8000, (flags & 0xff) != 0);
    }
}
Count look(const Goal& g) {
    Count c;
    vehicles([&](uint32_t p, bool blue, bool alive) {
        if (!alive || std::hypot(mem<int>(p + 0x40) - g.gx * unitsPerGrid, mem<int>(p + 0x48) - g.gz * unitsPerGrid) > radius * unitsPerGrid) return;
        ++(blue ? c.ours : c.inside);
    });
    return c;
}
// Name, distance and direction of the next goal from the player's tank.
std::string nextText() {
    const int i = now.next(planned);
    if (i < 0) return {};
    const auto& g = planned.goals[i];
    char text[96];
    std::snprintf(text, sizeof text, "%d %s", i + 1, g.name);
    vehicles([&](uint32_t p, bool, bool) {
        if (mem<unsigned>(p) != mem<unsigned>(addr::g_PlayerVehicleId)) return;
        const float dx = g.gx * unitsPerGrid - mem<int>(p + 0x40), dz = g.gz * unitsPerGrid - mem<int>(p + 0x48);
        std::snprintf(text, sizeof text, "%d %s, %.1f km %s", i + 1, g.name, double(std::hypot(dx, dz) / 256000), compass(dx, dz));
    });
    return text;
}
void announce(int i) {
    const auto& g = planned.goals[i];
    std::string text = "Objective " + std::to_string(i + 1) + " complete: ";
    if (g.kind == Kind::Main) text += std::string(g.name) + (planned.hold ? " held. Mission won" : " taken. Mission won") +
        (planned.sites() && !planned.hold ? ", " + worth(planned, i) : std::string()) + ".";
    else if (g.kind == Kind::Bunkers) text += "bunkers destroyed.";
    else text += std::string(g.name) + " clear, " + worth(planned, i) + ".";
    if (now.all(planned)) text += "\nAll objectives complete.";
    else text += (now.banked ? "\nEnd the mission here or push on: " : "\nNext: ") + nextText();
    if (g.kind == Kind::Main && !now.all(planned) && planned.sites())
        text += "\nLose the platoon and the sector stays contested." + (NetLanSessionActive() ? std::string() :
                "\nCtrl+A calls an ammo truck, " + std::to_string(dynamic::spending::kResupplyCp) + " CP.");
    OverlayShowToast(text.c_str(), g.kind == Kind::Main ? 14000 : 10000);
    // The game itself says "objectives achieved" as the battle ends, so the last one gets the other line.
    RadioObjectiveComplete(g.kind == Kind::Main && !now.all(planned));
    LogPrintf("[OBJECTIVES] %d/%d complete: %s (banked=%d) at %.0f s\n", now.completed(), planned.count, g.name,
              now.banked ? 1 : 0, mem<unsigned>(addr::g_GameTicks) / 100.);
    // Let the game offer the way out soon after the last one.
    if (now.all(planned)) mem<unsigned>(kNextCheck) = mem<unsigned>(addr::g_GameTicks) + 400;
}
// Shooting the garrison up counts, even if nobody drives there.
void announceDamage() {
    for (int i = 0; i < planned.count; ++i) if (planned.goals[i].kind == Kind::Site && !now.done[i]) {
        char text[160];
        std::snprintf(text, sizeof text, "%s: %d destroyed, %d CP.\nDestroy the rest and drive there to take it.",
                      planned.goals[i].name, now.hit, damageCp);
        OverlayShowToast(text, 8000);
        LogPrintf("[OBJECTIVES] %s: garrison %d/%d destroyed\n", planned.goals[i].name, now.hit, now.garrison);
    }
}
void complete(int i) {
    now.done[i] = true;
    if (planned.goals[i].kind == Kind::Main) now.banked = true;
    announce(i);
}
// The host scores a co-op battle.
bool follower() { return NetLanSessionActive() && !NetLanIsHost(); }
void check() {
    int dead = 0, total = 0, enemies = 0, guards = 0, guardsLeft = 0, onWay = 0;
    const int post = planned.main();
    const unsigned t = mem<unsigned>(addr::g_GameTicks);
    vehicles([&](uint32_t p, bool blue, bool alive) {
        if (blue) return;
        enemies += alive;
        const int slot = mem<int>(p + 0x17c);
        if (slot >= callsign && slot < callsign + perSite * maxGoals) { ++guards; guardsLeft += alive; return; }
        ++total;
        dead += !alive;
        // Whoever drives, or stands within reach of the line. Not one that can't move any more.
        if (alive && post >= 0 && !(mem<unsigned>(mem<unsigned>(p + 0x288) + 0xb4) & 3))
            onWay += std::abs(mem<int>(p + 0x70)) >= 512 ||
                    std::hypot(mem<int>(p + 0x40) - planned.goals[post].gx * unitsPerGrid,
                               mem<int>(p + 0x48) - planned.goals[post].gz * unitsPerGrid) < comingM * 256;
    });
    // The enemy spawns over the first moments.
    if (!total) return;
    if (planned.push && !now.banked && !halfTold && dead * 2 >= total) {
        halfTold = true;
        LogPrintf("[OBJECTIVES] Half of the attack destroyed, %d/%d\n", dead, total);
        OverlayShowToast("Half of the attack is destroyed. Hold on, there are more coming.", 6000);
    }
    if (onWay) lastComing = t;
    const bool coming = onWay || (lastComing && t - lastComing < 1000); // a moment's halt is not the end of it
    if (planned.push && !now.banked && !mostTold && coming && dead * 100 >= total * beatenShare) {
        mostTold = true;
        LogPrintf("[OBJECTIVES] Most of the attack destroyed, %d/%d, %d still coming\n", dead, total, onWay);
        OverlayShowToast("Most of the attack is destroyed. Stop the last of them.", 6000);
    }
    const bool half = now.halved();
    if (planned.hold) {
        now.garrison = std::max(now.garrison, guards);
        now.hit = now.garrison - guardsLeft;
    }
    for (int i = 0; i < planned.count; ++i) {
        if (now.done[i]) continue;
        const auto& g = planned.goals[i];
        bool won = !enemies;
        if (g.kind == Kind::Bunkers) won |= strongpoint::cleared();
        else {
            const auto c = look(g);
            won |= g.kind == Kind::Main ? (planned.push ? attackBeaten(c.inside, dead, total, int(t / 100), coming)
                                                       : mainTaken(c.inside, dead, total)) : !c.inside && c.ours && !(planned.hold && guardsLeft);
        }
        if (won) complete(i);
    }
    if (now.halved() && !half) announceDamage();
}
// Too many of them on the line and too few of us left: the platoon falls back and the sector is lost.
void watchLine() {
    const int main = planned.main();
    if (!planned.push || now.banked || broken || main < 0) return;
    const unsigned t = mem<unsigned>(addr::g_GameTicks);
    int alive = 0;
    vehicles([&](uint32_t, bool blue, bool living) { alive += blue && living; });
    const int inside = look(planned.goals[main]).inside;
    const auto state = line.update(int(t / 100), inside, alive);
    if (state == Line::Holds) {
        if (breaking) LogPrintf("[OBJECTIVES] The line holds again: %d enemy vehicles on it, %d/%d of ours left\n", inside, alive, line.ours);
        breaking = false;
    } else if (!breaking) {
        breaking = true;
        LogPrintf("[OBJECTIVES] The line is breaking at %u s: %d enemy vehicles on it, %d/%d of ours left\n", t / 100, inside, alive, line.ours);
        if (!warned || t - warned > 1500) {
            OverlayShowToast("The line is breaking! Throw them back within 30 seconds.", 8000);
            warned = t;
        }
    }
    if (state != Line::Broken) return;
    broken = true;
    LogPrintf("[OBJECTIVES] The line is lost at %u s: %d enemy vehicles on it, %d/%d of ours left\n", t / 100, inside, alive, line.ours);
    OverlayShowToast("The line is lost. Fall back!", 9000);
    if (!follower()) reinterpret_cast<void(__cdecl*)()>(0x40f230)(); // the stock end of a battle, ten seconds from now
}
void score(bool final) {
    reinterpret_cast<void(__cdecl*)()>(kScore)();
    if (!active()) return;
    const bool stock = mem<int>(kBlueWon) != 0;
    if (!follower()) check();
    else if (!now.banked) { mem<int>(kBlueWon) = mem<int>(kPlayerWon) = 0; return; }
    // The stock rule can be met first, when a mission doesn't ask for a clear circle.
    // Not in a full attack, where the stock half is only the first wave.
    if (const int i = planned.main(); stock && !planned.push && !follower() && i >= 0 && !now.done[i]) complete(i);
    if (!now.banked) {
        if (planned.push) mem<int>(kBlueWon) = mem<int>(kPlayerWon) = 0;
        return;
    }
    // Hold back the "mission complete" question while there is more to do. Leaving, or losing
    // the platoon, still counts as a win.
    const bool win = final || now.all(planned) || mem<int>(kPlatoonDead);
    mem<int>(kBlueWon) = mem<int>(kPlayerWon) = win;
    if (final) LogPrintf("[OBJECTIVES] Battle over with %d/%d complete, the win stands\n", now.completed(), planned.count);
}
void __cdecl periodicScore() { score(false); }
void __cdecl finalScore() { score(true); }

// The stock map only marks the objective in one of its modes. Ours has a circle at the true
// size and a number for each objective left, in all of them.
struct Line { int width, x0, z0, x1, z1; };
void drawGoals(void* surface) {
    static int color = 0;
    const auto* palette = &mem<uint8_t>(addr::g_Palette768);
    for (int i = 1, best = 1 << 30; i < 256; ++i) {
        const int r = palette[i * 3] - 255, g = palette[i * 3 + 1] - 236, b = palette[i * 3 + 2] - 60;
        if (const int d = r * r + g * g + b * b; d < best) { best = d; color = i; }
    }
    auto draw = [&](const Goal& g, const Line* lines) {
        reinterpret_cast<void(__cdecl*)(void*, int, int, const Line*, int, int)>(kDrawShape)(
            surface, int(g.gx * unitsPerGrid), int(g.gz * unitsPerGrid), lines, 0, color);
    };
    constexpr int segments = 32, w = 28000, h = 48000;
    static Line circle[segments + 1]{};
    if (!circle[0].width) for (int i = 0; i < segments; ++i) {
        auto at = [](int k, bool z) {
            const float a = k * 6.2831853f / segments;
            return int((z ? std::sin(a) : std::cos(a)) * radius * unitsPerGrid);
        };
        circle[i] = {1, at(i, false), at(i, true), at(i + 1, false), at(i + 1, true)};
    }
    static const Line digits[maxGoals][6] = {
        {{2, 0, -h, 0, h}, {2, 0, -h, -w / 2, -h / 2}},
        {{2, -w, -h, w, -h}, {2, w, -h, w, 0}, {2, w, 0, -w, 0}, {2, -w, 0, -w, h}, {2, -w, h, w, h}},
        {{2, -w, -h, w, -h}, {2, w, -h, w, h}, {2, w, h, -w, h}, {2, w, 0, -w, 0}},
    };
    for (int i = 0; i < planned.count; ++i) if (!now.done[i]) {
        draw(planned.goals[i], circle);
        draw(planned.goals[i], digits[i]);
    }
}
void __cdecl drawObjective(void* surface, int side) {
    if (!active() || side != 0x8000) reinterpret_cast<void(__cdecl*)(void*, int)>(kDrawObjective)(surface, side);
}
void __cdecl drawMapUnits(void* surface, int who) {
    if (active()) drawGoals(surface);
    reinterpret_cast<void(__cdecl*)(void*, int)>(kDrawMapUnits)(surface, who);
}
} // namespace

bool active() { return planned.count && !range::active() && (CampaignIsActive() || follower()); }
bool banked() { return planned.count && now.banked; }
void newBattle() {
    now = {};
    lastLook = warned = lastComing = 0;
    line = {};
    breaking = broken = halfTold = mostTold = false;
}

void follow(const Plan& plan, const Progress& progress) {
    const bool known = planned.count == plan.count;
    const auto before = now;
    planned = plan;
    now = progress;
    for (int i = 0; known && i < plan.count; ++i) if (now.done[i] && !before.done[i]) announce(i);
    if (known && now.halved() && !before.halved()) announceDamage();
}

void frame() {
    if (!active() || !g_stats.inGlide3D || now.all(planned) || (follower() && !planned.push)) return;
    const unsigned t = mem<unsigned>(addr::g_GameTicks);
    if (t < 500) { lastLook = 0; return; }
    if (t < lastLook + 100) return;
    lastLook = t;
    if (!follower() && !broken) check();
    watchLine();
}

void installHooks() {
    const bool ok = InstallCallVerified(0x40f314, kScore, reinterpret_cast<void*>(&periodicScore)) &&
                    InstallCallVerified(0x40f23e, kScore, reinterpret_cast<void*>(&finalScore)) &&
                    InstallCallVerified(0x455bf6, kDrawObjective, reinterpret_cast<void*>(&drawObjective)) &&
                    InstallCallVerified(0x455c09, kDrawMapUnits, reinterpret_cast<void*>(&drawMapUnits));
    LogPrintf("[OBJECTIVES] Hooks %s\n", ok ? "installed" : "incomplete");
}
} // namespace m1::objectives
