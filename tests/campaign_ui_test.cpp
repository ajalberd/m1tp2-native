// Render the actual command board offscreen, without running a campaign or
// accessing its saves. Optional first argument is a World directory.
#define NOMINMAX
#include "campaign_ui.h"
#include "campaign_map.h"
#include "campaign_resolution.h"
#include "campaign_spending_test.h"
#include "range_controls.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <cassert>
#include <cstdio>
#include <vector>
using namespace m1;

int main(int argc, char** argv) {
    testCampaignSpending();
    // Verify Dynamic mission -> Director offer matching by opKind (never slot index).
    DirectorBoardState mb{};
    mb.offerCount = 4;
    mb.offers[0].opKind = 8; // Recon / Convoy Ambush
    mb.offers[1].opKind = 1; // SEAD
    mb.offers[2].opKind = 6; // Fortified Defense
    mb.offers[3].opKind = 3; // Airfield Assault
    dynamic::DynamicMission dm{};
    dm.opKind = 2; // Hold (Defense)
    assert(campaign_ui::matchDirectorOffer(mb, dm) == 2);
    dm.opKind = 1; // Raid
    assert(campaign_ui::matchDirectorOffer(mb, dm) == 1);
    dm.opKind = 3; // Seize
    assert(campaign_ui::matchDirectorOffer(mb, dm) == 3);
    dm.opKind = 0; // Push / Assault
    assert(campaign_ui::matchDirectorOffer(mb, dm) == 3);
    assert(std::strcmp(campaign_ui::missionPostureLabel(2), "DEFENSE") == 0);
    assert(std::strcmp(campaign_ui::missionPostureLabel(1), "RAID") == 0);
    // Regression: on an offense-only board (no opKind 6/9), Hold must NOT match Deep Strike (opKind 2).
    DirectorBoardState offBoard{};
    offBoard.offerCount = 4;
    offBoard.selectedIdx = 0;
    offBoard.offers[0].opKind = 8; // Convoy Ambush
    offBoard.offers[1].opKind = 1; // SEAD
    offBoard.offers[2].opKind = 2; // Deep Strike (SRBM/MLRS)
    offBoard.offers[3].opKind = 4; // Strongpoint Assault
    dm.opKind = 2; // Hold
    assert(campaign_ui::matchDirectorOffer(offBoard, dm) != 2);

    dm.opKind = 1;
    assert(campaign_ui::matchDirectorOffer(offBoard, dm) == 1);
    offBoard.theater.iadsStatus = 2;
    offBoard.theater.iadsTurns = 2;
    assert(campaign_ui::matchDirectorOffer(offBoard, dm) == 2);
    offBoard.offers[2].opKind = 7;
    assert(campaign_ui::matchDirectorOffer(offBoard, dm) == 2);
    offBoard.theater.iadsTurns = 0;
    assert(campaign_ui::matchDirectorOffer(offBoard, dm) == 1);

    campaign_ui::map::View view;
    view.magnify(2, {12, -16});
    assert(view.zoom == 2 && view.center.x == 102 && view.center.y == 88);
    view.magnify(10);
    assert(view.zoom == 6);
    view.magnify(.01f);
    assert(view.zoom == 1);
    view.measuring = true;
    view.fit();
    assert(!view.measuring && view.center.x == 96 && view.center.y == 96);
    assert(SDL_Init(SDL_INIT_VIDEO));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    auto* window = SDL_CreateWindow("Command screen tests", 3840, 2160, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    assert(window);
    auto ctx = SDL_GL_CreateContext(window);
    assert(ctx);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    campaign_ui::init();
    assert(ImGui_ImplOpenGL3_Init("#version 330 core"));
    DirectorBoardState board{};
    board.ready = true;
    board.offerCount = 3;
    board.reqCount = 2;
    board.reqSpent = 5;
    board.reqPids[0] = 1;
    board.reqPids[1] = 2;
    std::strcpy(board.world, "poland");
    for (int i = 0; i < 3; ++i) {
        auto& offer = board.offers[i];
        std::strcpy(offer.title, i == 0   ? "ARMORED ADVANCE"
                                 : i == 1 ? "SUPPRESSION OF ENEMY AIR DEFENSES"
                                          : "FORTIFIED POSITION DEFENSE");
        std::strcpy(offer.supportNote, "Attack helicopters and artillery");
        std::strcpy(offer.landmark, "Torun Crossing");
        std::strcpy(offer.hvts, "Enemy armor and command vehicles");
        std::strcpy(offer.rewardNote, "Break through the enemy defense");
        offer.objGridX = 1045;
        offer.objGridZ = 330;
        offer.difficulty = i;
    }
    dynamic::DynamicCampaignSlot state{};
    state.theaterId = 1;
    state.campaignKey = 1;
    state.ensureWorld();
    RequisitionUnit units[] = {
        {1, 3, "M1A2 Abrams (4x)", "MBT"}, {2, 2, "M2A3 Bradley (4x)", "IFV"}, {3, 1, "M-113A3 APC (4x)", "APC"}};
    auto dir = std::string(argc > 1 ? argv[1] : "World") + "\\poland\\";
    campaign_ui::Input input{board, &state, dir.c_str(), units, 3, 15};
    int style = 0, zoom = 100;
    auto frame = [&] {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        auto a = campaign_ui::draw(input, style, zoom);
        ImGui::Render();
        assert(ImGui::GetDrawData()->TotalVtxCount > 1000);
        assert(ImGui::GetFont()->FontSize == 13.f);
        return a;
    };
    // Two controls with one name: the library shows the player an error box when the mouse is on either.
    auto uniqueNames = [&](int w, int h, const char* name) {
        for (int y = 8; y < h; y += 18) for (int x = 12; x < w; x += 40) {
            io.AddMousePosEvent(float(x), float(y));
            frame(); frame();
            if (GImGui->HoveredIdPreviousFrameItemCount > 1) {
                std::printf("%s: two controls share a name at %d, %d\n", name, x, y);
                std::fflush(stdout);
                assert(false);
            }
        }
        io.AddMousePosEvent(-100, -100);
        frame();
    };
    auto render = [&](int w, int h, const char* name) {
        io.DisplaySize = {float(w), float(h)};
        frame();
        frame();
        frame();
        auto* root = ImGui::FindWindowByName("##CampaignCommand");
        assert(root && root->Pos.x == 0 && root->Pos.y == 0 && root->Size.x == w && root->Size.y == h);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        assert(glGetError() == GL_NO_ERROR);
        if (argc > 2) {
            std::vector<unsigned> pixels(w * h);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            auto* image = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels.data(), w * 4);
            assert(image && SDL_FlipSurface(image, SDL_FLIP_VERTICAL));
            assert(SDL_SaveBMP(image, (std::string(name) + ".bmp").c_str()));
            SDL_DestroySurface(image);
        }
        std::printf("Campaign UI %s %dx%d OK\n", name, w, h);
    };
    render(1280, 720, "night");
    uniqueNames(1280, 720, "Night board");
    auto key = [&](ImGuiKey k) {
        io.AddKeyEvent(k, true);
        auto a = frame();
        io.AddKeyEvent(k, false);
        frame();
        return a;
    };
    key(ImGuiKey_B);
    assert(style == 1);
    key(ImGuiKey_C);
    assert(style == 2);
    key(ImGuiKey_A);
    assert(style == 0);
    assert(key(ImGuiKey_4).mission == 3);
    assert(campaign_ui::selectedMission(state) == 0);
    state.missions[0].valid = 0;
    assert(campaign_ui::selectedMission(state) == 1);
    state.missions[0].valid = 1;
    auto click = [&](int x, int y, int button = 0) {
        io.AddMousePosEvent(float(x), float(y));
        frame();
        io.AddMouseButtonEvent(button, true);
        auto press = frame();
        io.AddMouseButtonEvent(button, false);
        auto a = frame();
        io.AddMousePosEvent(-100, -100);
        frame();
        return button == ImGuiMouseButton_Right ? press : a;
    };
    click(790, 20);
    assert(style == 1);
    render(1280, 720, "atlas");
    click(915, 20);
    assert(style == 2);
    render(1280, 720, "terminal");
    click(1250, 35);
    assert(zoom == 110);
    click(1185, 35);
    assert(zoom == 100);
    assert(click(1020, 260).mission == 1);
    assert(click(385, 290).mission == 1);
    assert(click(70, 580).crews == 0);
    assert(click(190, 580).crews == 13);
    assert(click(600, 580).rest == 12);
    assert(click(80, 685).cancel);
    assert(click(1100, 685).accept);
    key(ImGuiKey_D);
    assert(style == 3);
    render(1280, 720, "field");
    key(ImGuiKey_E);
    assert(style == 4);
    render(1280, 720, "nightmap");
    key(ImGuiKey_F);
    assert(style == 5);
    render(1280, 720, "relief");
    key(ImGuiKey_G);
    assert(style == 6);
    // Two steps, map then task force, with a real locked tactical battle-box preview in Classic 98.
    BattleLayoutPreview samplePrev{};
    samplePrev.valid = true;
    samplePrev.defending = false;
    samplePrev.bfGridX = 940; samplePrev.bfGridZ = 880;
    samplePrev.objGridX = 960; samplePrev.objGridZ = 860;
    samplePrev.blueGridX = 918; samplePrev.blueGridZ = 905;
    samplePrev.redGridX = 970; samplePrev.redGridZ = 852;
    samplePrev.siteType = 6;
    samplePrev.estEnemyVehicles = 24;
    samplePrev.intelConfidencePct = 78;
    std::snprintf(samplePrev.enemyFormation, sizeof samplePrev.enemyFormation, "42nd Tank Rgt");
    std::snprintf(samplePrev.world, sizeof samplePrev.world, "poland");
    input.preview = &samplePrev;
    assert(!click(1100, 685).accept); // Map -> Task force
    render(1280, 720, "tactical");
    uniqueNames(1280, 720, "Task force");
    assert(click(1100, 685).accept);  // Task force -> launch
    assert(!click(80, 685).cancel);   // Back to the map
    assert(click(80, 685).cancel);    // Back from Map -> cancel
    input.preview = nullptr;
    render(1280, 720, "classic98");
    uniqueNames(1280, 720, "Map");
    zoom = 150;
    for (int i = campaign_ui::FieldMap; i < campaign_ui::StyleCount; ++i) {
        style = i;
        render(1280, 720,
               i == 3   ? "field150"
               : i == 4 ? "night150"
               : i == 5 ? "relief150"
                        : "classic98_150");
    }
    zoom = 100;
    style = campaign_ui::Classic1998;
    render(1024, 768, "classic98_1024");
    style = 4;
    render(3840, 2160, "night4k");
    render(3440, 1440, "nightwide");
    render(640, 480, "narrowmap");
    render(1024, 768, "classicmap");
    board.offers[0].objGridX = 904;
    board.offers[0].objGridZ = 1252;
    render(1280, 720, "crowded");
    assert(click(307, 456).mission == 2);
    board.offers[0].objGridX = 1045;
    board.offers[0].objGridZ = 330;
    render(1280, 720, "mapbase");
    assert(click(311, 370).mission == 1);
    // Clicking a counter selects its assignment only while the layer is visible.
    assert(click(268, 366).mission == 1);
    click(350, 95);
    assert(click(268, 366).mission == -1);
    click(350, 95);
    assert(click(268, 366).mission == 1);
    int roadVertices = ImGui::GetDrawData()->TotalVtxCount;
    click(430, 95);
    int plainVertices = ImGui::GetDrawData()->TotalVtxCount;
    click(430, 95);
    assert(plainVertices <= roadVertices && ImGui::GetDrawData()->TotalVtxCount == roadVertices);
    click(280, 240, ImGuiMouseButton_Right);
    io.AddMousePosEvent(390, 420);
    render(1280, 720, "ruler");
    click(390, 420, ImGuiMouseButton_Right);
    io.AddMousePosEvent(175, 200);
    frame();
    io.AddMouseWheelEvent(0, 3);
    frame();
    render(1280, 720, "wheel");
    assert(click(441, 532).mission == 1);
    click(550, 95);
    assert(click(311, 370).mission == 1);
    // A drag ending over an operation must not select it.
    io.AddMousePosEvent(311, 320);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMousePosEvent(311, 370);
    frame();
    io.AddMouseButtonEvent(0, false);
    assert(frame().mission == -1);
    assert(click(311, 420).mission == 1);
    click(550, 95);
    assert(click(311, 370).mission == 1);
    click(905, 685);
    render(1280, 720, "target");
    assert(click(311, 342).mission == -1);
    style = 0;
    click(205, 97);
    render(1280, 720, "briefing");
    click(360, 97);
    render(1280, 720, "force");
    assert(click(175, 174).preset == 1);
    // Extra points must be affordable and only available on the Dynamic board.
    state.economy.commandPoints = 3;
    assert(click(580, 218).delta == 0);
    state.economy.commandPoints = 4;
    assert(click(580, 218).delta == 1);
    assert(click(580, 218, ImGuiMouseButton_Right).delta == -1);
    assert(state.economy.commandPoints == 4);
    input.damaged = true;
    state.economy.salvage = 3;
    assert(!click(42, 210).toggleRepairs);
    state.economy.salvage = 4;
    assert(click(42, 210).toggleRepairs);
    input.rushRepairs = true;
    board.reqSpent = 7;
    render(1280, 720, "force_rush");
    assert(click(42, 210).toggleRepairs);
    assert(click(1100, 685).accept);
    assert(state.economy.commandPoints == 4 && state.economy.salvage == 4);
    input.damaged = input.rushRepairs = false;
    board.reqSpent = 3;
    assert(click(580, 218).pid == 2);
    input.crews = 13;
    input.waitHours[1] = 24;
    render(1280, 720, "force_waiting");
    input.crews = 15;
    input.waitHours[1] = 0;
    campaign_ui::reset();
    render(1024, 768, "standard");
    render(640, 480, "small");
    assert(click(535, 450).accept);
    assert(click(78, 450).cancel);
    zoom = 150;
    render(1280, 720, "zoom");
    key(ImGuiKey_Equal);
    assert(zoom == 150);
    zoom = 80;
    key(ImGuiKey_Minus);
    assert(zoom == 80);

    // Verify Dynamic Campaign Update screen renders cleanly in Classic 98 and Night ops.
    dynamic::LastBattleReport rep{};
    rep.hasBattle = true;
    rep.won = true;
    rep.front = 0;
    rep.sectorIdx = 2;
    rep.opKind = 2;
    rep.ctrlBefore = 50;
    rep.ctrlAfter = 78;
    rep.ownerBefore = 2;
    rep.ownerAfter = 0;
    rep.flipped = true;
    rep.rewardCp = 4;
    rep.salvage = 8;
    rep.redBattleLosses = 8;
    rep.spentCp = 2;
    rep.spentSalvage = 4;
    rep.blueLosses = 0;
    rep.redLosses = 5;
    rep.blueAlive = 24;
    rep.blueMax = 24;
    rep.redAlive = 20;
    rep.redMax = 25;
    rep.ticksFired = 1;
    rep.hasPrevControl = true;
    for (int i = 0; i < dynamic::kMaxSectors; ++i) rep.prevControl[i] = state.sectors[i].control;
    // Simulate a clear round-over-round delta: North gained ground, South lost ground.
    state.sectors[2].control = 92; state.sectors[2].owner = uint8_t(dynamic::SectorOwner::Blue);
    state.sectors[3].control = 42; state.sectors[3].owner = uint8_t(dynamic::SectorOwner::Contested);
    state.sectors[17].control = 18; state.sectors[17].owner = uint8_t(dynamic::SectorOwner::Red);
    std::strcpy(rep.title, "Hold Bydgoszcz Hub");
    std::strcpy(rep.sectorName, "Bydgoszcz Hub");
    std::strcpy(rep.blueName, "1st Cav Armor Bn");
    std::strcpy(rep.redName, "11th Gds Tank Rgt");
    std::strcpy(rep.eventText, "Intel windfall: +3 CP, sharper enemy estimates.");
    campaign_ui::UpdateInput uin{state, &rep, "poland", dir.c_str()};
    zoom = 100;
    style = campaign_ui::Classic1998;
    io.DisplaySize = {1280.f, 720.f};
    { // the map of the practice range: set, drag and remove waypoints with the mouse
        range::Setup s;
        s.enemy = 4; s.count = 2; s.distance = 12; s.bearing = 0;
        int selected = 0;
        ImVec2 mid; float cell = 0;
        auto step = [&] {
            ImGui_ImplOpenGL3_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({400,400});
            ImGui::Begin("Range map",nullptr,ImGuiWindowFlags_NoSavedSettings);
            const auto at = ImGui::GetCursorScreenPos();
            mid = {at.x+120,at.y+120};
            cell = (120-ImGui::GetFontSize()*.75f)/15; // 1.5 km across
            range::ui::map(s,selected,240);
            ImGui::End();
            ImGui::Render();
        };
        auto move = [&](float x,float z) { io.AddMousePosEvent(mid.x+x*cell,mid.y-z*cell); step(); step(); };
        auto click = [&](float x,float z,int button) {
            move(x,z);
            io.AddMouseButtonEvent(button,true); step();
            io.AddMouseButtonEvent(button,false); step();
        };
        step(); step();
        click(6,5,1);
        assert(s.move == range::Route && s.ways.size() == 1 && s.ways[0].x == 6 && s.ways[0].z == 5);
        click(-7,-4,1);
        assert(s.ways.size() == 2 && s.ways[1].x == -7 && s.ways[1].z == -4 && s.valid());
        move(6,5);
        io.AddMouseButtonEvent(0,true); step();
        move(9,2);
        io.AddMouseButtonEvent(0,false); step();
        assert(s.ways[0].x == 9 && s.ways[0].z == 2 && s.distance == 12);
        click(9,2,1);
        assert(s.ways.size() == 1 && s.ways[0].x == -7);
        move(-7,-4); // taken away while it is being dragged
        io.AddMouseButtonEvent(0,true); step();
        move(-6,-4);
        io.AddMouseButtonEvent(1,true); step();
        assert(s.ways.empty());
        io.AddMouseButtonEvent(1,false); step();
        move(-3,-4);
        io.AddMouseButtonEvent(0,false); step();
        assert(s.ways.empty() && s.distance == 12);
        s.enemy = 14; s.count = 1; s.move = range::Hold; s.ways.clear(); // a bunker stays
        click(6,5,1);
        assert(s.ways.empty() && s.move == range::Hold);
        io.AddMousePosEvent(-100, -100); step();
    }
    for (int f = 0; f < 3; ++f) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        campaign_ui::drawUpdate(uin, style, zoom);
        ImGui::Render();
        assert(ImGui::GetDrawData()->TotalVtxCount > 1000);
    }
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (argc > 2) {
        std::vector<unsigned> pixels(1280 * 720);
        glReadPixels(0, 0, 1280, 720, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        auto* image = SDL_CreateSurfaceFrom(1280, 720, SDL_PIXELFORMAT_RGBA32, pixels.data(), 1280 * 4);
        assert(image && SDL_FlipSurface(image, SDL_FLIP_VERTICAL));
        assert(SDL_SaveBMP(image, "update_classic98.bmp"));
        SDL_DestroySurface(image);
    }
    std::printf("Campaign UI update_classic98 1280x720 OK\n");
    // Iraq: a sector taken, both units on that front move on, and a reserve comes up.
    {
        dynamic::DynamicCampaignSlot war{};
        war.theaterId = 4;
        war.campaignKey = 3;
        war.playerFront = 2;
        war.ensureWorld();
        dynamic::LastBattleReport r{};
        r.hasBattle = r.won = r.flipped = r.hasPrevControl = true;
        r.front = 2; r.sectorIdx = 12; r.opKind = 2;
        r.ctrlBefore = 50; r.ctrlAfter = 92; r.ownerBefore = 2; r.ownerAfter = 0;
        r.rewardCp = 3; r.salvage = 13; r.redBattleLosses = 13; r.redLosses = 13; r.blueBattleLosses = 1;
        for (int i = 0; i < dynamic::kMaxSectors; ++i) r.prevControl[i] = war.sectors[i].control;
        for (int i = 0; i < dynamic::kMaxFormations; ++i) r.prevFront[i] = war.formations[i].front;
        for (int f = 0; f < 4; ++f) r.prevSector[f] = uint8_t(dynamic::activeSectorForFront(war.sectors, f));
        assert(r.prevSector[2] == 12);
        dynamic::UnitMove moved[dynamic::kMaxFormations];
        assert(dynamic::unitMoves(r, war, moved) == 0);
        war.sectors[12].control = 92; war.sectors[12].owner = uint8_t(dynamic::SectorOwner::Blue);
        war.sectors[13].control = 40; war.sectors[13].owner = uint8_t(dynamic::SectorOwner::Contested);
        war.sectors[2].control = 40;
        assert(dynamic::unitMoves(r, war, moved) == 2 && moved[0].from == 12 && moved[0].to == 13);
        for (auto& f : war.formations)
            if (f.valid && f.side == 1 && f.front == dynamic::kFrontReserve) { f.front = 0; break; }
        const int ri = dynamic::pickMissionFormation(war.formations, dynamic::Side::Red, 2);
        const int bi = dynamic::pickMissionFormation(war.formations, dynamic::Side::Blue, 2);
        assert(dynamic::unitMoves(r, war, moved) == 3);
        dynamic::BattleLoss loss{};
        loss.add(war.formations[ri].pools[0].unitType, 13);
        dynamic::applyLosses(war.formations[ri], loss, false, 1);
        for (auto& m : war.missions) m.valid = 0;
        war.repairMissionBoard();
        std::strcpy(r.title, "Hold Mutla Ridge");
        std::strcpy(r.sectorName, war.sectors[12].name);
        std::snprintf(r.blueName, sizeof r.blueName, "%s", war.formations[bi].name);
        std::snprintf(r.redName, sizeof r.redName, "%s", war.formations[ri].name);
        r.blueAlive = r.blueMax = int16_t(war.formations[bi].totalAlive());
        r.redAlive = int16_t(war.formations[ri].totalAlive()); r.redMax = int16_t(war.formations[ri].totalMax());
        const auto iraqDir = std::string(argc > 1 ? argv[1] : "World") + "\\iraq\\";
        campaign_ui::UpdateInput update{war, &r, "iraq", iraqDir.c_str()};
        struct Shot { int w, h, style; const char* name; };
        for (auto shot : {Shot{3440, 1440, campaign_ui::Classic1998, "update_iraq.bmp"},
                          Shot{1280, 720, campaign_ui::Classic1998, "update_iraq_720.bmp"},
                          Shot{1920, 1080, campaign_ui::FieldMap, "update_iraq_paper.bmp"},
                          Shot{1920, 1080, campaign_ui::Atlas, "update_iraq_atlas.bmp"},
                          Shot{1280, 720, campaign_ui::Classic1998, "update_goals_720.bmp"},
                          Shot{1920, 1080, campaign_ui::Classic1998, "update_goals.bmp"},
                          Shot{1280, 720, campaign_ui::Classic1998, "update_hold_damaged.bmp"},
                          Shot{1280, 720, campaign_ui::Classic1998, "update_hold_taken.bmp"}}) {
            if (std::strstr(shot.name, "hold")) { // a hold, with the garrison ahead shot up or taken
                const bool taken = std::strstr(shot.name, "taken");
                r.opKind = 2;
                r.goalCount = 2; r.goalMain = 0; r.goalHold = true; r.platoonLost = false;
                r.goalKind[0] = uint8_t(objectives::Kind::Main);
                r.goalKind[1] = uint8_t(objectives::Kind::Site);
                r.goalType[1] = objectives::Airfield;
                r.goalDone[0] = true; r.goalDone[1] = taken;
                r.goalShare[0] = 100; r.goalShare[1] = objectives::holdBonus;
                r.guards = 4; r.guardsHit = taken ? 4 : 3; r.guardGround = 11;
                r.goalCp = taken ? objectives::rewardCp : objectives::damageCp;
                std::strcpy(r.goalName[0], "73 Easting");
                std::strcpy(r.goalName[1], "Safwan Airstrip");
            }
            if (std::strstr(shot.name, "goals")) { // an attack with three objectives, two of them done
                r.opKind = 3;
                r.goalCount = 3; r.goalMain = 1; r.goalCp = 3;
                r.goalKind[0] = uint8_t(objectives::Kind::Bunkers);
                r.goalKind[2] = uint8_t(objectives::Kind::Site);
                r.goalType[2] = objectives::Sam;
                r.goalDone[1] = r.goalDone[2] = true;
                r.goalShare[1] = 40; r.goalShare[2] = 60; r.platoonLost = true;
                std::strcpy(r.goalName[1], "Mutla Ridge");
                std::strcpy(r.goalName[2], "Highway 80 W SAM Site");
            }
            io.DisplaySize = {float(shot.w), float(shot.h)};
            style = shot.style;
            for (int f = 0; f < 3; ++f) {
                ImGui_ImplOpenGL3_NewFrame();
                ImGui::NewFrame();
                campaign_ui::drawUpdate(update, style, zoom);
                ImGui::Render();
                assert(ImGui::GetDrawData()->TotalVtxCount > 1000);
            }
            glViewport(0, 0, shot.w, shot.h);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            assert(glGetError() == GL_NO_ERROR);
            if (argc > 2) {
                std::vector<unsigned> pixels(shot.w * shot.h);
                glReadPixels(0, 0, shot.w, shot.h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                auto* image = SDL_CreateSurfaceFrom(shot.w, shot.h, SDL_PIXELFORMAT_RGBA32, pixels.data(), shot.w * 4);
                assert(image && SDL_FlipSurface(image, SDL_FLIP_VERTICAL) && SDL_SaveBMP(image, shot.name));
                SDL_DestroySurface(image);
            }
        }
        io.DisplaySize = {1280.f, 720.f};
        style = campaign_ui::Classic1998;
    }
    // Pressing Enter dismisses the update screen.
    io.AddKeyEvent(ImGuiKey_Enter, true);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    assert(campaign_ui::drawUpdate(uin, style, zoom));
    ImGui::Render();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    // Iraq with a dug-in sector, known and suspected positions, and a line to hold.
    {
        dynamic::DynamicCampaignSlot iraq{};
        iraq.theaterId = 4;
        iraq.campaignKey = 2;
        iraq.playerFront = 1;
        iraq.ensureWorld();
        const auto worldDir = std::string(argc > 1 ? argv[1] : "World") + "\\iraq\\";
        const auto oldBoard = board;
        std::strcpy(board.world, "iraq");
        input.strategic = &iraq;
        input.worldDir = worldDir.c_str();
        auto& L = samplePrev;
        const auto* oldPreview = input.preview;
        input.preview = &L;
        // The Intel page, over a war in which the enemy lost half its fuel sites.
        {
            const auto before = iraq;
            render(1280, 720, "intel_start0");
            campaign_ui::reset();
            for (int t = 1; t <= 44; ++t) {
                if (t == 14) iraq.sectors[14].owner = uint8_t(dynamic::SectorOwner::Contested);
                if (t == 20) iraq.sectors[2].owner = uint8_t(dynamic::SectorOwner::Blue);
                if (t == 22) iraq.sectors[18].owner = uint8_t(dynamic::SectorOwner::Contested);
                iraq.economy.intelAccuracy = uint8_t(t < 26 ? 65 : 85);
                auto& hit = iraq.formations[t % dynamic::kMaxFormations];
                if (hit.valid && t % 2 && hit.pools[0].count > 2) hit.pools[0].count -= 2;
                if (hit.valid) hit.supply = uint8_t(std::max(20, hit.supply - t % 9));
                iraq.clock.addRest(6);
                iraq.tickFuel(t);
            }
            assert(iraq.validSlot());
            style = campaign_ui::Classic1998;
            click(292, 95);
            render(1280, 720, "intel_fuel");
            assert(!click(80, 685).cancel); // back to the map, not out of the campaign
            click(292, 95);
            io.AddMousePosEvent(300, 330);
            render(1920, 1080, "intel_hover");
            io.AddMousePosEvent(-100, -100);
            const char* names[] = {"intel_vehicles", "intel_supply", "intel_sectors"};
            io.DisplaySize = {1280, 720}; frame();
            for (int i = 0; i < 3; ++i) { click(150 + 105 * i + 40, 147); render(1280, 720, names[i]); }
            click(60, 147);
            render(3440, 1440, "intel_wide");
            render(640, 480, "intel_small");
            for (int i = 0; i < campaign_ui::StyleCount; ++i) {
                style = i;
                char name[24];
                std::snprintf(name, sizeof name, "intel_%c", 'A' + i);
                render(1280, 720, name);
            }
            style = campaign_ui::Classic1998;
            zoom = 150;
            render(1280, 720, "intel_150");
            zoom = 100;
            iraq = before;
            render(1280, 720, "intel_start");
            campaign_ui::reset();
        }
        const auto& sec = iraq.sectors[7];
        L.objGridX = sec.gx; L.objGridZ = sec.gz;
        L.blueGridX = sec.gx - 28; L.blueGridZ = sec.gz - 22;
        L.redGridX = sec.gx + 40; L.redGridZ = sec.gz + 26;
        L.bfGridX = sec.gx - 14; L.bfGridZ = sec.gz - 11;
        std::strcpy(L.world, "iraq");
        std::strcpy(L.sectorName, sec.name);
        L.line = strongpoint::plan(L.blueGridX, L.blueGridZ, L.objGridX, L.objGridZ, 3, 7u,
                                   [](float, float, float) { return true; }, [](float, float) { return 0.f; });
        assert(L.line.count == 2);
        for (int i = 0; i < 3; ++i) {
            constexpr int side[] = {-7, 7, 0};
            const float dx = 28 / 35.6f, dz = 22 / 35.6f, ahead = i == 2 ? -4.f : 5.f;
            auto& d = L.line.dug[L.line.dugCount++];
            d.x = (sec.gx - dx * ahead + dz * side[i]) * 100; d.z = (sec.gz - dz * ahead - dx * side[i]) * 100;
            d.fx = -dx; d.fz = -dz; d.vehicles = 4; d.tanks = i < 2;
            strongpoint::digIn(d, 2, i);
        }
        L.line.trenches[L.line.trenchCount++] = {sec.gx * 100 + 1500.f, sec.gz * 100 - 800.f, -.8f, -.6f};
        auto goal = [&](objectives::Kind kind, int gx, int gz, int type, const char* name) {
            auto& g = L.goals.goals[L.goals.count++];
            g.kind = kind; g.gx = gx; g.gz = gz; g.type = type;
            std::snprintf(g.name, sizeof g.name, "%s", name);
        };
        goal(objectives::Kind::Bunkers, sec.gx - 16, sec.gz - 12, 0, "Bunkers");
        goal(objectives::Kind::Main, sec.gx, sec.gz, 0, sec.name);
        goal(objectives::Kind::Site, sec.gx + 18, sec.gz - 16, objectives::Sam, "Tawakalna SAM Site");
        key(ImGuiKey_2);
        for (int i = 0; i < 7; ++i) {
            style = i;
            char name[24];
            std::snprintf(name, sizeof name, "iraq_map_%c", 'A' + i);
            render(1280, 720, name);
        }
        for (int m = 0; m < dynamic::kMaxMissions; ++m) if (iraq.missions[m].valid && iraq.missions[m].sectorIdx == 7) key(ImGuiKey(ImGuiKey_1 + m));
        style = campaign_ui::Classic1998;
        click(1100, 685);
        render(1280, 720, "iraq_attack");
        // The tactical map zooms towards the cursor, pans inside the battle area and fits again.
        {
            auto drawn = [&] { frame(); return ImGui::GetDrawData()->TotalVtxCount; };
            io.AddMousePosEvent(300, 300);
            const int fitted = drawn();
            io.AddMouseWheelEvent(0, 4);
            frame();
            for (int i = 0; i < 20; ++i) frame();
            assert(drawn() != fitted);
            render(1280, 720, "iraq_zoomed");
            io.AddMouseButtonEvent(0, true); frame();
            io.AddMousePosEvent(380, 340); frame(); frame();
            io.AddMouseButtonEvent(0, false); frame();
            for (int i = 0; i < 20; ++i) frame();
            render(1280, 720, "iraq_panned");
            io.AddMouseWheelEvent(0, -30); frame(); frame();
            io.AddMousePosEvent(300, 300); frame();
            assert(drawn() == fitted);
            io.AddMousePosEvent(-100, -100); frame();
        }
        std::snprintf(board.theater.lastAfterAction, sizeof board.theater.lastAfterAction,
                      "SAMs suppressed for 3 battles. NATO jets and helicopters can support hard missions.");
        render(1920, 1080, "iraq_hd");
        render(3440, 1440, "iraq_ultrawide");
        const int hadCp = iraq.economy.commandPoints;
        iraq.economy.commandPoints = 9;
        board.support = 1;
        render(1920, 1080, "iraq_force_hd");
        render(1280, 1700, "iraq_force_tall"); // the whole panel without scrolling
        for (int i = 0; i < 7; ++i) {
            style = i;
            if (i == 6) { render(3440, 1440, "iraq_force_wide"); render(900, 1000, "iraq_force_narrow"); }
            render(1280, 720, i == 6 ? "iraq_force_720" : "iraq_force_other");
        }
        style = campaign_ui::Classic1998;
        board.support = 0;
        // Orders come first, so the support buttons are a scroll away.
        auto scroll = [&](float notches) {
            io.AddMousePosEvent(950, 480);
            frame();
            io.AddMouseWheelEvent(0, notches);
            for (int i = 0; i < 3; ++i) frame();
        };
        scroll(-4);
        render(1280, 720, "iraq_force_scrolled");
        assert(click(855, 207).load == loadout::presets[loadout::TankKiller].load);
        assert(click(1020, 207).load == loadout::presets[loadout::BunkerBuster].load);
        {
            auto press = [&](int x, int y) { // these repeat while held, so they act on the way down
                io.AddMousePosEvent(float(x), float(y));
                frame();
                io.AddMouseButtonEvent(0, true);
                auto a = frame();
                io.AddMouseButtonEvent(0, false);
                assert(!frame().reload);
                return a;
            };
            const auto less = press(678, 268), more = press(755, 304), top = press(755, 376);
            assert(less.reload && less.load.n[0] == 19 && less.load.n[1] == 13);  // sabot out, HEAT in
            assert(more.reload && more.load.n[1] == 13 && more.load.n[0] == 19);  // HEAT in, sabot out
            assert(top.reload && top.load.n[3] == 5 && top.load.n[0] == 19);
            assert(!click(740, 435).reload);
        }
        assert(click(740, 435).support == 1);   // barrage
        assert(click(740, 474).support == 2);   // air cover
        assert(click(740, 508).recon);
        board.support = 3;                      // buying support must not move the buttons
        render(1280, 720, "iraq_force_bought");
        assert(click(740, 435).support == 1 && click(740, 474).support == 2 && click(740, 508).recon);
        board.support = 0;
        assert(key(ImGuiKey_2).mission < 0);    // the operation is settled on this page
        {   // The rocket launchers are the last button, one more scroll away.
            auto& level = board.offers[board.selectedIdx].difficulty;
            const int was = level;
            scroll(-1);
            for (int d : {1, was}) {
                level = d;
                render(1280, 720, d == 1 ? "iraq_force_sold" : "iraq_force_rockets");
                bool rockets = false;
                for (int y = 300; y < 520; y += 12) rockets |= click(740, y).support == dynamic::spending::Rockets;
                assert(rockets);
            }
            scroll(1);
        }
        assert(!click(950, 625).rest);
        iraq.economy.commandPoints = 2;         // 2 CP buys barrage or recon, not 4-CP air cover
        render(1280, 720, "iraq_force_poor");
        assert(click(740, 435).support == dynamic::spending::Barrage && !click(740, 474).support && click(740, 508).recon);
        board.support = 0;
        iraq.economy.commandPoints = int16_t(hadCp);
        campaign_ui::reset();
        render(3440, 1440, "iraq_ultrawide_map");
        key(ImGuiKey_KeypadEnter);
        board.theater.lastAfterAction[0] = 0;
        L.intelConfidencePct = 45;
        for (auto& m : iraq.missions) if (m.valid) m.intelConfidence = 45;
        render(1280, 720, "iraq_suspected");
        L.intelConfidencePct = 80;
        L.defending = true;
        L.goals = {};
        L.effectiveOpKind = 6;
        L.blueGridX = sec.gx + 5; L.blueGridZ = sec.gz + 3;
        L.bfGridX = L.blueGridX + 12; L.bfGridZ = L.blueGridZ + 7;
        L.line = strongpoint::planLine(L.blueGridX, L.blueGridZ, .86f, .51f, 3, 7u,
                                       [](float, float, float) { return true; }, [](float, float) { return 0.f; });
        assert(L.line.friendly && L.line.count == 2 && L.line.ownNets());
        for (auto& m : iraq.missions) if (m.valid && m.sectorIdx == 7) { m.opKind = 2; std::strcpy(m.title, "Hold 73 Easting"); }
        render(1280, 720, "iraq_hold");
        // An enemy platoon at an airfield ahead of the line. Its strength needs intel, the fact does not.
        const int fieldX = L.blueGridX + 20, fieldZ = L.blueGridZ + 8;
        L.goals.count = 2; L.goals.hold = true;
        L.goals.goals[0] = {objectives::Kind::Main, L.objGridX, L.objGridZ, 0, false, "73 Easting"};
        L.goals.goals[1] = {objectives::Kind::Site, fieldX, fieldZ, objectives::Airfield, false, "Safwan Airstrip"};
        L.line.dugCount = 1;
        L.line.dug[0] = {(fieldX + 3) * 100.f, (fieldZ - 7) * 100.f, -.86f, -.51f, 4, 4, 4, true, 39};
        render(1280, 720, "iraq_hold_airfield");
        L.intelConfidencePct = 45;
        for (auto& m : iraq.missions) if (m.valid) m.intelConfidence = 45;
        render(1280, 720, "iraq_hold_airfield_unscouted");
        L.intelConfidencePct = 80;
        for (auto& m : iraq.missions) if (m.valid) m.intelConfidence = 80;
        L.line.dugCount = 0;
        L.goals = {};
        render(1280, 1700, "iraq_hold_tall");
        click(100, 685);
        {
            // Fifteen sectors: one final battle. Then the ending, with both ways on.
            const auto before = iraq;
            for (int i = 0; i < dynamic::kMaxSectors; ++i) if (i != 19 && i != 14 && i != 4) {
                iraq.sectors[i].owner = uint8_t(dynamic::SectorOwner::Blue);
                iraq.sectors[i].control = 100;
            }
            iraq.repairMissionBoard();
            assert(iraq.war() == dynamic::War::Final);
            campaign_ui::reset();
            render(1280, 720, "iraq_final");
            render(1920, 1080, "iraq_final_hd");
            dynamic::BattleResult won{};
            won.won = true;
            won.redTotal = 21; won.blueTotal = 3;
            ++iraq.lastWins; ++iraq.lastBattles;
            const auto last = dynamic::resolveOperation(iraq, dynamic::missionAt(iraq, 0), won).report;
            iraq.repairMissionBoard();
            render(1280, 720, "iraq_won");
            assert(!key(ImGuiKey_Enter).accept);
            bool free = false, fresh = false;
            for (int y = 60; y < 420; y += 12) for (int x : {760, 1100}) {
                const auto a = click(float(x), float(y)).war;
                free |= a == campaign_ui::WarChoice::FreePlay;
                fresh |= a == campaign_ui::WarChoice::NewCampaign;
            }
            assert(free && fresh);
            campaign_ui::UpdateInput ending{iraq, &last, "iraq", worldDir.c_str()};
            io.DisplaySize = {1280, 720};
            for (int f = 0; f < 3; ++f) {
                ImGui_ImplOpenGL3_NewFrame();
                ImGui::NewFrame();
                campaign_ui::drawUpdate(ending, style, zoom);
                ImGui::Render();
            }
            if (argc > 2) {
                glClear(GL_COLOR_BUFFER_BIT);
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                std::vector<unsigned> pixels(1280 * 720);
                glReadPixels(0, 0, 1280, 720, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                auto* image = SDL_CreateSurfaceFrom(1280, 720, SDL_PIXELFORMAT_RGBA32, pixels.data(), 1280 * 4);
                assert(image && SDL_FlipSurface(image, SDL_FLIP_VERTICAL) && SDL_SaveBMP(image, "iraq_ending.bmp"));
                SDL_DestroySurface(image);
            }
            iraq = before;
        }
        input.strategic = &state;
        input.worldDir = dir.c_str();
        input.preview = oldPreview;
        board = oldBoard;
    }
    style = 0;
    zoom = 100;
    render(1920, 1080, "hd");
    render(3440, 1440, "wide");
    render(3840, 2160, "uhd");
    const auto original = state;
    for (auto& m : state.missions) m = {};
    for (auto& f : state.formations) {
        if (f.side != uint8_t(dynamic::Side::Red)) continue;
        for (auto& pool : f.pools) pool.count = 0;
        f.posture = uint8_t(dynamic::Posture::Depleted);
    }
    style = campaign_ui::Classic1998;
    render(1280, 720, "empty_victory");
    assert(!key(ImGuiKey_Enter).accept && !click(1120, 688).accept);
    assert(click(78, 688).cancel);
    auto& last = state.formations[6];
    last.pools[0].count = 1;
    last.posture = uint8_t(dynamic::Posture::Withdrawn);
    assert(!state.repairMissionBoard());
    render(1280, 720, "empty_regroup");
    assert(!key(ImGuiKey_KeypadEnter).accept);
    style = campaign_ui::NightOps;
    render(1280, 720, "empty_night");
    assert(click(600, 580).rest == 12);
    last.pools[0].count = 3;
    assert(state.repairMissionBoard() && campaign_ui::selectedMission(state) >= 0);
    assert(key(ImGuiKey_Enter).accept);
    style = campaign_ui::Classic1998;
    campaign_ui::reset();
    assert(!key(ImGuiKey_Enter).accept);
    assert(key(ImGuiKey_KeypadEnter).accept);
    state = original;
    style = 0;
    // Native LAN co-op host planning: standard mission choice, included requisition budget,
    // the orders of a solo battle. A tank with a player in it always deploys.
    {
        const auto savedBoard = board;
        const auto savedState = state;
        const auto* savedStrategic = input.strategic;
        const bool savedDamaged = input.damaged;
        const bool savedCoopLan = input.coopLan;
        const unsigned savedCrews = input.crews;
        state.economy.commandPoints = 10;
        state.economy.salvage = 10;
        for (auto& m : state.missions) if (m.valid) m.intelConfidence = 60;
        board.reqBudget = 5;
        board.reqSpent = 5;
        board.reqCount = 2;
        board.reqPids[0] = 1;
        board.reqPids[1] = 2;
        board.support = 0;
        input.strategic = &state;
        input.crews = 15;
        input.damaged = true;
        input.coopLan = true;
        const auto savedSeat = input.coopSeats[1];
        input.coopSeats[1].occupied = 2;
        std::strcpy(input.coopSeats[1].occupant, "WINGMAN");
        style = campaign_ui::NightOps;
        zoom = 100;
        campaign_ui::reset();
        render(1280, 720, "coop_night");
        // Mission choice and host rest work. Tanks 3 and 4 have no player and can stay behind.
        assert(key(ImGuiKey_2).mission == 1);
        assert(click(70, 580).crews == 0);
        assert(click(190, 580).crews == 0);
        assert(click(310, 580).crews == 11);
        assert(click(430, 580).crews == 7);
        assert(click(600, 580).rest == 12);
        // Switch to Task force tab.
        click(360, 97);
        render(1280, 720, "coop_force");
        bool sawRecon = false, sawPreset = false, sawBarrage = false, sawExtra = false, sawRush = false, sawLoad = false;
        // At the full free budget (5/5) a further platoon costs CP.
        for (int y = 135; y < 530; y += 16) {
            for (int x = 40; x < 740; x += 65) {
                const auto a = click(x, y);
                sawExtra |= a.delta == 1;
                assert(a.support != dynamic::spending::Resupply);
                sawBarrage |= a.support == dynamic::spending::Barrage;
                sawRush |= a.toggleRepairs;
                sawLoad |= a.reload;
                sawRecon |= a.recon;
                sawPreset |= (a.preset >= 0);
            }
        }
        assert(sawPreset && sawExtra && sawRush && sawLoad);
        render(1280, 1700, "coop_force_tall"); // the whole panel without scrolling
        for (int y = 135; y < 1400; y += 16) for (int x = 40; x < 740; x += 65) {
            const auto a = click(x, y);
            sawBarrage |= a.support == dynamic::spending::Barrage;
            sawRecon |= a.recon;
        }
        assert(sawRecon && sawBarrage);
        render(1280, 720, "coop_force");
        // Within included budget (3/5), adding a 2-pt platoon works and right-click removes.
        board.reqSpent = 3;
        board.reqCount = 1;
        board.reqPids[0] = 1;
        bool sawAdd = false, sawRemove = false;
        for (int y = 210; y < 440; y += 16) {
            for (int x = 60; x < 720; x += 70) {
                const auto a = click(x, y);
                if (a.delta == 1 && a.pid == 2) sawAdd = true;
                const auto r = click(x, y, ImGuiMouseButton_Right);
                if (r.delta == -1 && r.pid == 1) sawRemove = true;
            }
        }
        assert(sawAdd && sawRemove);
        // Step-flow (Classic1998) also renders cleanly and allows launch/cancel.
        style = campaign_ui::Classic1998;
        campaign_ui::reset();
        render(1280, 720, "coop_classic98");
        assert(!click(1100, 685).accept); // Map -> Task force
        render(1280, 720, "coop_classic98_force");
        assert(click(1100, 685).accept);
        assert(!click(80, 685).cancel);
        assert(click(80, 685).cancel);
        board = savedBoard;
        state = savedState;
        input.strategic = savedStrategic;
        input.damaged = savedDamaged;
        input.coopLan = savedCoopLan;
        input.coopSeats[1] = savedSeat;
        input.crews = savedCrews;
    }
    campaign_ui::shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
