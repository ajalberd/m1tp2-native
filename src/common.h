#pragma once

#include <cstdint>
#include <cstddef>
#include <cstdio>

namespace m1 {

namespace addr {
    // WinMain & Window / Input
    constexpr uint32_t WinMain              = 0x4116A0;
    constexpr uint32_t LoadGlide2x          = 0x411720;
    constexpr uint32_t CreateGameWindow     = 0x412390;
    constexpr uint32_t WndProc              = 0x412430;
    constexpr uint32_t SysCharHandler       = 0x412790;
    constexpr uint32_t SetLastKey           = 0x4127C0;
    constexpr uint32_t MsgPump              = 0x412840;
    constexpr uint32_t PushChar             = 0x411620;
    constexpr uint32_t PlaySmacker          = 0x4196C0;
    constexpr uint32_t MouseHandler         = 0x41AD50;
    constexpr uint32_t GameShutdown         = 0x434490;
    constexpr uint32_t IntroCallMps         = 0x4344FB; // video\mps.smk
    constexpr uint32_t IntroCallMain        = 0x43450E; // video\intro.smk
    constexpr uint32_t IntroCallCredits     = 0x434521; // video\credits.smk
    constexpr uint32_t GlideUpdatePalette   = 0x4239B0;
    constexpr uint32_t GlideInitEntry       = 0x423100;
    constexpr uint32_t D3DInitCallSite      = 0x41DE37;

    // DirectDraw 2D layer
    constexpr uint32_t ddRestore            = 0x410050;
    constexpr uint32_t ddLock               = 0x410060;
    constexpr uint32_t ddUnlock             = 0x4100D0;
    constexpr uint32_t ddGetSurfacePtr      = 0x410120;
    constexpr uint32_t ddFlipToGDISurface   = 0x410180;
    constexpr uint32_t ddFlip               = 0x410190;
    constexpr uint32_t ddBlit               = 0x4101E0;
    constexpr uint32_t ddBlast              = 0x410280;
    constexpr uint32_t ddWaitBltStatus      = 0x410360;
    constexpr uint32_t ddWaitVBlank         = 0x410380;
    constexpr uint32_t ddCreate             = 0x410510;
    constexpr uint32_t ddSetMode            = 0x410590;
    constexpr uint32_t ddGetPalette         = 0x410880;
    constexpr uint32_t ddSetPalette         = 0x410920;
    constexpr uint32_t ddSetPaletteRange    = 0x410A30;
    constexpr uint32_t ddShutdownAll        = 0x410AE0;
    constexpr uint32_t ddReleaseSurfaces    = 0x410B60;
    constexpr uint32_t ddReleaseAll         = 0x410BB0;

    // Smacker helper
    constexpr uint32_t SmackerGetPixelFmt   = 0x419920;

    // Tracked allocator & CRT free
    constexpr uint32_t TrackedAlloc         = 0x411500;
    constexpr uint32_t TrackedFree          = 0x411550;
    constexpr uint32_t TrackedFreeGen       = 0x411590;
    constexpr uint32_t TrackedIncGen        = 0x4115D0;
    constexpr uint32_t TrackedGetGen        = 0x4115E0;
    constexpr uint32_t TrackedFreeCurGen    = 0x4115F0;
    constexpr uint32_t GlideInitBadFreeCall = 0x423263;
    constexpr uint32_t CrtFree              = 0x45C730;
    constexpr uint32_t CrtSbhFindBlock      = 0x45FBD0;
    constexpr uint32_t CrtSbhFreeBlock      = 0x45FC30;
    constexpr uint32_t g_CrtHeapHandle      = 0x88E354;
    constexpr uint32_t CrtExit              = 0x45CD50;

    // WinMM Joystick IAT & state
    constexpr uint32_t IatJoyGetPosEx       = 0x88F430;
    constexpr uint32_t IatJoyGetDevCapsA    = 0x88F434;
    constexpr uint32_t g_JoyInitState       = 0x4D95C4;

    // Frame Timing & 100 FPS High-Precision Timer
    constexpr uint32_t GetTicks10ms         = 0x438CB0; // stock: GetTickCount() / 10 (15.6ms Win32 quantum)
    constexpr uint32_t PatchFrameCapImm     = 0x41E386; // imm8 in `83 F8 01 7E E9` (cmp eax, 1; jle) -> 0x00 = 100 FPS

    // MPSSNDR.DLL Audio Wrapper & Function Table
    constexpr uint32_t SndLoad              = 0x449C10; // calls [0x571478] LoadSnd(slot, path, params)
    constexpr uint32_t SndPlay              = 0x449C60; // calls [0x571484] PlaySnd(slot, params)
    constexpr uint32_t SndSetVol            = 0x449CF0; // calls [0x5714A0] SetVol(slot, vol 0..400)
    constexpr uint32_t g_SndInitState       = 0x4D9580; // 0=uninit, 1=active, 2=paused
    constexpr uint32_t g_SndFnLoad          = 0x571478;
    constexpr uint32_t g_SndFnPlay          = 0x571484;
    constexpr uint32_t g_SndFnSetVol        = 0x5714A0;

