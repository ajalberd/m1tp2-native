#pragma once

namespace m1 {

void GlideGLInstallHooks();
void GlideGLShutdown();
void GlideApplySettings();
void GlideRepaintPaused(); // from the message pump while the game is paused
bool GlideIsHorPlusView();
bool GlideReplacesForests();
bool GlideSkipForestDecal(int type);
// The road builder uses material 11 for both classes, so the list guard
// passes the original road class separately from the game's material.
enum class GroundLayer { Ordinary, MinorRoad, Highway, Crater };
void GlideSetGroundLayer(GroundLayer layer);
void GlideBeginGroundDecals();
void GlideEndGroundDecals();
const char* GlideGetViewName(int viewId);
void GlideNotifyPlayerMainGunFired();

} // namespace m1
