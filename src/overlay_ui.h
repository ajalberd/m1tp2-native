#pragma once
#include <SDL3/SDL.h>

namespace m1 {

void OverlayInit(SDL_Window* window, SDL_GLContext glCtx);
void OverlayShutdown();
bool OverlayIsOpen();
void OverlayToggle();
// Returns true if the event was consumed by the Recomp menu
bool OverlayHandleEvent(const SDL_Event& ev);
// Renders Campaign Intel HUD, optional FPS HUD, and the F12 Dear ImGui Recomp Menu
void OverlayRender(int winW, int winH);
// Runs the dedicated Pre-Briefing "SELECT CAMPAIGN OPERATION" modal screen.
// Returns true if the player accepted an operation (proceed to OPS ORDERS briefing), false if cancelled.
bool OverlayRunMissionSelectModal();
bool OverlayRunCampaignUpdateModal();
void OverlayShowToast(const char* msg, uint32_t durationMs = 2200);

} // namespace m1