    // Catalog / VFS & CRT File I/O
    constexpr uint32_t CatalogFindEntry      = 0x4270D0;
    constexpr uint32_t CatalogLookup         = 0x427120;
    constexpr uint32_t CrtFsopen             = 0x45C530;
    constexpr uint32_t CrtFopen              = 0x45C560;
    constexpr uint32_t g_CatalogSlotBase     = 0x875A60;

    // Draw Distance, LOD, 3DZ Widescreen Cull & Unit Data Table
    constexpr uint32_t PatchDrawRadiusImm    = 0x4447D6; // mov eax, imm32 (stock 0x7D000 + 0x177000 = 2.0 km)
    constexpr uint32_t Patch3dzCullTail      = 0x44DF1D; // tail of 0x44DEC0 after camX/Y/Z computed (replaces 32-bit shl-9 overflow cull)
    constexpr uint32_t Get3dzModelData       = 0x44D8F0; // uint8_t* __cdecl Get3dzModelData(int modelId)
    constexpr uint32_t CallGet3dzModelData   = 0x44E681; // call 0x44D8F0 inside 0x44E660 (guard corrupt .3dz numMats > 5 stack overflow, e.g. stock tree_5.3dz!)
    constexpr uint32_t Render3dzBytecode     = 0x44D950; // void __cdecl Render3dzBytecode(void* drawCtx)
    constexpr uint32_t CallRender3dzBytecode = 0x44E6F5; // call 0x44D950 inside 0x44E660 (guard bogus ctx+0x58 angle ptr)
    constexpr uint32_t g_3dzCullCtxPtr       = 0x565A1C; // active 3DZ render context pointer
    constexpr uint32_t g_3dzPosShift         = 0x4D9BBC; // right-shift applied to 3DZ world delta
    constexpr uint32_t g_TerrainLodStep      = 0x4AFF2C; // stock 179200 (0x2BC00)
    constexpr uint32_t g_UnitTypeTable       = 0x479A80; // 94 UnitType structs, stride 0x80
    constexpr int      kUnitTypeCount        = 94;
    constexpr size_t   kUnitTypeStride       = 0x80;

    // Tactical map and terrain
    constexpr uint32_t DrawMapTerrain         = 0x454AE0; // void __cdecl DrawMapTerrain(surf, wx, wz, scale, view), height-shaded ground
    constexpr uint32_t CallDrawMapTerrain1    = 0x435834; // call 0x454AE0 (tactical map / IVIS view)
    constexpr uint32_t CallDrawMapTerrain2    = 0x455BB4; // call 0x454AE0 (battleplanner / main 2D map)
    constexpr uint32_t MapTerrainHeight       = 0x43F080; // int __cdecl TerrainHeight(x, z)
    constexpr uint32_t CallMapTerrainHeight1  = 0x454BAB; // call 0x43F080 inside DrawMapTerrain
    constexpr uint32_t CallMapTerrainHeight2  = 0x424BCD; // call 0x43F080 inside its 16-bit variant
    constexpr uint32_t g_MapHeightRamp        = 0x565960; // uint8[64] palette indices, only the first 32 are used
    constexpr uint32_t DrawMapOverlayPoly     = 0x4547B0; // void __cdecl DrawMapOverlayPoly(surf, MapPoly*, wx, wz, scale, isNight)
    constexpr uint32_t DrawMapOverlays        = 0x454950; // void __cdecl DrawMapOverlays(surf, wx, wz, scale, isNight)
    constexpr uint32_t CallDrawMapPoly1       = 0x454A06; // call 0x4547B0 inside DrawMapOverlays (lower tri list)
    constexpr uint32_t CallDrawMapPoly2       = 0x454A31; // call 0x4547B0 inside DrawMapOverlays (upper tri list)
    constexpr uint32_t CallDrawMapOverlays1   = 0x435842; // call 0x454950 (tactical map / IVIS view)
    constexpr uint32_t CallDrawMapOverlays2   = 0x455BC7; // call 0x454950 (battleplanner / main 2D map)
    constexpr uint32_t g_WorldOriginX         = 0x4978E4; // int32 battlefield origin X (256 units/m)
    constexpr uint32_t g_WorldOriginZ         = 0x4978E8; // int32 battlefield origin Z (256 units/m)
    constexpr uint32_t g_WorldTileSize        = 0x4978F4; // int32 tile size (0x2EE00 = 192000 = 750m)
    constexpr uint32_t g_WorldTerrainGrid     = 0x49BF28; // int32[64*64*2] (lowerTri, upperTri) terrain types (6=forest, 7=water)

