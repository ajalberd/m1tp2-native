// Render the actual command board offscreen, without running a campaign or
// accessing its saves. Optional first argument is a World directory.
#define NOMINMAX
#include "campaign_ui.h"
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
    auto click = [&](int x, int y) {
        io.AddMousePosEvent(float(x), float(y));
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        auto a = frame();
        io.AddMousePosEvent(-100, -100);
        frame();
        return a;
    };
    click(900, 35);
    assert(style == 1);
    render(1280, 720, "atlas");
    click(1020, 35);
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
    style = 0;
    click(205, 97);
    render(1280, 720, "briefing");
    click(360, 97);
    render(1280, 720, "force");
    assert(click(175, 174).preset == 1);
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
    zoom = 100;
    render(1920, 1080, "hd");
    render(3440, 1440, "wide");
    render(3840, 2160, "uhd");
    input.strategic = nullptr;
    render(1280, 720, "enhanced");
    assert(key(ImGuiKey_3).mission == 2);
    assert(key(ImGuiKey_4).mission == -1);
    campaign_ui::shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
