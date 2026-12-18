#pragma once

namespace m1 {

void GlideGLInstallHooks();
void GlideGLShutdown();
void GlideApplySettings();
void GlideRepaintPaused(); // from the message pump while the game is paused
bool GlideIsHorPlusView();
bool GlideReplacesForests();
bool GlideSkipForestDecal(int type);
// Bracket the stock ground-decal list so blended decals draw in painter order and get terrain lighting.
void GlideBeginGroundDecals();
void GlideEndGroundDecals();
const char* GlideGetViewName(int viewId);
void GlideNotifyPlayerMainGunFired();

} // namespace m1