    constexpr uint32_t g_WorldHeights       = 0x497900; // 65x65 vertex grid
    constexpr uint32_t g_WorldMinHeight     = 0x4B0130; // int32 lowest vertex height in active 65x65 slice (2D contour base)
    constexpr uint32_t g_BattleMinX         = 0x4B0134; // int32 active mission battle box min X (256 units/m)
    constexpr uint32_t g_BattleMaxX         = 0x4B0138; // int32 active mission battle box max X
    constexpr uint32_t g_BattleMinZ         = 0x4B013C; // int32 active mission battle box min Z
    constexpr uint32_t g_BattleMaxZ         = 0x4B0140; // int32 active mission battle box max Z
    constexpr uint32_t g_TreerunGrid        = 0x4A7F28; // pairs: edge along Z, edge along X
    constexpr uint32_t g_RoadCount          = 0x4B01C8; // int32 road segments stored in g_RoadSegments (max 4096)
    constexpr uint32_t g_RoadSegments       = 0x73BDE0; // 4096 x 20-byte {x1, z1, x2, z2, type} road segments
    constexpr uint32_t g_BuildingPool       = 0x67DF50; // 3000 records of 72 bytes
    constexpr uint32_t g_BuildingCount      = 0x4B8DF0;
    constexpr uint32_t g_TownCount          = 0x4B01CC;
    constexpr uint32_t g_TownList           = 0x671610;
    constexpr uint32_t CallOpenObjectsTxt   = 0x40C51F; // call 0x45C560 opening objects.txt (after height/terrain/treerun/world.txt)
    constexpr uint32_t CallAddRoadFromFile  = 0x40C5A8; // call 0x444F40 inside objects.txt ROAD loader
    constexpr uint32_t AddRoadFromFile      = 0x444F40; // void __cdecl AddRoadFromFile(type, x1, z1, x2, z2)
    constexpr uint32_t g_CameraPosition     = 0x4B0158;
    constexpr uint32_t g_CameraZoom         = 0x4B0170;
    constexpr uint32_t g_SkyPreset          = 0x46E954; // SKY entry selected by the mission
    constexpr uint32_t g_SkyColor           = 0x4B01A8; // packed SKY RGB from Tiles.txt
    constexpr uint32_t g_SkyFogStart        = 0x4B019C; // W units
    constexpr uint32_t g_WorldNight         = 0x4B018C;
    constexpr uint32_t g_CameraThermal      = 0x4D9BD0;
    constexpr uint32_t g_ThermalPolarity    = 0x489C84; // 0 = white-hot (stock default), 1 = black-hot; W flips (0x4385B9)
    constexpr uint32_t ThermalPalettePolarityRead1 = 0x434782; // mov eax,[g_ThermalPolarity] -> picks thermal palette
    constexpr uint32_t ThermalPalettePolarityRead2 = 0x43482B; // same, second thermal palette load path
    constexpr uint32_t g_WorldSkyRGB        = 0x518150 + 225 * 3;
    constexpr uint32_t g_CameraMatrix       = 0x4FC020; // column-major, Q14, includes zoom
    constexpr uint32_t DrawWorld            = 0x4447B0;
    constexpr uint32_t DrawTreeWall         = 0x443420;
    constexpr uint32_t SpawnSmokeEffect     = 0x418C80; // int32_t __cdecl SpawnSmokeEffect(void* veh, int32_t x, int32_t y, int32_t z, int32_t kind)
    constexpr uint32_t CallFireWeaponMuzzle = 0x416605; // call 0x418C80 inside FireWeapon (0x416290)

