// Render the actual command board offscreen, without running a campaign or
// accessing its saves. Optional first argument is a World directory.
#define NOMINMAX
#include "campaign_ui.h"
#include "campaign_map.h"
#include "campaign_spending_test.h"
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
    // Test 3-step sequential flow with a real locked tactical battle-box preview in Classic 98.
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
    assert(!click(1100, 685).accept); // Step 1 (Map) -> Step 2 (Tactical)
    render(1280, 720, "tactical");
    assert(!click(1100, 685).accept); // Step 2 (Tactical) -> Step 3 (Task force)
    assert(click(1100, 685).accept);  // Step 3 (Task force) -> accept/launch
    assert(!click(80, 685).cancel);   // Back from Task force -> Tactical
    assert(!click(80, 685).cancel);   // Back from Tactical -> Map
    assert(click(80, 685).cancel);    // Back from Map -> cancel
    input.preview = nullptr;
    render(1280, 720, "classic98");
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
    assert(click(580, 240).delta == 0);
    state.economy.commandPoints = 4;
    assert(click(580, 240).delta == 1);
    assert(click(580, 240, ImGuiMouseButton_Right).delta == -1);
    assert(state.economy.commandPoints == 4);
    input.strategic = nullptr;
    assert(click(580, 240).delta == 0);
    input.strategic = &state;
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
    assert(click(580, 240).pid == 2);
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
    // Pressing Enter dismisses the update screen.
    io.AddKeyEvent(ImGuiKey_Enter, true);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    assert(campaign_ui::drawUpdate(uin, style, zoom));
    ImGui::Render();
    io.AddKeyEvent(ImGuiKey_Enter, false);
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
    assert(!key(ImGuiKey_Enter).accept);
    assert(key(ImGuiKey_KeypadEnter).accept);
    state = original;
    style = 0;
    input.strategic = nullptr;
    render(1280, 720, "enhanced");
    key(ImGuiKey_D);
    assert(style == 0);
    assert(key(ImGuiKey_3).mission == 2);
    assert(key(ImGuiKey_4).mission == -1);
    campaign_ui::shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
