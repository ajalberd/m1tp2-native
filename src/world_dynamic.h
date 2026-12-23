#pragma once
#include "foliage_3d.h"
#include "foliage_mesh.h"
#include <vector>

namespace m1 {

enum class WorldTheater : int {
    Auto          = 0,
    EuroTemperate = 1, // Poland, Mold, Vlad
    GulfOil       = 2, // Iraq / Kuwait (oilfields, pumpjacks, derricks, pipelines, burning wells)
    NorthAfrica   = 3, // Egypt, Lybia1, Lybia2, NTC (oasis palm groves & desert pipeline stations)
};

void WorldDynamicInstallHooks();
WorldTheater WorldDynamicGetTheater();
void WorldDynamicSetTheater(WorldTheater t);

// Phase A1: Amplify rolling hills & valleys in g_WorldHeights (65x65) while keeping lakes flat.
void WorldDynamicEnhanceRelief();

// Phase B1: Connect isolated towns in the active battle box with terrain-safe A* roads.
void WorldDynamicBuildRoadSpurs(TerrainQuery terrain);

// Phase B1b: Populate open valleys, hill crests & highway edges with farmsteads, hull-down berms & depots.
void WorldDynamicPopulateLandmarks(bool desert, TerrainQuery terrain);

// Phase B2: High-voltage transmission corridors (with forest cuts) & roadside utility poles.
unsigned BlastTexture(); // stock explosion frames, zero when the game art is missing
// Checksum of the relief, forests, towns, roads and added buildings of the loaded world.
uint32_t WorldDynamicGround();
void WorldInfraInit();
void WorldInfraShutdown();
bool WorldInfraReady();
void WorldInfraOnWorldLoaded(bool desert, TerrainQuery terrain);
// Earth banks stop rounds. Camouflage nets hide what is under them from distant observers.
bool WorldFieldworkBlocks(plants::Vec from, plants::Vec to, const plants::Vec* shooter, float& entry);
bool WorldFieldworkConceals(plants::Vec from, plants::Vec to);
// A power pole or pylon stands before the subject of a picture taken at from.
bool WorldPoleInPicture(plants::Vec from, plants::Vec subject);
bool WorldInfraInPowerlineCut(float xM, float zM);
void WorldInfraCollectCasters(plants::Vec eye, float range, std::vector<plants::Vec>& outVerts);
void WorldInfraDraw(const FoliageFrame& f, int& draws, int& triangles);

} // namespace m1