    // Dynamic Campaign Engine
    constexpr uint32_t ShowCampaignMap       = 0x4010E0;
    constexpr uint32_t RenderOpsOrdersSurface= 0x427540;
    constexpr uint32_t ShowBriefingScreen    = 0x4276F0;
    constexpr uint32_t SelectServiceDialog   = 0x452F70;
    constexpr uint32_t CampaignMainLoop      = 0x429260;
    constexpr uint32_t CampaignPreBattle     = 0x429360;
    constexpr uint32_t CampaignPostBattle    = 0x429CA0;
    constexpr uint32_t CampaignGetWinPermille= 0x429F60;
    constexpr uint32_t UpdatePlayerFront     = 0x42A200;
    constexpr uint32_t CallRenderOpsOrders   = 0x427873; // call 0x427540 inside ShowBriefingScreen (renders yellow OPORD text)
    constexpr uint32_t CallAiFrontWinPct     = 0x42A395; // call 0x429F60 missing / 10 in SimulateOtherFronts!
    constexpr uint32_t CallSelectService     = 0x44A229; // call 0x452F70 New Platoon / Select Service popup
    constexpr uint32_t CallShowBriefing      = 0x429381; // call 0x4276F0 inside CampaignPreBattle (after battle.txt write)
    constexpr uint32_t CallCampPostBattle1   = 0x4292BF; // call 0x429CA0 inside CampaignMainLoop
    constexpr uint32_t CallCampPostBattle2   = 0x4293D9; // call 0x429CA0 inside CampaignPreBattle post-battle helper
    constexpr uint32_t CallShowCampMap1      = 0x4292E6;
    constexpr uint32_t CallShowCampMap2      = 0x429400;
    constexpr uint32_t CallCampPreBattle1    = 0x422F3F;
    constexpr uint32_t CallCampPreBattle2    = 0x42928C;
    constexpr uint32_t CallCampPreBattle3    = 0x452A2D;
    constexpr uint32_t CallCampMainLoop1     = 0x41E84B;
    constexpr uint32_t CallCampMainLoop2     = 0x41E86D;
    constexpr uint32_t CallCampMainLoop3     = 0x44A479;
    constexpr uint32_t g_FrontDataPtrs       = 0x873830; // 4 pointers to RED/GREEN/YELLOW/BLUE.DAT

    // 3D Projection & Frustum Culling
    constexpr uint32_t ClassifyFrustumVertex = 0x4599ED;
    constexpr uint32_t Project3DVertex       = 0x459A5D;
    constexpr uint32_t PatchGlideSubpixelXY  = 0x424123; // 58 bytes to 0x42415D: replace integer 640x480 fild with true float sub-pixel XY!
    constexpr uint32_t PatchGlidePolySideClip= 0x433143; // after near-Z clip in 0x432FF0; skip hardcoded +-45 deg |x|<=z/|y|<=z clip -> jmp 0x43361C

    // Gunnery Mouse Aim & Ballistic Dynamic Lead Hooks
    constexpr uint32_t MouseToStick          = 0x434980;
    constexpr uint32_t CallGunnerMouseStick  = 0x43594F; // call 0x434980 inside GPS/GAS sight input
    constexpr uint32_t CallStabYawMulDiv     = 0x41705D; // call 0x45B58B stabilized turret yaw delta
    constexpr uint32_t CallStabPitchMulDiv   = 0x4170A1; // call 0x45B58B stabilized gun pitch delta
    constexpr uint32_t CallDirectYawMulDiv   = 0x41728C; // call 0x45B58B direct turret yaw delta
    constexpr uint32_t CallDirectPitchMulDiv = 0x4172CA; // call 0x45B58B direct gun pitch delta
    constexpr uint32_t CallShellLeadSinMul   = 0x406B74; // call 0x458C51 leadSpeed = SinMul(lasedRange, omega)
    constexpr uint32_t SinMulFn              = 0x458C51; // int __cdecl SinMul(int val, int angle32)
    constexpr uint32_t MulDivFn              = 0x45B58B; // int __cdecl MulDiv(int a, int b, int c)
    constexpr uint32_t g_FrameDelta          = 0x4810CC; // frame dt in 1/100th sec ticks

    // Weapon fire & AI gunner (vehicle+0x288 = TankData*; TankData+0x80 = selected ammo type, -1 = none)
    constexpr uint32_t FireWeapon            = 0x416290; // int __cdecl FireWeapon(Vehicle*) -> 1 if a round was fired
    constexpr uint32_t g_PlayerVehicleId     = 0x4B0198; // object id of the player's own vehicle (Vehicle+0x00)
    constexpr uint32_t g_GameTicks           = 0x4810C8; // game clock in 1/100th sec ticks
    constexpr uint32_t CallAiFireVehicleA    = 0x416FFD; // AI gunner burst-continue fire (0x416B50, tanks/IFVs)
    constexpr uint32_t CallAiFireVehicleB    = 0x41701C; // AI gunner target-tracked fire (0x416B50, tanks/IFVs)
    constexpr uint32_t CallAiFireOtherA      = 0x405C83; // AI fire in 0x4058E0
    constexpr uint32_t CallAiFireOtherB      = 0x405CEF;
    constexpr uint32_t CallAiFireOtherC      = 0x420F68; // AI fire in 0x420C00
    constexpr uint32_t CallAiFireOtherD      = 0x420F87;

    // World object pool (512 slots: vehicles, shells, missiles, smoke/dust/fire effects ...)
    constexpr uint32_t SpawnObject           = 0x42E490; // Object* __cdecl SpawnObject(type, x, y, z, a, b, c); NULL when pool full
    constexpr uint32_t g_ObjectSlots         = 0x486E60; // Object* [512]
    constexpr uint32_t CreateSurfaceAllocCall= 0x44FC34; // call TrackedAlloc(w*h*bpp+16) inside CreateSurface 0x44FBB0
    constexpr uint32_t g_ObjectCount         = 0x486E58; // high-water mark of used g_ObjectSlots entries

    // Ground decal polygons (craters, scorch marks, terrain features): per-tile singly linked lists of
    // 0x8C-byte nodes (+0 next, +4 type 0=tri/1=quad, +8 colour, +0xC vertices) from a fixed 4000-node pool.
    constexpr uint32_t DrawDecalList         = 0x4439E0; // void __cdecl DrawDecalList(ctx, Node* first)
    constexpr uint32_t DrawDecalPoly         = 0x442FE0; // void __cdecl DrawDecalPoly(ctx, Node*)
    constexpr uint32_t g_DecalPool           = 0x6B3140;
    constexpr uint32_t g_DecalPoolUsed       = 0x4B0DE8;
    constexpr uint32_t kDecalNodeSize        = 0x8C;
    constexpr uint32_t kDecalPoolNodes       = 4000;
    constexpr uint32_t FindObjectById        = 0x42B660; // Object* __cdecl FindObjectById(id); NULL if gone

    // Speech / radio (phrases from Game\speech\PHRASE.txt)
    constexpr uint32_t PlayPhrase            = 0x456D30; // void __cdecl PlayPhrase(sender, phraseId, args...)
    constexpr uint32_t g_PlayerSide          = 0x486E50; // side bits (& 0xC000) of the player's force; radio sender
    constexpr uint32_t g_LocalMachineId      = 0x486E48; // object ids with this high byte are simulated locally
    constexpr uint32_t g_SpeechSlots         = 0x565300; // 8 x 200-byte queued-phrase slots, dword 0 = active flag
    constexpr uint32_t CallNewTargetVoice    = 0x416F12; // PlayPhrase(veh, 15 "<type> <direction>") when an AI vehicle picks a new target
    constexpr uint32_t ImpactExplosion       = 0x409760; // void __cdecl ImpactExplosion(Object* round, int hitVehicleId)
    constexpr uint32_t CallArtilleryImpact   = 0x42DDE4; // ImpactExplosion(artilleryRound, -1)
    constexpr uint32_t g_GunnerMouseActive   = 0x493558; // 1 when left-clicked into sight for turret control

    // Globals
    constexpr uint32_t g_RenderMode         = 0x46EE18; // 0=2D/SW, 1=Glide, 2=D3D
    constexpr uint32_t g_BltSyncFlag        = 0x46EE30;
    constexpr uint32_t g_GlideTableBase     = 0x46F1A8;
    constexpr uint32_t g_KeyScanCode        = 0x46F390;
    constexpr uint32_t g_GamePaused         = 0x4810F0; // 1 while the 3D game is paused (set 0x41DF50, loop 0x41E530)
    constexpr uint32_t g_KeyVkCode          = 0x46F394;
    constexpr uint32_t g_KeyConsumed        = 0x46F398;
    constexpr uint32_t g_AllocGen           = 0x46F39C;
    constexpr uint32_t g_MouseResetFlag     = 0x4773B8;
    constexpr uint32_t g_MouseLockFlag      = 0x4773BC;
    constexpr uint32_t g_MouseLockFlag2     = 0x4773C0;
    constexpr uint32_t g_NearZ              = 0x477E88;
    constexpr uint32_t g_NoGlideFlag        = 0x4810FC;
    constexpr uint32_t g_GlideInited        = 0x48467C;
    constexpr uint32_t g_CurrentView        = 0x486150; // 0=TC,1=Gnr,2=Map,3=GPS,4=GAS,5=VisBlk,6=Hatch,7=Binoculars,8=Chase/Ext
    constexpr uint32_t g_ClipLeft           = 0x4F7EE4;
    constexpr uint32_t g_ClipTop            = 0x4F7EE8;
    constexpr uint32_t g_ClipRight          = 0x4F7EEC;
    constexpr uint32_t g_ClipBottom         = 0x4F7EF0;
    constexpr uint32_t g_CenterX            = 0x4F7EF4;
    constexpr uint32_t g_CenterY            = 0x4F7EF8;
    constexpr uint32_t g_ViewX              = 0x4F7EFC;
    constexpr uint32_t g_ViewY              = 0x4F7F00;
    constexpr uint32_t g_Palette768         = 0x518150;
    constexpr uint32_t g_SurfacePitch       = 0x518450;
    constexpr uint32_t g_ClientRect         = 0x518458;
    constexpr uint32_t g_Bpp                = 0x518468;
    constexpr uint32_t g_GlideLut565        = 0x5184F8;
    constexpr uint32_t g_SavedPalette768    = 0x518700;
    constexpr uint32_t g_ScreenWidth        = 0x518A00;
    constexpr uint32_t g_ScreenHeight       = 0x518A04;
    constexpr uint32_t g_MouseLatchedBtn    = 0x51A7A4;
    constexpr uint32_t g_GlidePalRGBA       = 0x51E9B8;
    constexpr uint32_t g_GameCfgMusic       = 0x872B80; // menu and briefing music on/off
    constexpr uint32_t g_GameCfgRenderMode  = 0x872B88; // 0=SW, 1=Glide, 2=D3D
    constexpr uint32_t g_MouseY             = 0x87A3B0;
    constexpr uint32_t g_MouseX             = 0x87A3B4;
    constexpr uint32_t g_MouseBtn           = 0x87A3B8;
    constexpr uint32_t g_hWnd               = 0x87A560;
    constexpr uint32_t g_KeyModFlags        = 0x87A564;
    constexpr uint32_t g_MouseSavedY        = 0x87A568;
    constexpr uint32_t g_MouseSavedX        = 0x87A56C;
    constexpr uint32_t g_AppActive          = 0x87A570;
    constexpr uint32_t g_PrimarySurfObj     = 0x88D1F8;
    constexpr uint32_t g_BackSurfObj        = 0x88D1FC;
}

struct SurfaceObj {
    uint8_t* pixels;
    uint32_t kind;
    uint32_t pitch;
    uint32_t height;
    uint32_t bytesPerPx;
    uint32_t clipX0;
    uint32_t clipY0;
    uint32_t width;
    uint32_t clipY1;
    uint32_t reserved[3];
};

template <typename T>
inline T& mem(uint32_t address) {
    return *reinterpret_cast<T*>(static_cast<uintptr_t>(address));
}

enum AspectMode : int {
    ASPECT_FILL   = 0, // Fill entire screen
    ASPECT_4_3    = 1, // Original 4:3 with pillarbox
    ASPECT_16_10  = 2, // 16:10 middle ground
    ASPECT_CROP   = 3, // Zoom/crop 4:3 to fill 16:9 without stretch
};

enum Aspect3DMode : int {
    ASPECT3D_SMART_HORPLUS = 0, // True Hor+ widescreen in Chase/Hatch/Ext; crisp 4:3 in Cockpits/Sights/Map
    ASPECT3D_ALL_HORPLUS   = 1, // True Hor+ widescreen also in GPS Sight & Vision Blocks (Cockpits/GAS/Map stay 4:3)
    ASPECT3D_4_3           = 2, // Classic 4:3 everywhere
    ASPECT3D_STRETCH       = 3, // Legacy full-screen stretch
};

enum MapAspectOpt : int {
    MAP_ASPECT_AUTO_NATIVE = 0, // Automatic aspect-native 4:3 (zero stretch on 16:9 / 21:9 / 32:9)
    MAP_ASPECT_4_3_LEGACY  = 1, // Legacy v0.2.0 value (normalized to MAP_ASPECT_AUTO_NATIVE)
    MAP_ASPECT_16_10       = 2, // Capped 16:10 wide (pillarboxed on 16:9 / 21:9)
    MAP_ASPECT_16_9        = 3, // Capped 16:9 wide (pillarboxed on 21:9)
    MAP_ASPECT_STRETCH     = 4, // Stretch to full monitor width
};

enum TexFilterMode : int {
    TEXFILT_TRILINEAR = 0,
    TEXFILT_BILINEAR  = 1,
    TEXFILT_NEAREST   = 2,
    TEXFILT_GAME      = 3,
};

// Decorative models also appear in the solid building pool.
inline bool IsSceneryVegetation(int model) {
    return (model >= 54 && model <= 59) || (model >= 61 && model <= 64) || model == 66;
}

enum FogModeOpt : int {
    FOG_DEFAULT = 0,
    FOG_EXT_2X  = 1,
    FOG_EXT_4X  = 2,
    FOG_OFF     = 3,
};

enum DrawDistOpt : int {
    DRAWDIST_DEFAULT  = 0, // 2.0 km stock radius, 1x terrain LOD
    DRAWDIST_EXTENDED = 1, // 3.0 km radius, 2x terrain LOD
    DRAWDIST_LONG     = 2, // 4.0 km radius, 3x terrain LOD
    DRAWDIST_MAX      = 3, // 6.0 km max radius, 4x terrain LOD
};

enum GunnerMouseOpt : int {
    GUNNER_PRECISION_STICK = 0, // Sub-pixel smooth virtual stick (fixes 10x deadzone & quantization)
    GUNNER_DIRECT_RAW      = 1, // Direct 1:1 raw SDL mouse aiming (capped to authentic M1A2 slew rate)
    GUNNER_STOCK_1998      = 2, // Unmodified 1998 virtual joystick
};

enum BallisticLeadOpt : int {
    LEAD_SMOOTH_FCS = 0, // 0.45s EMA-smoothed turret tracking rate + 35 m/s cross-speed clamp
    LEAD_MANUAL     = 1, // Disable hidden mouse-slew auto-lead (manual aim/lead only)
    LEAD_STOCK_1998 = 2, // Unmodified 1998 single-frame lead
};

enum CampaignModeOpt : int {
    CAMPAIGN_ORIGINAL = 0, // Stock 1998 campaign battles
    CAMPAIGN_DYNAMIC  = 2, // Formations, sectors, mission board and enemy AI. 1 was Enhanced, dropped in v2.0
};

// Players change the fields listed in settings.h. The rest keep these values in every game;
// set M1TP2_DEV=1 to read them from the INI for tests.
struct Config {
    int  windowWidth      = 0;     // 0 = native monitor resolution
    int  windowHeight     = 0;
    bool fullscreen       = true;  // Borderless fullscreen at native monitor resolution
    bool vsync            = true;
    bool unlock100Fps     = true;  // High-precision QPC 10ms timer + 100 FPS cap (stock: 50 FPS / 36 FPS on 144Hz)
    int  menuAspectMode   = ASPECT_4_3;             // Keep 2D menus / briefings clean 4:3
    int  aspectMode       = ASPECT3D_SMART_HORPLUS; // True Hor+ widescreen in wide views, 4:3 in cockpits/sights
    int  mapAspectMode    = MAP_ASPECT_AUTO_NATIVE; // Aspect-native Tactical Map / Battleplanner (auto 4:3, zero stretch)
    int  msaaSamples      = 4;     // 0, 2, 4, 8
    int  anisotropy       = 16;    // 1, 2, 4, 8, 16
    float starSize        = 1.0f;  // night-sky star size; 1.0 = original proportion (1 px per 480 lines)
    int  texFilter3D      = TEXFILT_TRILINEAR;
    bool linearFilter2D   = true;
    bool lightGraphics    = false; // For slow PCs: no sun shadows or contact shading
    bool linearFilterLfb  = false; // Crisp cockpit/HUD text by default
    int  foliageMode = 2;
    int  foliageDensity = 1;
    int  foliageStyle = 1; // 0 faceted, 1 retro, 2 natural
    bool foliageWind = true;
    bool effectLighting = true;
    bool daylightShadows = true;
    bool ambientOcclusion = true;
    bool wreckLighting = true;
    bool weatherLighting = true;
    bool atmosphericHaze = true;
    bool vehicleDust = true;
    bool realisticThermal = true; // Authentic M1IP/M1A2 green-phosphor TIS FLIR optics + longer muzzle smoke blinding thermal
    bool realisticSight = true;   // Gunner's primary sight: true 18/6 deg field, larger eyepiece, GPS data line, exit-pupil shading
    bool enhancedDamage = true;
    bool individualCrew = true;
    bool realisticCombatAI = true; // Fix 1998 SelectBestWeapon MG-fallback bug, 30/70 OPFOR MBT doctrine, realistic 125mm pen, 2-shot helo bursts & bounce feedback
    int  terrainRelief   = 1;     // 0=Stock (1x), 1=Enhanced (2x rolling hills/valleys), 2=Dramatic (3x)
    bool terrainDetail   = true;  // World-space macro terrain detail (field patchwork, valley/ridge tint, slope variation)
    bool worldPowerlines = true;  // 3D high-voltage steel pylons (+ forest cuts) & roadside utility poles with sagging wires
    bool smartRoads      = true;  // Clean degenerate road stubs & connect isolated towns to nearest highway
    bool betterDriving   = true;
    int  drawDistMode     = DRAWDIST_MAX;      // 6.0 km max draw distance & 4x terrain LOD by default
    int  fogMode          = FOG_DEFAULT;
    float gamma           = 1.0f;
    bool forceGlideOnD3D       = true;
    bool skipIntro             = true;  // Skip startup logo/intro Smacker videos
    bool showLauncherOnStartup = true;  // Open M1TP2 Native GUI Launcher on startup
    bool checkForUpdates       = true;  // Check GitHub Releases for newer versions on launcher startup
    bool releaseCandidates     = false; // Offer pre-releases as updates too
    bool enableMods            = true;  // Enable native mods/ VFS override loader
    bool fixCampaignFrontBug   = true;  // Fix 1998 AI-front /10 bug at 0x42A395
    bool campaignIntelHud      = true;  // Show Campaign Win/Loss & Front Intel on campaign screens
    bool interactiveOpsBoard   = true;  // Interactive Pre-Battle Ops Tasking Board with selectable missions & persistent Theater State
    int  campaignMode          = CAMPAIGN_DYNAMIC; // 0=Original, 2=Dynamic
    int  campaignStyle = 6; // Classic 98. See campaign_ui::Style
    int  campaignZoom = 100;
    int  ammoLoad[4] = {20, 12, 4, 4}; // sabot, HEAT, MPAT, STAFF per tank, see loadout.h
    bool treelineSpotting      = false; // 0 = 3D treelines block spotting & AI fire control (default), 1 = native 2D gaps
    bool showMapLakes          = true;  // Draw terrain==7 lake/pond water tiles on the 2D tactical map (fixes 1998 omission)
    bool expandedTowns         = true;  // Procedurally expand TOWN 1/2/3 settlements with realistic street grids & urban density
    int  gunnerMouseMode       = GUNNER_PRECISION_STICK;
    float gunnerMouseSens      = 1.0f;  // 0.25x .. 3.00x
    bool lockMouse             = true;  // keep the cursor in the window while it controls the turret
    int  turretHandle          = 1002;  // commander's turret handle: 1000 + mouse button, or an SDL key code. 0 = none
    int  ballisticLeadMode     = LEAD_SMOOTH_FCS;
    bool keepAmmoAfterAiFire   = true;  // Keep a round selected after the AI gunner fires your tank's gun
    bool reservePoolForShells  = true;  // Keep the last 48 of 512 object slots free of smoke/dust effects
    bool radioChatter          = true;  // Friendly units make platoon-net radio calls (unused V5 phrases)
    bool commanderGun          = true;  // the commander fires the .50 cal while the player is in the gunner's sight
    bool commanderVoice        = true;  // TC calls targets, traverse, steady/on and over/short in the gunner's sight
    int  muteCrewOutside       = 1;     // crew and radio: 0 = always heard, 1 = silent in the action camera, 2 = silent in every outside view
    bool radioSubtitles        = true;  // Show the last 5 radio calls as text, top-left
    bool disableJoystick       = true;  // Ignore joysticks/HOTAS/gamepads unless enabled
    char  joyDeviceName[128]   = "Auto"; // "Auto" or exact SDL3 joystick hardware name
    int   joyAxisX             = 0;     // -1 = None, 0..15 = physical axis index
    int   joyAxisY             = 1;
    int   joyAxisZ             = 2;
    int   joyAxisR             = 3;
    bool  joyInvertX           = false;
    bool  joyInvertY           = false;
    bool  joyInvertZ           = false;
    bool  joyInvertR           = false;
    float joyDeadzone          = 0.08f; // 0.00 .. 0.40
    int   joyBtn1              = 0;     // -1 = Unbound, 0..31 = physical button index
    int   joyBtn2              = 1;
    int   joyBtn3              = 2;
    int   joyBtn4              = 3;
    bool  audioMute            = false;
    bool  spatialAudio3D       = true;  // 48 kHz binaural 3D spatial audio (polyphony, ITD/ILD, rear pinna, speed of sound, interior/exterior acoustics)
    float audioMasterVol       = 1.0f;  // 0.00 .. 1.00
    float audioMusicVol        = 1.0f;  // Menu / briefing / victory music
    float audioSfxVol          = 1.0f;  // Weapons, explosions, UI clicks
    float audioEngineVol       = 1.0f;  // Turbine, diesel, treads, turret motor
    float audioVoiceVol        = 1.0f;  // Crew radio & speech
    bool showStatsHud          = false;
    bool lanMultiplayer        = true;  // Replace 1998 DirectPlay with the native Winsock2 LAN transport
    int  netPort               = 47710; // TCP session + UDP discovery port (host must allow it in the firewall)
    char netJoinAddress[128]   = "";    // Extra hosts to probe when joining (VPN / routed subnets): "10.0.0.5, host:47710"
    int  netSyncInterval       = 2;     // MP periodic vehicle resync in seconds (0 = stock 8-16 s)
    char netPlayerName[16]     = "";    // LAN co-op username (host & guest; falls back to game.cfg name when empty)
    bool lanPlayerTags         = true;  // Floating overhead name tag above player-occupied tanks in 3D
};

struct FrameStats {
    float fps          = 0.0f;
    int   foliageVisible = 0;
    int   infraVisible   = 0;
    int   drawCalls    = 0;
    int   triangles    = 0;
    int   cachedTex    = 0;
    int   renderW      = 0;
    int   renderH      = 0;
    int   activeMsaa   = 0;
    int   maxMsaa      = 8;
    int   maxAniso     = 16;
    bool  inGlide3D      = false;
    bool  horPlusActive  = false;
    int   currentView    = 0;
    int   activeMods     = 0;
    int   modFiles       = 0;
    int   vfsHits        = 0;
    int   unitOverrides  = 0;
};

extern Config     g_cfg;
extern FrameStats g_stats;

void LogInit();
void LogShutdown();
void LogPrintf(const char* fmt, ...);
void LoadConfig();
void SaveConfig();
void ApplyLightGraphics();

} // namespace m1
