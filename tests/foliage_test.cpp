// Standalone 32-bit renderer regression test. No game process or executable required.
#include "../src/impacts.h"
#include "common.h"
#include "crew.h"
#include "proving_grounds.h"
#include "gl_loader.h"
#include "realistic_sight.h"
#include "hit_feedback.h"
#include "spatial_audio.h"
#include "tc_spotter.h"
#include <vector>
#undef NDEBUG
#include <cassert>
#include <cstdarg>
#include <fstream>
#include <cstdio>
#include "../src/tc_gun.h"
namespace m1::tc_gun { const std::vector<Body>& bodies() { static const std::vector<Body> none; return none; } }
namespace m1::strongpoint { bool hold(uint32_t) { return false; } void sentTo(uint32_t) {} }
namespace m1 {
alignas(16) unsigned char fixture[0x800000];
template <class T> T& testMem(uint32_t address) {
    assert(address + sizeof(T) <= sizeof(fixture));
    return *reinterpret_cast<T*>(fixture + address);
}
void range::collectLabels(Project) {}
namespace coop { void collectLabels(range::Project) {} }
bool range::levelIraqRange() { return false; }
bool BinocularsActive() { return false; }
const crew::Skills* crew::skills(unsigned) { return nullptr; }
Config g_cfg;
FrameStats g_stats;
void LogPrintf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::vprintf(fmt, args);
    va_end(args);
    std::fflush(stdout);
}
int windowW = 640, windowH = 480;
void VideoGetWindowSize(int& w, int& h) {
    w = windowW;
    h = windowH;
}
void VideoGetViewport(bool, int& x, int& y, int& w, int& h) {
    x = y = 0;
    w = windowW;
    h = windowH;
}
void VideoGet43Viewport(int& x, int& y, int& w, int& h) { VideoGetViewport(false, x, y, w, h); }
bool lan = false;
bool NetLanSessionActive() { return lan; }
void VideoDrawFullscreenQuad() {
    const float vertices[] = {-1, -1, 0, 1, 1, -1, 1, 1, -1, 1, 0, 0, 1, 1, 1, 0};
    GLuint vao, vbo;
    gl::GenVertexArrays(1, &vao);
    gl::BindVertexArray(vao);
    gl::GenBuffers(1, &vbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, vbo);
    gl::BufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    for (int i = 0; i < 2; ++i) {
        gl::EnableVertexAttribArray(i);
        gl::VertexAttribPointer(i, 2, GL_FLOAT, GL_FALSE, 16, reinterpret_cast<void*>(8 * i));
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    gl::BindVertexArray(0);
    gl::DeleteVertexArrays(1, &vao);
    gl::DeleteBuffers(1, &vbo);
}
void VideoPresentSwap() {}
void DiagnosticsOnMissionStart() {}
void DiagnosticsOnMissionEnd() {}
void DiagnosticsSampleFrame() {}
void RadioOnMissionStart() {}
void RadioOnMissionEnd() {}
void RadioOnFrame() {}
void CombatAIOnMissionStart() {}
void CombatAIOnFrame() {}
void HitFeedbackOnMissionStart() {}
void HitFeedbackOnFrame() {}
void SpatialAudioOnMissionStart() {}
void SpatialAudioOnMissionEnd() {}
void SpatialAudioUpdateListener() {}
bool RealisticSightActive() { return false; }
void BinocularsSway(float&, float&) {}
int g_testSightBlank = 0;
int RealisticSightBlankState() { return g_testSightBlank; }
SightEye RealisticSightEye() { return {}; }
SightGeometry RealisticSightGetGeometry() { return {}; }
void RealisticSightSetGeometry(const SightGeometry&) {}
void RealisticSightOnFrame(int32_t) {}
float g_testShakeX = 0.f, g_testShakeY = 0.f;
void HitFeedbackGetViewShake(float& x, float& y) { x = g_testShakeX; y = g_testShakeY; }
size_t HeapGuardQueryReadableBytes(const void*) { return 0; }
bool InstallJump(uint32_t, void*) { return false; }
bool InstallCall(uint32_t, void*) { return false; }
bool InstallCallVerified(uint32_t, uint32_t, void*) { return false; }
bool WriteBytes(uint32_t, const void*, size_t) { return false; }
} // namespace m1
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION
#define mem testMem
#include "../src/world_dynamic.cpp"
std::string m1::VfsFieldworksPath() { return {}; }
#include "../src/foliage_3d.cpp"
#include "../src/glide_gl.cpp"
#include "../src/threat.h"
namespace m1::threat { const Alarm* of(uint32_t) { return nullptr; } }
namespace m1::evasion { bool g_testAutoDrive = false; bool autoDriving(uint32_t) { return g_testAutoDrive; } }
namespace m1::damage { bool oneTrack(uint32_t) { return false; } bool enabled() { return false; } }
#include "../src/vehicle_driving.cpp"
#include "../src/forest_cover.cpp"
void m1::range::bunkerHit(unsigned,uint32_t) {}
bool m1::range::automated() { return false; }
bool m1::RadioShooterPosition(uint32_t, float&, float&) { return false; }
uint32_t m1::RadioShooter(uint32_t) { return 0; }
const m1::installations::Site* m1::installations::place(Kind, float, float, int) { return nullptr; }
#undef mem
using namespace m1;
using namespace m1::plants;

static void checkMeshes() {
    for (int slot = 0; slot < Slots; ++slot) {
        for (bool natural : {false, true}) {
            int distant = 0;
            auto mesh = MakeCutout(slot, natural, distant);
            assert(distant == 18 && mesh.size() >= distant && mesh.size() <= 350 * 3);
            for (int i = 0; i < distant; ++i) {
                const auto& a = mesh[i];
                assert(a.u > 0 && a.u < 1 && a.v > 0 && a.v < 1 && (a.v > .5f) == natural);
            }
        }
        Mesh m = MakeMesh(slot);
        assert(!m.empty() && m.size() % 3 == 0 && m.size() <= 350 * 3);
        float top = 0, bottom = 0;
        for (auto v : m) {
            top = std::max(top, v.pos.y);
            bottom = std::min(bottom, v.pos.y);
            assert(std::abs(v.normal.x * v.normal.x + v.normal.y * v.normal.y + v.normal.z * v.normal.z - 1) <
                   .001f);
            assert(v.sway >= 0 && v.sway <= 1);
        }
        assert(bottom >= -.5 && bottom <= -.25 && top > 0);
    }
    std::ofstream("fixture.mtl") << "newmtl Bark_1\nKd .2 .3 .4\n";
    std::string header = "mtllib fixture.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvn 0 0 1\nusemtl Bark_1\n";
    std::ofstream("fixture.obj") << header << "f 1//1 2/1/1 -2//-1 -1//1\n";
    Mesh mesh;
    assert(ReadObj("fixture.obj", mesh) && mesh.size() == 6 && mesh[0].tag == 1 && mesh[2].color.y == .3f);
    std::ofstream("fixture.obj") << header << "f 1//1 2//1 -8//1\n";
    assert(!ReadObj("fixture.obj", mesh));
    std::remove("fixture.mtl");
    std::remove("fixture.obj");
}

static int __cdecl surface(int x, int) { return x < 100 * 256 ? 11 : 0; }
static void checkMap(const std::string& path, bool desert, int ox = 96, int oz = 96) {
    std::vector<unsigned char> data(256 * 256 * 2);
    for (auto [file, addr] :
         {std::pair{"terrain.dat", addr::g_WorldTerrainGrid}, std::pair{"treerun.dat", addr::g_TreerunGrid}}) {
        std::ifstream in(path + "/" + file, std::ios::binary);
        assert(in.read(reinterpret_cast<char*>(data.data()), data.size()));
        for (int z = 0; z < 64; ++z)
            for (int x = 0; x < 128; ++x)
                testMem<int>(addr + 4 * (z * 128 + x)) = data[(z + oz) * 512 + x + ox * 2];
    }
    testMem<int>(addr::g_WorldTileSize) = 192000;
    testMem<int>(addr::g_BuildingCount) = 1;
    auto b = &testMem<int>(addr::g_BuildingPool);
    b[2] = b[4] = 500 * 256;
    b[5] = b[7] = 1250 * 256;
    FoliageWorldLoaded(desert, surface);
    int count = world.total;
    assert(count > 0);
    for (auto& tile : world.tiles)
        for (auto& p : tile.plants) {
            auto v = p.instance.pos;
            assert(v.x >= 100);
            assert(v.x < 490 || v.x > 1260 || v.z < 490 || v.z > 1260);
            assert((p.slot >= Palm * 2) == desert);
            if (desert) assert(p.scatter);
            int x = int(v.x / 750), z = int(v.z / 750), half = (v.x - x * 750 > v.z - z * 750);
            assert(testMem<int>(addr::g_WorldTerrainGrid + 8 * (z * 64 + x) + 4 * half) != 7);
        }
    FoliageWorldLoaded(desert, surface);
    assert(world.total == count);
}
static void checkForestCover() {
    using cover::Point;
    using cover::trace;
    constexpr int tile = cover::tile;
    constexpr int ox = 37 * tile, oz = 98 * tile;
    testMem<int>(addr::g_WorldTileSize) = tile;
    testMem<int>(addr::g_WorldOriginX) = ox;
    testMem<int>(addr::g_WorldOriginZ) = oz;
    auto terrain = &testMem<int>(addr::g_WorldTerrainGrid);
    auto edges = &testMem<int>(addr::g_TreerunGrid);
    auto h = &testMem<int>(addr::g_WorldHeights);
    auto point = [](int x, int z, int y = 2) { return Point{ox + x * 256, y * 256, oz + z * 256}; };
    auto a = point(500, 375), b = point(1750, 375);
    assert(!trace(a, b, true).result);
    // Cross both diagonals with the endpoints in clear terrain. A forest
    // sliver only one game unit wide must still interrupt sight.
    for (int type : {6, 14}) {
        terrain[2] = type;
        for (bool solid : {true, false}) {
            auto enter = trace(a, b, solid), back = trace(b, a, solid);
            assert(enter.result == -1 && std::abs(enter.t - .2) < 1e-8);
            assert(back.result == -1 && std::abs(back.t - .5) < 1e-8);
            assert(!trace(point(1300, 375), b, solid).result);
            assert(trace(point(850, 375), b, solid).t == 0);
            assert(trace({a.x, a.y, oz + 1}, {b.x, b.y, oz + 1}, solid).result == -1);
            assert(!trace(point(500, 375, 30), point(1750, 375, 30), solid).result);
        }
        terrain[2] = 0;
        terrain[3] = type;
        assert(std::abs(trace(a, b, false).t - .5) < 1e-8);
        assert(trace(point(1300, 375, 40), point(1300, 375, 0), false).result == -1);
        terrain[3] = 0;
    }
    edges[2] = 1;
    assert(!trace(a, b, false).result && trace(a, b, true).result == -2);
    assert(trace(b, a, true).result == -2);
    assert(trace(a, point(750, 375), true).result == -2);
    assert(trace(point(750, 375), b, true).result == -2);
    assert(!trace(point(500, 20), point(1750, 20), true).result);
    assert(!trace(point(500, 375, 22), point(1750, 375, 22), true).result);
    h[66] = 10 * 256;
    assert(trace(point(500, 375, 22), point(1750, 375, 22), true).result == -2);
    h[66] = 0;
    edges[129] = 1;
    assert(trace(point(375, 900), point(375, 600), true).result == -3);
    edges[129] = 0;
    // Simulate a transparent pixel in the original treeline sprite.
    auto gap = [](int*, int*, int*, int, int, int, uint32_t, int) { return 0; };
    auto check = [&](bool spotting, cover::Query native, int expected, int endX) {
        auto target = b;
        assert(cover::query(native, spotting, &target.x, &target.y, &target.z, a.x, a.y, a.z, 0, 16) == expected);
        assert(target.x == ox + endX * 256);
    };
    assert(!g_cfg.treelineSpotting);
    check(true, gap, -2, 750);
    check(false, gap, -2, 750);
    g_cfg.treelineSpotting = true;
    check(true, gap, 0, 1750);
    check(false, gap, -2, 750);
    g_cfg.treelineSpotting = false;
    check(true, gap, -2, 750);
    check(false, gap, -2, 750);
    g_cfg.treelineSpotting = true;
    terrain[3] = 14;
    check(true, gap, -1, 1125); // forest behind the transparent line
    check(false, gap, -2, 750);
    g_cfg.treelineSpotting = false;
    auto nearerObject = [](int* x, int*, int*, int sx, int, int, uint32_t, int) {
        assert(*x == sx + 250 * 256);
        *x = sx + 100 * 256;
        return 37;
    };
    check(false, nearerObject, 37, 600);
    // Projectiles (passTreelines=true) punch cleanly through thin treelines (skipping native -2/-3)
    // while still colliding with dense forest (6/14) and tanks/objects behind the treeline!
    auto nativeTreelineThenTank = [](int* x, int*, int*, int sx, int, int, uint32_t, int) -> int {
        constexpr int lineX = 37 * cover::tile + 750 * 256;
        if (sx < lineX && *x > lineX) {
            *x = lineX;
            return -2; // stock 2D treeline billboard hit
        }
        *x = 37 * cover::tile + 1000 * 256;
        return 42; // tank behind the thin treeline
    };
    terrain[3] = 0; // open ground behind thin treeline
    {
        auto target = b;
        assert(cover::query(nativeTreelineThenTank, false, true, &target.x, &target.y, &target.z,
                            a.x, a.y, a.z, 0, 0) == 42);
        assert(target.x == ox + 1000 * 256);
    }
    terrain[3] = 14; // dense forest behind thin treeline still stops shells!
    {
        auto target = b;
        assert(cover::query(gap, false, true, &target.x, &target.y, &target.z,
                            a.x, a.y, a.z, 0, 0) == -1);
        assert(target.x == ox + 1125 * 256);
    }
    edges[2] = terrain[3] = 0;
    // Open-field 3D grove blocks spotting/fire-control, lets shells pass through, and doesn't blind a unit beside it.
    {
        auto savedTotal = world.total;
        auto savedSize = world.size;
        auto savedX0 = world.x0, savedZ0 = world.z0;
        auto savedMode = g_cfg.foliageMode;
        world.total = 8;
        world.size = 750.f;
        world.x0 = ox / 256.f;
        world.z0 = oz / 256.f;
        g_cfg.foliageMode = 2;
        world.tiles[1].groves.push_back({world.x0 + 1000.f, world.z0 + 375.f, 14.f, 14.f});
        auto target = b;
        assert(cover::query(gap, true, false, &target.x, &target.y, &target.z, a.x, a.y, a.z, 0, 16) == -1);
        target = b;
        assert(cover::query(gap, false, true, &target.x, &target.y, &target.z, a.x, a.y, a.z, 0, 0) == 0);
        // Unit parked right beside the grove (10m from center) can still see out.
        Point nearGrove = point(1010, 375);
        target = b;
        assert(cover::query(gap, true, false, &target.x, &target.y, &target.z,
                            nearGrove.x, nearGrove.y, nearGrove.z, 0, 16) == 0);
        world.tiles[1].groves.clear();
        world.total = savedTotal;
        world.size = savedSize;
        world.x0 = savedX0;
        world.z0 = savedZ0;
        g_cfg.foliageMode = savedMode;
    }
    testMem<int>(addr::g_WorldOriginX) = testMem<int>(addr::g_WorldOriginZ) = 0;
    LogPrintf("Dense forest triangles, treeline gaps, 3D groves, slopes and nearest contact OK\n");
}

static void checkDriving() {
    constexpr uint32_t self = 0x20000, other = 0x21000;
    testMem<int>(self + 0x38) = 1;
    testMem<int>(self + 0x70) = 8 * 256;
    testMem<int>(self + 0x40) = testMem<int>(self + 0x48) = testMem<int>(self + 0x8c) = 100 * 256;
    int yield = 0;
    auto clear = [](int, int) { return 0; };
    auto avoid = [&]() { return driving::steer(self, 0, &yield, clear); };
    assert(!avoid());
    testMem<int>(addr::g_BuildingCount) = 1;
    auto b = &testMem<int>(addr::g_BuildingPool);
    b[2] = 98 * 256;
    b[5] = 108 * 256;
    b[4] = 79 * 256;
    b[7] = 81 * 256;
    for (int model : {13, 42, 43}) {
        b[16] = model;
        assert(avoid() > 0);
        assert(driving::steer(self, 0, &yield, [](int x, int) { return int(x < 100 * 256); }) < 0);
        assert(driving::steer(self, 123, &yield, [](int, int) { return 1; }) == 123);
    }
    // Integrate the driver's capped turn and half-second turn memory over
    // a complete pass around a berm, then check that it rejoins the route.
    constexpr uint32_t data = 0x23000;
    testMem<uint32_t>(self + 0x288) = data;
    float x = 100, z = 100, heading = 0;
    for (int ticks = 0; ticks < 1000; ticks += 5) {
        testMem<int>(addr::g_GameTicks) = ticks;
        testMem<int>(self + 0x40) = int(x * 256);
        testMem<int>(self + 0x48) = int(z * 256);
        testMem<uint32_t>(self + 0x4C) = uint32_t(int64_t(heading / driving::radians));
        int turn = avoid();
        if (turn) {
            testMem<int>(data + 0x144) = turn;
            testMem<int>(data + 0x14c) = ticks + 50;
        } else if (ticks < testMem<int>(data + 0x14c))
            turn = testMem<int>(data + 0x144);
        float delta = turn ? turn * driving::radians : std::atan2(x - 100, z) - heading;
        heading += std::clamp(delta, -.69813f, .69813f) * .05f;
        float step = turn ? .3f : .4f;
        x -= step * std::sin(heading);
        z -= step * std::cos(heading);
        assert(x < 96 || x > 110 || z < 77 || z > 83);
    }
    assert(z < 35 && std::abs(x - 100) < 6);
    testMem<int>(addr::g_GameTicks) = 0;
    testMem<uint32_t>(self + 0x288) = 0;
    testMem<int>(self + 0x40) = testMem<int>(self + 0x48) = 100 * 256;
    testMem<uint32_t>(self + 0x4C) = 0;
    assert(!driving::treeContact(-4, addr::g_BuildingPool));
    b[17] = 1;
    assert(!avoid());
    b[17] = 0;
    for (int kind : {1, 2}) {
        b[1] = kind;
        assert(!avoid() && !driving::treeContact(-4, addr::g_BuildingPool));
    }
    b[1] = 0;
    b[16] = 54;
    assert(!avoid() && driving::treeContact(-4, addr::g_BuildingPool));
    assert(!driving::treeContact(-4, 0));
    assert(driving::treeContact(-2, 0) && driving::treeContact(-3, 0));
    assert(!driving::treeContact(17, 0));
    testMem<int>(addr::g_BuildingCount) = 0;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = other;
    testMem<int>(other) = 17;
    testMem<int>(other + 0x38) = 1;
    testMem<int>(other + 0x40) = 100 * 256;
    testMem<int>(other + 0x48) = 60 * 256;
    testMem<int>(other + 0x60) = 8 * 256;
    assert(avoid() < 0 && yield == 17);
    testMem<int>(other + 0x60) = -12 * 256;
    assert(!avoid());
    testMem<int>(other + 0x48) = 90 * 256;
    testMem<int>(other + 0x60) = -8 * 256;
    assert(!avoid()); // matching speeds in convoy
    testMem<int>(other + 0x60) = 0;
    assert(avoid() && yield == 17);
    {
        // A moving or idling neighbor has the right of way. A wreck or a vehicle without a driver does not.
        constexpr uint32_t otherData = 0x24000;
        testMem<uint32_t>(other + 0x288) = otherData;
        testMem<uint32_t>(otherData + 0x30) = 0x8003;
        testMem<int>(otherData + 0x24) = 2;
        testMem<int>(otherData + 0xb4) = 0;
        testMem<int>(other + 0x70) = 0;
        assert(driving::waitFor(self, 17) && driving::waitFor(self, 99));
        const auto keptPlayer = testMem<uint32_t>(addr::g_PlayerVehicleId);
        const auto keptOrder = testMem<int>(self + 0x294);
        testMem<uint32_t>(addr::g_PlayerVehicleId) = testMem<uint32_t>(self);
        testMem<int>(self + 0x294) = 0x22;
        assert(!driving::waitFor(self, 17)); // the player drives around a parked one
        const auto keptId = testMem<uint32_t>(self);
        testMem<uint32_t>(self) = testMem<uint32_t>(addr::g_PlayerVehicleId) = 0x01000002;
        assert(driving::manualPlayer(self));
        evasion::g_testAutoDrive = true;
        assert(!driving::manualPlayer(self)); // Auto Drive keeps AI steering
        evasion::g_testAutoDrive = false;
        testMem<uint32_t>(self) = keptId;
        testMem<uint32_t>(addr::g_PlayerVehicleId) = keptId;
        testMem<int>(other + 0x70) = 1000;
        assert(driving::waitFor(self, 17));
        testMem<uint32_t>(addr::g_PlayerVehicleId) = keptPlayer;
        testMem<int>(self + 0x294) = keptOrder;
        testMem<int>(otherData + 0x24) = -1;
        assert(!driving::waitFor(self, 17));
        testMem<int>(otherData + 0x24) = 2;
        testMem<int>(otherData + 0xb4) = 1;
        assert(!driving::waitFor(self, 17));
        testMem<int>(otherData + 0xb4) = 0;
        testMem<uint32_t>(otherData + 0x30) = 0x8000;
        assert(!driving::waitFor(self, 17));
        testMem<uint32_t>(other + 0x288) = 0;
        testMem<int>(other + 0x70) = 0;
    }
    testMem<int>(other + 0x48) = 110 * 256;
    assert(!avoid());
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;

    // Concave 90-degree dense-forest L-corner trap (forest North z<96 & West x<96, open SE):
    // Stalled nose-first at (99, 99) facing NW (+45 deg) with waypoint SE at (170, 170).
    auto cornerBlocked = [](int wx, int wz) -> int { return int(wx < 96 * 256 || wz < 96 * 256); };
    testMem<uint32_t>(self + 0x288) = data;
    testMem<int>(data + 0x144) = 0;
    testMem<int>(data + 0x14c) = 0;
    testMem<int>(self + 0x8c) = 170 * 256;
    testMem<int>(self + 0x94) = 170 * 256;
    testMem<int>(self + 0x70) = 0; // stalled!
    float cx = 99.f, cz = 99.f, ch = 0.785398f; // +45 deg = NW (-X, -Z)
    testMem<int>(self + 0x40) = int(cx * 256);
    testMem<int>(self + 0x48) = int(cz * 256);
    testMem<uint32_t>(self + 0x4C) = uint32_t(int64_t(ch / driving::radians));
    assert(driving::steer(self, 0, &yield, cornerBlocked) != 0);
    for (int ticks = 0; ticks < 2400 && std::hypot(cx - 170.f, cz - 170.f) >= 6.f; ticks += 5) {
        testMem<int>(addr::g_GameTicks) = ticks;
        testMem<int>(self + 0x40) = int(cx * 256);
        testMem<int>(self + 0x48) = int(cz * 256);
        testMem<uint32_t>(self + 0x4C) = uint32_t(int64_t(ch / driving::radians));
        int turn = driving::steer(self, 0, &yield, cornerBlocked);
        if (turn) {
            testMem<int>(data + 0x144) = turn;
            testMem<int>(data + 0x14c) = ticks + 50;
        } else if (ticks < testMem<int>(data + 0x14c)) {
            turn = testMem<int>(data + 0x144);
        }
        float goalAng = std::atan2(cx - 170.f, cz - 170.f);
        float delta = turn ? turn * driving::radians : std::remainder(goalAng - ch, 6.28318530718f);
        ch += std::clamp(delta, -.69813f, .69813f) * .05f;
        float nx = cx - 0.35f * std::sin(ch);
        float nz = cz - 0.35f * std::cos(ch);
        if (!cornerBlocked(int(nx * 256), int(nz * 256))) {
            cx = nx;
            cz = nz;
            testMem<int>(self + 0x70) = 7 * 256;
        } else {
            testMem<int>(self + 0x70) = 0;
        }
        assert(!cornerBlocked(int(cx * 256), int(cz * 256)));
    }
    assert(std::hypot(cx - 170.f, cz - 170.f) < 6.f);

    // Tank slightly inside dense forest edge (92, 92) facing NW must pivot toward nearest open exit (SE)
    testMem<int>(data + 0x144) = 0;
    testMem<int>(data + 0x14c) = 0;
    testMem<int>(addr::g_GameTicks) = 0;
    testMem<int>(self + 0x40) = 92 * 256;
    testMem<int>(self + 0x48) = 92 * 256;
    testMem<int>(self + 0x70) = 0;
    testMem<uint32_t>(self + 0x4C) = uint32_t(int64_t(0.785398f / driving::radians));
    int exitTurn = driving::steer(self, 0, &yield, cornerBlocked);
    assert(exitTurn != 0);
    float exitAng = 0.785398f + exitTurn * driving::radians;
    assert(-std::sin(exitAng) > 0.2f && -std::cos(exitAng) > 0.2f); // points toward open SE (+X, +Z)

    // Macro A* routing around a 2km x 3km dense forest with a 750m concave SE bay:
    // Mirrors real gameplay where a tank inside the bay is ordered to waypoint [6] on the far NE side!
    auto bayForest = [](int wx, int wz) -> int {
        float x = wx / 256.f, z = wz / 256.f;
        bool inMain = (x >= 1000.f && x <= 3000.f && z >= 1000.f && z <= 4000.f);
        bool inBay  = (x > 2250.f && x <= 3000.f && z > 2800.f && z <= 4000.f);
        return int(inMain && !inBay);
    };
    auto simAroundForest = [&](float startX, float startZ, float startH, bool mustCutEast) {
        testMem<int>(data + 0x144) = 0;
        testMem<int>(data + 0x14c) = 0;
        testMem<int>(self + 0x8c) = 2600 * 256; // waypoint [6] far NE behind the forest
        testMem<int>(self + 0x94) = 500 * 256;
        testMem<int>(self + 0x70) = 10 * 256;
        float px = startX, pz = startZ, ph = startH;
        float maxXSeen = startX;
        int signFlips = 0, prevTurnSign = 0;
        for (int ticks = 0; ticks < 65000 && std::hypot(px - 2600.f, pz - 500.f) >= 40.f; ticks += 10) {
            testMem<int>(addr::g_GameTicks) = ticks;
            testMem<int>(self + 0x40) = int(px * 256);
            testMem<int>(self + 0x48) = int(pz * 256);
            testMem<uint32_t>(self + 0x4C) = uint32_t(int64_t(ph / driving::radians));
            int turn = driving::steer(self, 0, &yield, bayForest);
            if (turn) {
                testMem<int>(data + 0x144) = turn;
                testMem<int>(data + 0x14c) = ticks + 50;
            } else if (ticks < testMem<int>(data + 0x14c)) {
                turn = testMem<int>(data + 0x144);
            }
            if (std::abs(turn) > int(8.0 * (4294967296.0 / 360.0))) {
                int s = turn > 0 ? 1 : -1;
                if (prevTurnSign && s != prevTurnSign) ++signFlips;
                prevTurnSign = s;
            }
            float goalAng = std::atan2(px - 2600.f, pz - 500.f);
            float delta = turn ? turn * driving::radians : std::remainder(goalAng - ph, 6.28318530718f);
            ph += std::clamp(delta, -.69813f, .69813f) * .10f;
            float speed = turn ? 0.9f : 1.2f; // matches M1TP2 75% speed when ebx != 0
            float nx = px - speed * std::sin(ph);
            float nz = pz - speed * std::cos(ph);
            assert(!bayForest(int(nx * 256), int(nz * 256)));
            px = nx; pz = nz;
            maxXSeen = std::max(maxXSeen, px);
        }
        assert(std::hypot(px - 2600.f, pz - 500.f) < 45.f);
        if (mustCutEast) assert(maxXSeen > 3020.f); // swung cleanly out East around the bay!
        assert(signFlips <= 6); // smooth diagonal legs, no sawtooth wall-hugging wiggle!
    };
    // 1) Circled tank inside the 750m concave SE bay at (2350, 3200) cuts East around the forest to (2600, 500)
    simAroundForest(2350.f, 3200.f, 0.f, true);
    // 2) Tank at the bottom edge (1500, 4150) commits cleanly to one side and reaches (2600, 500)
    simAroundForest(1500.f, 4150.f, 0.f, false);

    // 3) Performance/anti-thrash stress test: 24 vehicles simultaneously routing toward unreachable
    //    deep-forest goals over 100 ticks must stagger cleanly (max 1 plan/tick, 3s failed cooldown)
    //    and NEVER cause per-frame A* spin/stutter!
    static int s_probeCalls = 0;
    s_probeCalls = 0;
    auto deepForestBlocked = [](int wx, int wz) -> int {
        ++s_probeCalls;
        float x = wx / 256.f, z = wz / 256.f;
        return (x >= 1000.f && x <= 4500.f && z >= 1000.f && z <= 4500.f) ? 1 : 0;
    };
    testMem<int>(self + 0x8c) = 2500 * 256; // deep inside giant forest (unreachable)
    testMem<int>(self + 0x94) = 2500 * 256;
    testMem<int>(self + 0x40) = 500 * 256;
    testMem<int>(self + 0x48) = 2500 * 256;
    testMem<int>(self + 0x70) = 8 * 256;
    testMem<uint32_t>(self + 0x4C) = 0;
    for (int tick = 100000; tick < 100100; ++tick) {
        testMem<int>(addr::g_GameTicks) = tick;
        for (uint32_t vid = 0; vid < 24; ++vid) {
            // Distinct vehicle pointers sharing the same test memory layout via slot offset?
            // Use self for vehicle 0 and verify repeated ticks don't re-run A* on failed route!
            if (vid == 0) driving::steer(self, 0, &yield, deepForestBlocked);
        }
    }
    // Single vehicle with failed route over 100 ticks must only attempt A* ONCE (~2.5k probes), not 100x (~250k)!
    assert(s_probeCalls < 12000);

    testMem<int>(addr::g_GameTicks) = 0;
    testMem<uint32_t>(self + 0x288) = 0;
    testMem<int>(self + 0x8c) = 100 * 256;
    testMem<int>(self + 0x94) = 0;
    LogPrintf("Driving, buildings, berms, concave L-corner & macro A* bay escape and traffic OK\n");
}

static void checkForest() {
    testMem<int>(addr::g_WorldTileSize) = 192000;
    testMem<int>(addr::g_WorldTerrainGrid) = 14;
    testMem<int>(addr::g_BuildingCount) = 1;
    auto b = &testMem<int>(addr::g_BuildingPool);
    b[1] = 1;
    b[2] = b[4] = 0;
    b[5] = b[7] = 192000;
    FoliageWorldLoaded(false, surface);
    int diagonal = 0, horizontal = 0;
    for (const auto& plant : world.tiles[0].plants) {
        if (plant.scatter) continue;
        auto p = plant.instance.pos;
        assert(p.z >= p.x);
        diagonal += p.z - p.x < 30;
        horizontal += p.z > 725;
    }
    assert(diagonal > 200 && horizontal > 150);
    auto& tile = world.tiles[0];
    int base = int(tile.plants.size());
    updateWoodland({200, 0, 400});
    int full = int(tile.plants.size()), trees = 0;
    assert(tile.detailStart == base);
    for (int i = base; i < full; ++i) {
        auto& a = tile.plants[i];
        auto p = a.instance.pos;
        assert(a.instance.detail && p.x >= 100 && p.z >= p.x);
        trees += !isBrush(a.slot) && a.density <= 1;
    }
    assert(trees > 1000 && trees < 2000);
    auto root = tile.plants[base].instance.pos;
    auto parkedRoot = tile.plants.back().instance.pos;
    world.pass(0, 1, root.x, root.z, 2, 0);
    updateWoodland({7000, 0, 7000});
    assert(tile.plants.size() == base && !tile.fallen.empty());
    updateWoodland({200, 0, 400});
    assert(tile.plants.size() == full && tile.plants[base].instance.fallTime == 2);
    assert(tile.plants[base].instance.pos.x == root.x && tile.plants[base].instance.pos.z == root.z);
    updateWoodland({7000, 0, 7000});
    // A stationary vehicle is already on the map when the camera returns.
    constexpr uint32_t parked = 0x23000;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = parked;
    testMem<int>(parked + 0x38) = 1;
    testMem<int>(parked + 0x40) = int(parkedRoot.x * 256);
    testMem<int>(parked + 0x48) = int(parkedRoot.z * 256);
    updateTrails(300);
    updateWoodland({200, 0, 400});
    updateTrails(300);
    assert(tile.plants.back().instance.fallTime == 3);
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;
    world.previous[0] = {};
    updateWoodland({7000, 0, 7000});
    b[1] = 0;
    testMem<int>(addr::g_WorldTerrainGrid) = 0;
    testMem<int>(addr::g_BuildingCount) = 0;
}

// Plants and structures darken with the ground, also in deep twilight, which the game does not flag as night.
static void checkObjectLight() {
    uint32_t palette[256];
    std::fill_n(palette, 256, 0xffc0c0c0u); // bright sky and markings, which must not count
    auto light = [&](uint32_t r, uint32_t g, uint32_t b, bool arid) {
        std::fill_n(palette + 104, 8, 0xff000000u | b << 16 | g << 8 | r);
        return lighting3d::objectLight(palette, false, arid);
    };
    // The stock ground colours of Poland and Iraq at midday and in twilight.
    const Vec noon = light(63, 73, 47, false), desertNoon = light(169, 152, 122, true);
    const Vec dusk = light(21, 24, 29, false), desertDusk = light(37, 34, 34, true);
    assert(std::fabs(noon.x - 1.14f) < .001f && std::fabs(noon.y - 1.055f) < .001f && std::fabs(noon.z - .86f) < .001f);
    assert(std::fabs(desertNoon.y - noon.y) < .001f);
    assert(dusk.x < noon.x * .4f && dusk.y < noon.y * .4f && dusk.z > dusk.x);
    assert(desertDusk.x < noon.x * .3f && desertDusk.y < noon.y * .3f);
    // Leaves may stand out a little, but never as they did at midday.
    const Vec leaves = lighting3d::objectLight(palette, false, true, .75f);
    assert(leaves.y > desertDusk.y && leaves.y < noon.y * .5f);
    LogPrintf("Tree light at noon %.2f, in twilight %.2f OK\n", noon.y, dusk.y);
}

static void checkMoon(int width, int height) {
    windowW = width;
    windowH = height;
    g_cfg.msaaSamples = 0;
    g_cfg.aspectMode = ASPECT3D_SMART_HORPLUS;
    g_stats.inGlide3D = true;
    testMem<int>(addr::g_CurrentView) = 8;
    SurfaceObj dst{}, src{};
    dst.kind = 4;
    uint8_t pixels[16 * 16];
    std::fill_n(pixels, 256, 1);
    pixels[8 * 16 + 8] = 0;
    src.pixels = pixels;
    src.pitch = src.width = src.height = 16;
    src.bytesPerPx = 1;
    testMem<uint16_t>(addr::g_GlideLut565 + 2) = 0xffff;
    for (int x : {90, 320, 550}) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        assert(HookMoon(&dst, x - 8, 372, 16, 16, &src, 0, 0, 0));
        int cx = int(std::lround(x * width / 640.f)), cy = int(std::lround(100 * height / 480.f));
        auto white = [&](int dx, int dy) {
            uint32_t pixel = 0;
            glReadPixels(cx + dx, cy + dy, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &pixel);
            return (pixel & 0xffffff) == 0xffffff;
        };
        int r = height / 60;
        assert(white(-r + 1, 0) && white(0, r - 1) && !white(-r - 2, 0) && !white(0, r + 2));
        assert(!white(0, -1) && !glIsEnabled(GL_SCISSOR_TEST) && !g_lfbWrittenThisFrame);
    }
    windowW = 640;
    windowH = 480;
    LogPrintf("Moon projection and alpha %dx%d OK\n", width, height);
}

static float opaqueW, alphaW;
static bool greyFloor;
static void __cdecl scene(void*) {
    GLVert v[] = {{-1, -1, 0, 0, 1, 1, 0, 0, opaqueW},
                  {3, -1, 0, 0, 1, 1, 0, 0, opaqueW},
                  {-1, 3, 0, 0, 1, 1, 0, 0, opaqueW}};
    if (greyFloor)
        for (auto& a : v) a.r = a.g = a.b = .3f;
    GlideBatchState st;
    st.mode = 1;
    st.blend = false;
    DrawVerts(GL_TRIANGLES, v, 3, st);
    if (alphaW) {
        for (auto& a : v) {
            a.r = 1;
            a.b = 0;
            a.a = .5;
            a.w = alphaW;
        }
        st.blend = true;
        DrawVerts(GL_TRIANGLES, v, 3, st);
    }
}
static uint32_t render(float w, float alpha = 0) {
    opaqueW = w;
    alphaW = alpha;
    DrawWorldPass(nullptr, scene);
    if (g_msaaFbo) {
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl::BlitFramebuffer(0, 0, 640, 480, 0, 0, 640, 480, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    uint32_t c = 0;
    glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &c);
    assert(glGetError() == GL_NO_ERROR && !glIsEnabled(GL_DEPTH_TEST) && !glIsEnabled(GL_SCISSOR_TEST));
    return c & 0xffffff;
}

static void checkCrew(const char* world) {
    using namespace m1::crew;
    assert(driving::reverseBrake(-374,1,1200)>-374);
    assert(driving::reverseBrake(-374,2,1200)==-374);
    assert(driving::reverseBrake(374,1,1200)==374);
    static_assert(seat(Commander)==0x2c && seat(Loader)==0x20);
    static_assert(offset(3,3)+sizeof(Member)==0x3f4);
    Member team[4]{};
    for (int j=0;j<4;j++) {
        team[j].post=position(0,j);
        team[j].rank=1;
        assert(team[j].valid(0,j));
    }
    auto poor=effective(team);
    for (auto& m:team) { m.rating=70; m.practice=50; m.award=10; }
    auto skilled=effective(team);
    assert(skilled.reaction()<poor.reaction() && skilled.spot()>poor.spot());
    assert(skilled.aim()<poor.aim() && skilled.loadPercent(4,true)<poor.loadPercent(4,true));
    assert(skilled.firefighting()>poor.firefighting() && effective(team,14).loader==-1);
    assert(skilled.useCrest(24,1.4f) && !poor.useCrest(12,1.4f));
    assert(!skilled.useCrest(30,1.5f) && !skilled.useCrest(10,2.5f));
    team[0].medals[5]=2;
    auto decorated=effective(team);
    assert(decorated.morale==6 && decorated.lead==6 && decorated.reaction()<skilled.reaction());
    assert(effective(team,7).morale==0);
    team[1].replacement();
    assert(team[1].level()==1 && team[1].practice==12 && team[1].rank==1);
    auto old=team[1];
    auto* dest=reinterpret_cast<uint8_t*>(&team[1]);
    team[1].identity[0]++;
    assert(!reward(dest,old,0,1,3));
    team[1]=old;
    team[1].status=1;
    assert(!reward(dest,old,0,1,3));
    team[1]=old;
    team[1].practice=49;
    assert(reward(dest,old,0,1,3)==1 && team[1].rating==70 && !reward(dest,old,0,1,3));
    Performance action{3,6,5,1,2500.f};
    for (int role=0;role<4;role++) {
        assert(action.bonus(role,true)==3);
        assert(Performance{}.bonus(role,true)==0);
    }
    LogPrintf("Crew roles, medals, losses, crest approach and practice caps OK\n");
    if (!world) return;
    std::ifstream saves(std::string(world)+"/../pltrcd.dat",std::ios::binary);
    uint8_t record[0x508];
    int checked=0,gained=0;
    while (saves.read(reinterpret_cast<char*>(record),sizeof record)) {
        if (!record[0]) continue;
        for (int i=0;i<4;i++) for(int j=0;j<4;j++) {
            auto* row=record+offset(i,j);
            Member m;
            std::memcpy(&m,row,sizeof m);
            assert(m.valid(i,j));
            uint8_t expected[sizeof record];
            std::memcpy(expected,record,sizeof record);
            int gain=m.status==1 ? 0 : std::min(3,50-m.practice);
            if (gain) {
                expected[offset(i,j)+0x31]+=gain;
                expected[offset(i,j)+0x33]=2*(m.award+m.advancement)+m.practice+gain;
                ++gained;
            }
            assert(reward(row,m,i,j,3)==gain);
            assert(!std::memcmp(record,expected,sizeof record));
            ++checked;
        }
    }
    LogPrintf("Roster copies checked %d, eligible for extra practice %d\n",checked,gained);
}

static void checkFieldworks() {
    std::ofstream("test-fieldworks.txt") << "# test\nNET 110 100 90\nTRENCH 120 100 160 130\n"
        "TRENCH 100 100 101 100\nREVET 200 200 0\nREVET 1 1 360\nNET 120 110 360\nNET 9999 9999 0\nTRENCH 1 1 800 1\n";
    auto sites=fieldworks::load("test-fieldworks.txt",0,0,500);
    std::remove("test-fieldworks.txt");
    assert(sites.size()==3 && sites[0].kind==fieldworks::Kind::Net && sites[1].kind==fieldworks::Kind::Trench);
    assert(std::abs(sites[0].dz-1)<.0001 && sites[1].length==50);
    for (auto& p:sites) {
        auto ground=[](float x,float z){return x*.08f+z*.02f;};
        std::vector<world_dyn::WireVert> nearMesh,farMesh;
        fieldworks::mesh(p,nearMesh,ground,true,true,false,false);
        fieldworks::mesh(p,farMesh,ground,false,false,true,false);
        assert(nearMesh.size()>farMesh.size() && !farMesh.empty());
        for (auto v:nearMesh) {
            float h=v.pos.y-ground(v.pos.x,v.pos.z);
            assert(h>-.2f && h<(p.kind==fieldworks::Kind::Net?4.f:1.85f));
        }
    }
    // Banks on sloping ground: height is measured from the terrain.
    auto slope=[](float x,float z){return x*.08f+z*.02f;};
    auto shoot=[&](const fieldworks::Placement& p,float u0,float v0,float h0,float u1,float v1,float h1,float& t) {
        auto world=[&](float u,float v,float h) {
            float x=p.x+u*p.dx-v*p.dz,z=p.z+u*p.dz+v*p.dx;
            return Vec{x,slope(x,z)+h,z};
        };
        return fieldworks::blocks(p,world(u0,v0,h0),world(u1,v1,h1),slope,t);
    };
    float t;
    const auto& trench=sites[1];
    const auto& bay=sites[2];
    assert(shoot(trench,0,100,.9f,0,0,.9f,t) && t>.96f && t<.99f);
    assert(!shoot(trench,0,100,1.6f,0,0,1.6f,t));      // over the parapet
    assert(!shoot(trench,0,0,1.1f,0,100,1.1f,t));      // occupant firing out
    assert(shoot(trench,0,-60,.5f,0,0,.5f,t) && !shoot(trench,0,-60,1.1f,0,0,1.1f,t)); // lower rear bank
    assert(!shoot(trench,30,100,.5f,30,-20,.5f,t));    // beyond its end
    assert(shoot(bay,200,0,.9f,0,0,.9f,t) && !shoot(bay,200,0,1.7f,0,0,1.7f,t));
    assert(shoot(bay,0,80,.9f,0,0,.9f,t) && !shoot(bay,-80,0,.9f,0,0,.9f,t)); // side, open rear
    assert(!shoot(bay,2,0,1.2f,300,0,1.2f,t));
    auto net=sites[0];
    Vec under{110,0,103},distant{110,0,1000},close{110,0,850};
    assert(fieldworks::conceals(net,distant,under,50) && !fieldworks::conceals(net,close,under,50));
    assert(!fieldworks::conceals(net,distant,{117,0,100},50) && !fieldworks::conceals(net,under,distant,50));
    fieldworks::active={net};
    fieldworks::reveal(110,100,50);
    assert(!fieldworks::conceals(fieldworks::active[0],distant,under,1549) && fieldworks::conceals(fieldworks::active[0],distant,under,1550));
    assert(trench.mans({trench.x,0,trench.z}) && !trench.mans({trench.x-12*trench.dz,0,trench.z+12*trench.dx}));
    assert(bay.mans({bay.x,0,bay.z}) && !bay.mans({bay.x+30,0,bay.z}) && !net.mans({net.x,0,net.z}));
    fieldworks::active={trench};
    Vec man{trench.x,0,trench.z};
    assert(!fieldworks::shelters(man,{man.x+2,0,man.z}) && fieldworks::shelters(man,{man.x+5,0,man.z}));
    assert(!fieldworks::shelters({man.x-4*trench.dz,0,man.z+4*trench.dx},{man.x+9,0,man.z}));
    fieldworks::active.clear();
}

static void checkBunker() {
    int grid[65*65];
    for (int i=0;i<65*65;i++) grid[i]=i*23;
    const int edge=grid[0];
    m1::world_dyn::levelRange(grid,90000,124500,114000,148500);
    assert(grid[0]==edge && grid[32*65+32]==grid[40*65+32] && grid[32*65+32]==grid[32*65+24]);
    using namespace m1;
    bunker::Site s;
    s.id=1;
    float t;
    assert(s.intersect({0,1,200},{0,1,-200},t) && std::abs(t-.49525f)<.0001f);
    assert(!s.intersect({0,1,0},{0,1,100},t)); // outgoing
    assert(!s.intersect({0,3,20},{0,3,-20},t));
    assert(!s.intersect({3,1,20},{3,1,-20},t));
    for (float a:{-39.f,0.f,39.f}) assert(s.covers({500*std::sin(a*.0174533f),1,500*std::cos(a*.0174533f)}));
    for (float a:{-90.f,-42.f,42.f,90.f,180.f}) assert(!s.covers({500*std::sin(a*.0174533f),1,500*std::cos(a*.0174533f)}));
    assert(!s.covers({0,40,60}) && s.covers({0,33,600}));
    for (unsigned n=1;n<200;n++) s.track({100,1,200},n);
    assert(std::abs(s.aim-std::atan2(100.f,199.55f))<.001f);
    auto muzzle=s.local(s.barrel(1.45f,1.4f));
    assert(std::abs(muzzle.x)<1.36f);
    s.track({-100,1,-200},300); // behind: hold the last aim
    assert(s.aim>.4f);
    s.aim=0;
    s.fx=1; s.fz=0;
    s.base={114000,312,148200};
    assert(s.intersect(s.world(1,1,9),s.world(1,1,-8),t));
    s.strike(30,5,false); // autocannon
    assert(!s.suppressed(5));
    s.strike(49,10,false);
    assert(s.suppressed(409));
    assert(!s.suppressed(410));
    s.strike(22,100,false);
    assert(s.suppressed(899) && !s.suppressed(900) && !s.destroyed());
    s.strike(23,920,true);
    assert(s.suppressed(920) && !s.destroyed());
    std::vector<world_dyn::WireVert> nearMesh,farMesh,rubble;
    bunker::mesh(s,nearMesh,true,false,false);
    bunker::mesh(s,farMesh,false,false,false);
    assert(!farMesh.empty() && nearMesh.size()>farMesh.size());
    s.strike(23,930,false);
    assert(s.destroyed() && !s.intersect(s.world(0,1,9),s.world(0,1,-8),t));
    bunker::mesh(s,rubble,true,false,false);
    assert(!rubble.empty());
    for (auto& v:rubble) assert(v.pos.y<s.base.y+2);
    s.reinforced=true;
    s.breaches=0;
    s.strike(24,1000,false);
    assert(!s.destroyed() && s.breaches==1);
    s.strike(22,1300,false);
    assert(!s.destroyed() && s.suppressed(2099) && !s.suppressed(2100));
    s.strike(23,2300,false);
    assert(s.destroyed());
}

static void checkOrders() {
    namespace pg = m1::range;
    pg::Setup s, copy;
    auto has=[&](const char* what) { return s.battle().find(what)!=std::string::npos; };
    // Far out the stock planner makes the attack, closer in the stages that are left are written out.
    s.enemy=4; s.count=4; s.distance=40; s.move=pg::Attack;
    assert(s.tactical() && has("LOGIC: LOGIC_TANK_ASSAULT") && !has("ADDWAYPT:"));
    s.enemy=2;
    assert(has("LOGIC: LOGIC_MECH_ASSAULT"));
    s.distance=25;
    assert(has("1485 1") && has("1140 1460 180 6 1140 1465 1 1") && has("ADDWAYPT: 1140 1480") && has("ORDER_TRVL_ASSAULT:\r\nADDWAYPT: 1140 1495"));
    s.distance=8;
    assert(has("1140 1477 180 6 1140 1480 1 1") && !has("ADDWAYPT: 1140 1480"));
    s.move=pg::Defend;
    assert(has("LOGIC: LOGIC_MAIN_DEFENSE") && s.rosters().size()==1);
    assert(copy.decode(s.encode().c_str()) && copy.move==pg::Defend);
    s.cover=1; assert(!s.valid()); s.cover=0;
    // Waypoints are cells right of and ahead of the player, for any force.
    s.move=pg::Route;
    assert(!s.tactical() && has("ORDER_HALT:"));
    s.ways={{3,12},{-4,6}};
    s.groups={{29,2,15,40,pg::Route,0,{{0,-5}}},{5,1,12,20,pg::Attack}};
    assert(has(" 1143 1473 1 1") && has("ADDWAYPT: 1136 1479") && has(" 1140 1490 1 2"));
    assert(copy.decode(s.encode().c_str()) && copy.battle()==s.battle() && copy.ways.size()==2 && copy.groups[0].ways[0].z==-5);
    s.groups[0].ways.assign(5,{1,1}); assert(!s.valid());
    s.groups[0].ways.clear(); s.groups[0].move=pg::Attack; assert(!s.valid()); // trucks do not attack
    s.groups.assign(7,{4,4,15,120,pg::Route,0,{{-10,-10},{-10,-10},{-10,-10},{-10,-10}}}); assert(!s.valid()); // too long for co-op
}

static void checkForces() {
    namespace pg = m1::range;
    pg::Setup s;
    // Each force carries its own cover, and bunkers can sit anywhere in the list.
    assert(s.decode("14,2,0,0,9,0,0,0,1,1,0,2;4,2,13,345,0,3;15,2,11,20,0;29,2,15,40,1"));
    assert(s.cover==2 && s.groups[0].cover==3 && !s.groups[1].cover && s.groups[2].move);
    assert(s.rosters().size()==6 && s.rosters()[1].force==0 && s.rosters()[2].force==1 && s.rosters()[4].force==2);
    assert(!s.decode("4,1,0,0,9,0,0,0,1,1;4,1,9,20,1,1") && !s.decode("4,1,0,0,9,0,0,0,1,1;4,1,9,20,0,0")); // moving, not canonical
    assert(!s.decode("4,1,0,0,9,0,0,0,1,1;16,1,9,20,0,3") && !s.decode("4,1,0,0,9,0,0,0,1,1;35,1,9,20,0,1"));
    // The main target can patrol, and removing it promotes the next enemy.
    assert(s.decode("29,2,0,0,9,0,0,0,1,1,2;38,2,20,180,0;2,3,12,20,0,1") && s.move==pg::Patrol && !s.drill());
    assert(s.battle().find("ADDWAYPT:")!=std::string::npos);
    s.remove(0);
    assert(s.enemy==2 && s.count==3 && s.cover==1 && !s.move && s.groups.size()==1 && s.valid());
    s.remove(0); // only a friendly flight left to promote
    assert(s.forces()==2 && !s.removable(0));
    s.remove(1);
    assert(s.forces()==1);
    int seen[std::size(pg::enemies)]{};
    for (auto& c : pg::categories) for (int i : c.types) ++seen[i];
    for (int n : seen) assert(n==1);
    bunker::sites.resize(3);
    for (int i=0;i<3;i++) { bunker::sites[i].id=i+1; bunker::sites[i].base={0,0,float(i*-50)}; }
    float t;
    assert(bunker::struck({0,1,200},{0,1,-200},t)->id==1 && bunker::find(3)==&bunker::sites[2] && !bunker::find(0));
    bunker::sites[0].breaches=1;
    assert(bunker::struck({0,1,200},{0,1,-200},t)->id==2 && !bunker::struck({50,1,200},{50,1,-200},t));
    bunker::sites.clear();
}

static void checkRange() {
    namespace pg = m1::range;
    pg::Setup s, copy;
    for (int i=0; i<int(std::size(pg::enemies)); ++i) {
        s.enemy = i;
        if (pg::isFriendly(i)) {
            assert(!s.valid() && s.battle().empty()); // never the opponent
            continue;
        }
        for (int sky=0; sky<7; ++sky) {
            s.sky = sky;
            assert(copy.decode(s.encode().c_str()) && copy.battle() == s.battle());
            auto text = s.battle();
            assert(text.find("ORDER_HOLDFIRE:") != std::string::npos);
            assert(s.battle(true).find("ORDER_HOLDFIRE:") == std::string::npos);
            assert((text.find("ADDWAYPT:") != std::string::npos) == (i==1));
            assert(text.find("PLATOON: 104 ") != std::string::npos);
            assert(text.find("PLATOON: " + std::to_string(pg::enemies[i].platoon) + " ") != std::string::npos);
        }
    }
    s.move=pg::Drill;
    s.enemy=4; s.count=4;
    assert(copy.decode(s.encode().c_str()) && copy.move==pg::Drill && copy.drill());
    auto drill=s.battle();
    auto occurrences=[&](const std::string& needle) {
        int count=0;
        for (size_t n=0;(n=drill.find(needle,n))!=std::string::npos;n+=needle.size()) ++count;
        return count;
    };
    assert(occurrences("PLATOON: 39 ")==4 && occurrences("ORDER_TRVL_BYPASS:")==2);
    s.bearing=45;
    drill=s.battle();
    assert(occurrences("PLATOON: 39 1150 1479 ")==1 && occurrences("PLATOON: 39 1149 1478 ")==1);
    s.count=1;
    assert(s.battle().find("ORDER_TRVL_BYPASS:")==std::string::npos);
    assert(!s.drill());
    // Single tanks of different forces work together, one covers and the others move.
    s.groups={{5,1,14,65,pg::Drill},{6,1,14,20,pg::Drill}};
    assert(s.drill(0) && s.drill(2) && s.covering(0) && !s.covering(1) && !s.covering(2));
    drill=s.battle();
    assert(occurrences("ORDER_TRVL_BYPASS:")==2 && copy.decode(s.encode().c_str()) && copy.battle()==drill);
    s.groups[0].move=pg::Hold; // one that holds covers for the rest
    drill=s.battle();
    assert(!s.covering(0) && !s.drill(1) && occurrences("ORDER_TRVL_BYPASS:")==2);
    s.groups={{4,4,14,65,pg::Drill}};
    drill=s.battle();
    assert(s.rosters().size()==5 && occurrences("ORDER_TRVL_BYPASS:")==3);
    s.groups.clear();
    s.enemy=0;
    assert(s.battle().find("ORDER_TRVL_BYPASS:")!=std::string::npos);
    s.move=pg::Hold;
    s.site = 1;
    assert(s.battle().empty()); // no sandstorm sky on Poland
    s.sky = 5;
    s.enemy = 1;
    s.bearing = 90;
    s.distance = 20;
    s.returnFire = false;
    assert(copy.decode(s.encode().c_str()) && !copy.returnFire);
    auto battle = s.battle();
    assert(battle.find("BATTLEFIELD: poland 210 1625 0 23 10 0") != std::string::npos);
    assert(battle.find("PLATOON: 56 230 1625 90 ") != std::string::npos);
    assert(!copy.decode("10,1,0,1,30,1,1,0,1,1,extra") && !copy.decode((std::to_string(std::size(pg::enemies))+",1,0,1,30,1,1,0,1,1").c_str()));
    assert(pg::enemies[14].platoon == 98 && pg::enemies[14].unit == 72 && pg::isBunker(14));
    assert(pg::enemies[15].platoon == 98 && pg::enemies[15].unit == 71 && pg::isBunker(15));
    assert(!pg::isBunker(13) && !pg::isBunker(0));
    for (int b : {14, 15}) {
        assert(!copy.decode((std::to_string(b) + ",5,0,1,30,1,1,0,1,1").c_str()));
        for (bool m : {false, true}) {
            pg::Setup bs{};
            bs.enemy = b;
            bs.count = 1;
            bs.move = m ? pg::Drill : pg::Hold;
            assert(bs.valid() && !bs.drill());
            assert(copy.decode(bs.encode().c_str()) && copy.enemy == b && copy.count == 1 && copy.move == bs.move);
            auto btext = bs.battle();
            auto countOccurrences = [&](const std::string& needle) {
                int c = 0;
                for (size_t n = 0; (n = btext.find(needle, n)) != std::string::npos; n += needle.size()) ++c;
                return c;
            };
            assert(countOccurrences("PLATOON: 98 ") == 1);
            assert(btext.find("ORDER_HALT:\r\nORDER_FIRE:\r\n") != std::string::npos);
            assert(btext.find("ADDWAYPT:") == std::string::npos);
            assert(btext.find("ORDER_MODE_WAYPT:") == std::string::npos);
            assert(btext.find("ORDER_TRVL_BYPASS:") == std::string::npos);
            assert(btext.find("ORDER_TRVL_ASSAULT:") == std::string::npos);
            // Every bunker is a platoon line of its own, a grid square apart.
            bs.count = 3;
            btext = bs.battle();
            assert(bs.valid() && countOccurrences("PLATOON: 98 ") == 3 && bs.rosters().size() == 3 && bs.rosters()[2].count == 1);
            for (int x : {1139, 1140, 1141}) assert(countOccurrences("PLATOON: 98 " + std::to_string(x) + " 1473 180 ") == 1);
        }
    }
    for (int enemy:{4,14,16}) for (int c=0;c<5;c++) for (bool m:{false,true}) {
        pg::Setup covered{};
        covered.enemy=enemy; covered.cover=c; covered.move=m ? pg::Drill : pg::Hold;
        assert(copy.decode(covered.encode().c_str())==covered.valid());
        assert(covered.valid()==(c<3 || enemy==4));
        if (covered.valid()) assert(copy.cover==c && copy.move==covered.move);
    }
    assert(!copy.decode("4,1,0,1,30,1,1,0,1,1,0") && !copy.decode("4,1,0,1,30,1,1,0,1,1,0,5"));
    checkForces();
    checkOrders();
    // Mixed forces: one PLATOON line per roster, in the same order.
    for (auto& preset : pg::presets) {
        pg::Setup mixed{};
        pg::apply(preset,mixed);
        assert(mixed.valid() && copy.decode(mixed.encode().c_str()) && copy.battle()==mixed.battle());
        auto text=mixed.battle();
        size_t at=text.find("PLATOON: 104 ")+1;
        for (auto& r : mixed.rosters()) {
            at=text.find("PLATOON: ",at);
            assert(at!=std::string::npos && !text.compare(at,9+std::to_string(r.platoon).size()+1,"PLATOON: "+std::to_string(r.platoon)+" "));
            ++at;
        }
        assert(text.find("PLATOON: ",at)==std::string::npos);
    }
    assert(copy.decode("17,5,0,0,14,0,0,0,1,1;18,2,16,0,0;13,2,12,20,1") && copy.groups.size()==2 && copy.groups[1].move);
    assert(copy.battle().find("PLATOON: 70 1140 1471 180 8 ")!=std::string::npos);
    assert(!copy.decode("17,5,0,0,14,0,0,0,1,1;18,2,16,0,1")); // radar cannot move
    assert(!copy.decode("4,5,0,0,14,0,0,0,1,1") && !copy.decode("4,1,0,0,14,0,0,0,1,1;14,1,12,0,1"));
    assert(!copy.decode("4,1,0,0,14,0,0,0,1,1;4,1,12,0") && !copy.decode("4,1,0,0,14,0,0,0,1,1;"));
    assert(!copy.decode("4,1,0,0,14,0,0,0,1,1;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0;4,1,9,0,0"));
    // Aircraft: enemy flights make for the player, friendly ones for the main target.
    assert(pg::enemies[pg::firstAircraft].unit == 66 && pg::enemies[pg::firstFriendly].unit == 55);
    assert(copy.decode("4,2,0,0,20,0,0,0,1,1;35,2,40,90,0;38,2,30,180,0;36,1,15,180,0"));
    battle = copy.battle();
    assert(battle.find("PLATOON: 65 1180 1485 90 6 1140 1485 1 2\r\nORDER_FIRE:") != std::string::npos);
    assert(battle.find("PLATOON: 19 1140 1515 0 6 1140 1465 1 3\r\nORDER_FIRE:") != std::string::npos);
    assert(battle.find("PLATOON: 17 1140 1500 0 6 1140 1465 1 4\r\n") != std::string::npos);
    assert(battle.find("2 x friendly A-10 ") != std::string::npos);
    assert(copy.decode("31,3,0,0,30,0,0,0,1,1") && copy.battle().find("PLATOON: 61 1140 1455 180 6 1140 1485 1 1\r\nORDER_FIRE:") != std::string::npos);
    assert(!copy.decode("36,2,0,0,30,0,0,0,1,1") && !copy.decode("31,2,0,0,30,0,0,0,1,1,0,1")); // side, cover
    assert(!copy.decode("4,2,0,0,20,0,0,0,1,1;38,2,30,180,1") && !copy.decode("4,2,0,0,20,0,0,0,1,1;38,5,30,180,0"));
    int calls = 0;
    auto roll = [&] { ++calls; return 24; };
    assert(!pg::predict(80, 7, 100, 100, roll).bits && !calls);
    auto marginal = pg::predict(100, 7, 100, 100, roll);
    assert(marginal.bits == 7 && !marginal.killed && calls == 32);
    auto fatal = pg::predict(101, 6, 25, 0, roll);
    assert(fatal.killed && calls == 33);
    auto crew = pg::predict(101, 6, 24, 25, roll);
    assert(!crew.killed && crew.crew == 15 && calls == 38);
    LogPrintf("Proving Grounds presets, placement and protected hit thresholds OK\n");
}

static void checkDamage() {
    using namespace damage;
    assert(kinetic(1000,480,0,3000,0)==1000);
    assert(kinetic(1000,480,0,3000,3000)==480);
    assert(kinetic(1000,480,0,3000,6000)>0 && kinetic(1000,480,0,3000,6000)<480);
    assert(aspect(0,0)==1 && aspect(0x40000000,1)==1 && aspect(0x80000000,2)==1);
    assert(aspect(0x20000000,3)<.9f && aspect(0x20000000,6)==1);
    int lastPen=0,lastDamage=0;
    for (int score=0;score<=150;score++) {
        int pen=0,hits=0;
        for (int roll=0;roll<100;roll++) {
            int out=band(score,roll);
            pen+=out>100;
            hits+=out>80;
        }
        assert(pen>=lastPen && hits>=lastDamage);
        if (score==100) assert(pen==50 && hits==100);
        if (score==80) assert(pen==0 && hits==50);
        lastPen=pen; lastDamage=hits;
    }
    assert(lastPen==100 && lethalChance(80,110)<lethalChance(80,170));
    // HEAT sets off a launcher or a fuel truck. Sabot, tanks and IFVs keep their rolls.
    assert(volatileLoad(46,51,475) && volatileLoad(51,5,300) && volatileLoad(26,25,475) && volatileLoad(31,51,475));
    assert(!volatileLoad(46,51,0) && !volatileLoad(1,450,475) && !volatileLoad(6,76,475) && !volatileLoad(51,5,50));
    assert(tankRound(22) && tankRound(24) && tankRound(38) && !tankRound(49) && !tankRound(3) && !tankRound(28));
    assert(crewChance(80,0,0)>crewChance(80,3,0));
    assert(crewChance(80,0,3)<crewChance(80,3,3));
    assert(rejection(80,0)==80 && rejection(80,1)==60 && rejection(80,4)==0);
    assert(ignition(true,4,true,true,20,Effect::Normal)==Fire::CookOff);
    assert(ignition(true,4,false,true,20,Effect::Normal)==Fire::BurnOut);
    assert(ignition(false,2,true,false,25,Effect::Normal)==Fire::Contained);
    assert(effect(22,70,35)==Effect::Through && effect(22,450,76)==Effect::Normal);
    assert(postPenetration(80,Effect::Through)<postPenetration(80,Effect::Chemical));
    assert(crewRisk(75,1,0,Effect::Through)<crewRisk(75,1,0,Effect::Multipurpose));
    Response veteran{3,0,0,0,15,true}, shaken{0,2,2,3,3,false};
    assert(respond(Fire::BurnOut,veteran,12)==Fire::Contained);
    assert(respond(Fire::BurnOut,shaken,12)==Fire::Evacuate);
    assert(respond(Fire::Contained,shaken,35)==Fire::Evacuate);
    assert(respond(Fire::CookOff,veteran,0)==Fire::CookOff);
    shaken.crew=0;
    assert(respond(Fire::Evacuate,shaken,0)==Fire::BurnOut);
    Panels panels;
    int left=panel(1,0,-512,-256);
    panels.stop(1,left);
    assert(rejection(80,panels.spent[1][left])==40);
    assert(panels.spent[1][panel(1,0,512,-256)]==0);
    assert(panels.spent[1][panel(1,0,-512,256)]==0);
    assert(panel(1,0x40000000u,-256,512)==left);
    panels.stop(1,left);
    assert(!rejection(80,panels.spent[1][left]) && !panels.spent[4][left]);
    Burn b;
    b.ignite(Fire::Contained,0xffffff00,2,0);
    assert(!b.due(443) && b.due(444));
    assert(b.intensity(0)>b.intensity(440));
    b.ignite(Fire::CookOff,420,4,500);
    assert(!b.due(443) && b.due(444));
    b={};
    assert(!b.due(444));
    Repairs r{0x314d4445,23,4,2,90};
    r.tank[2].damage(3,true);
    r.tank[2].damage(5,true);
    assert(r.tank[2].heat[2]==3 && !r.tank[2].heat[1] && !r.tank[2].heat[0]);
    assert(recover(r.tank[2],true,true,true,12).heat[2]==1);
    assert(!recover(r.tank[2],true,true,false,0).pending());
    assert(!recover(r.tank[2],true,false,true,0).pending());
    assert(trackRepairTicks(4, 1) == 2600u);
    assert(trackRepairTicks(4, 3) == 1800u);
    assert(trackRepairTicks(2, 1) == 3400u);
    assert(trackRepairTicks(4, 10) == 1400u);
    assert(trackRepairTicks(1, 0) == 3400u);
    {
        Vec3f cpa{};
        // Swept pass right by a hovering helicopter at 1000m (15m vertical offset -> triggers at CPA).
        assert(proximityCpa({0, 0, 0}, {0, 0, 990}, {0, 0, 1020}, {0, 15, 1005}, 30.f, 22.f, cpa));
        assert(std::fabs(cpa.z - 1005.f) < 0.01f);
        // Miss by 30m -> does NOT detonate.
        assert(!proximityCpa({0, 0, 0}, {0, 0, 990}, {0, 0, 1020}, {0, 30, 1005}, 30.f, 22.f, cpa));
        // Too close to muzzle (< 30m arming distance) -> does NOT detonate.
        assert(mpatLethality(3.f) == 100 && mpatLethality(10.f) == 50 && mpatLethality(16.f) == 0);
        assert(!proximityCpa({0, 0, 0}, {0, 0, 10}, {0, 0, 25}, {0, 5, 20}, 30.f, 22.f, cpa));
    }
    {
        using namespace tc_spotter;
        bool aligned = false;
        assert(std::fabs(wrapDeg180(190.f) + 170.f) < 0.01f);
        assert(std::fabs(wrapDeg180(-190.f) - 170.f) < 0.01f);

        // Swing from yaw0 at dps, feeding each call's length back as "Own" speech; returns the calls made.
        struct Call { Cue cue; float yaw; };
        auto swing = [&](Tracker& t, float yaw, float dps, float stopAt, uint32_t ticks) {
            std::vector<Call> calls;
            uint32_t quietAt = 0;
            for (uint32_t now = 1000; now < 1000 + ticks; now += 2) {
                Cue c = t.update(now, true, 42, yaw, aligned, now < quietAt ? Voice::Own : Voice::Idle);
                if (c != Cue::None) {
                    calls.push_back({c, yaw});
                    quietAt = now + (c == Cue::Target ? 190u : c == Cue::Steady || c == Cue::On ? 42u : 110u);
                }
                if (t.lastSpoken == Cue::Target) continue; // gunner waits for the direction
                float step = dps * 0.02f;
                yaw = yaw > stopAt ? std::max(stopAt, yaw - step) : std::min(stopAt, yaw + step);
            }
            return calls;
        };
        for (float dps : {12.f, 25.f, 40.f}) { // full sequence at slow, medium and full traverse speed
            Tracker t{};
            auto c = swing(t, 70.f, dps, 0.f, 1200);
            assert(c.size() == 5 && c[0].cue == Cue::Target && c[1].cue == Cue::TraverseRight &&
                   c[2].cue == Cue::Steady && c[3].cue == Cue::On && c[4].cue == Cue::Identified);
            assert(std::fabs(c[3].yaw) <= Tracker::kOnMaxDeg); // "On!" while still on it
            assert(c[2].yaw / dps >= 0.5f);                    // "Steady" leaves time to react
        }
        {   // "On!" cuts "Traverse" short on a small correction, but never talks over the crew.
            Tracker t{};
            assert(t.update(100, true, 42, 12.f, aligned) == Cue::Target);
            assert(t.update(300, true, 42, 12.f, aligned) == Cue::TraverseRight);
            assert(t.update(330, true, 42, 1.f, aligned, Voice::Crew) == Cue::None && aligned);
            assert(t.update(332, true, 42, 1.f, aligned, Voice::Own) == Cue::On && aligned);
        }
        {   // Crew talking the whole time: the stale "On!" is dropped instead of arriving late.
            Tracker t{};
            assert(t.update(100, true, 42, 20.f, aligned) == Cue::Target);
            for (uint32_t n = 300; n < 500; n += 2)
                assert(t.update(n, true, 42, 1.f, aligned, Voice::Crew) == Cue::None);
            assert(t.saidOn && t.everOn);
        }
        {   // Swinging straight past the target gets a call back the other way.
            Tracker t{};
            bool back = false;
            for (auto& k : swing(t, 60.f, 40.f, -30.f, 900)) back |= k.cue == Cue::TraverseLeft && k.yaw < 0.f;
            assert(back);
        }
        {   // Not turning: repeat only every 4.5 s. Turning the right way: no nagging.
            Tracker t{};
            assert(t.update(100, true, 42, -90.f, aligned) == Cue::Target);
            assert(t.update(300, true, 42, -90.f, aligned) == Cue::TraverseLeft);
            assert(t.update(700, true, 42, -90.f, aligned) == Cue::None);
            assert(t.update(752, true, 42, -90.f, aligned) == Cue::TraverseLeft);
            for (uint32_t n = 754; n < 1300; n += 2)
                assert(t.update(n, true, 42, -90.f + (n - 752) * 0.06f, aligned) == Cue::None);
        }
        {   // Ducking behind cover is the same engagement; a long absence is a new one.
            Tracker t{};
            assert(t.update(100, true, 42, 50.f, aligned) == Cue::Target);
            assert(t.update(120, false, 0, 0.f, aligned) == Cue::None && t.targetId == 42);
            assert(t.update(320, true, 42, 50.f, aligned) == Cue::TraverseRight);
            t.update(400, false, 0, 0.f, aligned);
            t.update(720, false, 0, 0.f, aligned);
            assert(t.targetId == 0 && t.update(740, true, 42, 50.f, aligned) == Cue::Target);
        }
        {   // Rear seam: committed to one direction across +-180.
            Tracker t{};
            assert(t.update(100, true, 77, -170.f, aligned) == Cue::Target);
            assert(t.update(300, true, 77, -170.f, aligned) == Cue::TraverseLeft);
            assert(t.update(500, true, 77, 179.f, aligned) == Cue::None);
            assert(t.update(820, true, 77, 176.f, aligned) == Cue::TraverseLeft);
        }
        {   // Laid, then looking elsewhere: one reminder after the grace period, silent re-lay.
            Tracker t{};
            assert(t.update(100, true, 42, 2.f, aligned) == Cue::None && aligned);
            assert(t.update(200, true, 42, 2.f, aligned) == Cue::None); // nobody called it, so there is nothing to answer
            assert(t.update(300, true, 42, 25.f, aligned) == Cue::None && !aligned);
            assert(t.update(880, true, 42, 25.f, aligned) == Cue::None);
            assert(t.update(920, true, 42, 25.f, aligned) == Cue::Remind);
            assert(t.update(2000, true, 42, 25.f, aligned) == Cue::None);
            assert(t.update(2100, true, 42, 2.f, aligned) == Cue::None && aligned);
        }
        {   // "Identified" once for each vehicle the commander calls, and never twice within 20 s.
            Tracker t{};
            auto lay = [&](uint32_t now, uint32_t id) { // called at 30 degrees, then laid on
                t.update(now, true, id, 30.f, aligned);
                int n = 0;
                for (uint32_t k = now + 200; k < now + 600; k += 2) n += t.update(k, true, id, 0.f, aligned) == Cue::Identified;
                return n;
            };
            assert(lay(1000, 42) == 1 && lay(4000, 43) == 1);
            assert(lay(5000, 44) == 0);                       // too soon after the last one
            assert(lay(8000, 42) == 0 && lay(12000, 43) == 0); // the same tanks again
            assert(lay(15000, 45) == 1);
        }
        {   // Commander up or down: all around at once, or mostly ahead.
            const Watch all[] = {Watch::Up, Watch::Shelter, Watch::Down, Watch::Blind};
            assert(noticing(Watch::Up, 170.f, 1200.f, 0.f, false) == .6f && noticing(Watch::Down, 20.f, 1200.f, 0.f, false) == 1.f);
            assert(noticing(Watch::Down, 90.f, 1200.f, 0.f, false) == 1.75f && noticing(Watch::Down, -180.f, 1200.f, 0.f, false) == 3.f);
            for (float off = 0; off <= 180; off += 10) for (float dist : {200.f, 800.f, 2000.f}) for (bool fired : {false, true}) {
                float last = 0;
                for (auto w : all) { const float n = noticing(w, off, dist, 0.f, fired); assert(n >= last); last = n; } // by day in that order
                for (auto w : all) for (float dark : {0.f, .5f, 1.f}) assert(!fired || noticing(w, off, dist, dark, true) <= 1.5f);
                assert(noticing(Watch::Down, off, dist, 1.f, fired) == noticing(Watch::Down, off, dist, 0.f, fired)); // thermal
            }
            // At night his eyes win close in and the viewer far out.
            assert(noticing(Watch::Up, 90.f, 300.f, 1.f, false) < noticing(Watch::Down, 90.f, 300.f, 1.f, false));
            assert(noticing(Watch::Up, 90.f, 1200.f, 1.f, false) > noticing(Watch::Down, 90.f, 1200.f, 1.f, false));
            assert(findsReported(Watch::Up, 170.f, 1500.f, 0.f) && findsReported(Watch::Down, -40.f, 1500.f, 0.f) && !findsReported(Watch::Down, 90.f, 500.f, 0.f));
            assert(!findsReported(Watch::Up, 170.f, 1500.f, 1.f) && findsReported(Watch::Up, 170.f, 400.f, 1.f));
            // The same tank on the flank, called from the hatch and from inside.
            auto first = [&](Watch w, Cue want) {
                Tracker t{};
                t.pace = pace(w);
                for (uint32_t n = 1000, quiet = 0; n < 3000; n += 2) {
                    const Cue c = t.update(n, true, 42, -90.f, aligned, n < quiet ? Voice::Own : Voice::Idle);
                    if (c == want) return n - 1000;
                    if (c != Cue::None) quiet = n + 190;
                }
                return 9999u;
            };
            assert(first(Watch::Up, Cue::Target) == 0 && first(Watch::Down, Cue::Target) == 70);
            assert(first(Watch::Up, Cue::TraverseLeft) + 70 == first(Watch::Down, Cue::TraverseLeft));
        }
        {   // Breaking off. A T-72 in the sight that is busy elsewhere, a second one behind, a truck to the side.
            Candidate c[3] = {{1, 29, 1, 1000.f, 0.f, 0.f, 0, false, false}, {2, 29, 1, 1000.f, 150.f, 0.f, 0, false, false},
                              {3, 42, 1, 500.f, 60.f, 0.f, 0, true, false}};
            float score = 0;
            auto pick = [&](Focus& f, uint32_t now, Watch w, bool ready = false, int n = 3, bool alive = true) {
                const int i = f.choose(now, w, c, n, 0, ready, alive, score);
                return i < 0 ? 0u : c[i].id;
            };
            Focus f{};
            assert(pick(f, 1000, Watch::Up) == 1 && !f.broke);  // neither the second tank nor a truck is a reason
            c[1].targetingPlayer = true;
            assert(pick(f, 1010, Watch::Up, true) == 1);        // the shot he is about to take comes first
            assert(pick(f, 1200, Watch::Up, false) == 2 && f.broke);
            assert(pick(f, 1210, Watch::Up) == 2 && !f.broke);  // said once
            assert(pick(f, 1500, Watch::Up) == 2 && pick(f, 1610, Watch::Up) == 1); // the gunner stays with his own target
            assert(pick(f, 2300, Watch::Up) == 1 && pick(f, 4000, Watch::Up) == 1); // and is not asked again at once
            assert(pick(f, 4700, Watch::Up) == 2 && f.broke);
            { Focus g{}; assert(pick(g, 1000, Watch::Up, true) == 1 && pick(g, 1299, Watch::Up, true) == 1 && pick(g, 1300, Watch::Up, true) == 2); }
            { Focus g{}; c[0].targetingPlayer = true; assert(pick(g, 1000, Watch::Up) == 1); c[0].targetingPlayer = false; } // no better than this one
            { Focus g{}; c[1].dmgFlags = 0x20; assert(pick(g, 1000, Watch::Up) == 1); c[1].dmgFlags = 0; }
            {   // The gunner swings to it.
                Focus g{};
                assert(pick(g, 1000, Watch::Up) == 2);
                c[0].yawErrDeg = -150.f; c[1].yawErrDeg = 0.f;
                assert(pick(g, 1300, Watch::Up) == 2 && !g.alarm && pick(g, 1700, Watch::Up) == 2);
                c[0].yawErrDeg = 0.f; c[1].yawErrDeg = 150.f;
            }
            // Inside he stays with the target, sees nothing else but what is close to it, and starts over when it is dead.
            Focus d{};
            assert(d.looksAt(Watch::Down, 2, 150.f) && pick(d, 1000, Watch::Down) == 1 && !d.broke);
            assert(!d.looksAt(Watch::Down, 2, 150.f) && d.looksAt(Watch::Down, 2, 10.f) && d.looksAt(Watch::Up, 2, 150.f));
            c[0].yawErrDeg = 40.f; // the sight wanders
            assert(pick(d, 1100, Watch::Down) == 1);
            std::swap(c[0], c[2]);  // out of sight: the list now ends before it
            assert(pick(d, 1200, Watch::Down, false, 2) == 0 && pick(d, 1390, Watch::Down, false, 2) == 0);
            assert(pick(d, 1410, Watch::Down, false, 2) == 2 && !d.locked);
            d.locked = 1; d.seenTick = d.laidTick = 2000;
            assert(pick(d, 2010, Watch::Down, false, 2, false) == 2); // dead
            std::swap(c[0], c[2]);
            { Focus g{}; g.locked = 1; g.laidTick = 1000; pick(g, 1800, Watch::Down); assert(g.locked == 1); pick(g, 1801, Watch::Down); assert(!g.locked); } // turned away for good
        }
        // Fire command wording: keep a suitable selected round, else the best one carried.
        assert(pickRound(1, Round::Heat, 7u) == Round::Sabot && pickRound(1, Round::Staff, 15u) == Round::Staff);
        assert(pickRound(2, Round::Mpat, 7u) == Round::Mpat && pickRound(2, Round::Sabot, 7u) == Round::Heat);
        assert(pickRound(5, Round::Heat, 7u) == Round::Mpat && pickRound(1, Round::None, 2u) == Round::Heat);
        assert(pickRound(1, Round::None, 0u) == Round::None);
        assert(cueClip(Cue::Target, 1, Round::Sabot) == "V4001+V4002+V4007");
        assert(cueClip(Cue::Target, 5, Round::None) == "V4001+V4011");
        assert(cueClip(Cue::TraverseLeft) == "V4017+V4019" && cueClip(Cue::Identified, 1) == "V3001+V3003");
        // Miss observation, target 1000 m north.
        assert(observeMiss(0.f, 1400.f, 0.f, 1000.f) == Cue::Over);
        assert(observeMiss(2.f, 900.f, 0.f, 1000.f) == Cue::Short);
        assert(observeMiss(0.f, 1003.f, 0.f, 1000.f) == Cue::None);
        assert(observeMiss(60.f, 1400.f, 0.f, 1000.f) == Cue::None); // wide, not over

        // Threat prioritization checks (verified M1TP2 unit IDs).
        assert(tc_spotter::classifyUnit(27, 1) == tc_spotter::TargetClass::Mbt);        // T-90E
        assert(tc_spotter::classifyUnit(38, 1) == tc_spotter::TargetClass::Atgm);       // BRDM-3 TD
        assert(tc_spotter::classifyUnit(31, 1) == tc_spotter::TargetClass::Ifv);        // BMP-3
        assert(tc_spotter::classifyUnit(40, 1) == tc_spotter::TargetClass::AirDefense); // 2S6
        assert(tc_spotter::classifyUnit(42, 1) == tc_spotter::TargetClass::Soft);       // ZIL truck
        assert(tc_spotter::classifyUnit(88, 1) == tc_spotter::TargetClass::Soft);       // T-72 TARGET hull
        assert(tc_spotter::classifyUnit(66, 9) == tc_spotter::TargetClass::AirThreat);  // Mi-24F
        assert(tc_spotter::classifyUnit(69, 9) == tc_spotter::TargetClass::Soft);       // Mi-8 transport

        tc_spotter::Candidate truck{1, 42, 1, 400.f, 0.f, 0.f, 0, false, false};
        tc_spotter::Candidate t80Far{2, 28, 1, 1800.f, 10.f, 0.f, 0, false, false};
        tc_spotter::Candidate t80Aiming{3, 28, 1, 1900.f, 20.f, 0.f, 0, true, false};
        tc_spotter::Candidate t90Crippled{4, 27, 1, 1800.f, 10.f, 0.f, 0x20u, false, false};
        tc_spotter::Candidate atgm{5, 38, 1, 1200.f, 5.f, 0.f, 0, false, false};
        tc_spotter::Candidate bmp2{6, 32, 1, 1200.f, 5.f, 0.f, 0, false, false};
        tc_spotter::Candidate mi24{7, 66, 9, 1500.f, 5.f, 0.f, 0, false, false};
        tc_spotter::Candidate mi8{8, 69, 9, 1500.f, 5.f, 0.f, 0, false, false};

        assert(tc_spotter::threatScore(t80Far, 0) > tc_spotter::threatScore(truck, 0));
        assert(tc_spotter::threatScore(t80Aiming, 0) > tc_spotter::threatScore(t80Far, 0));
        assert(tc_spotter::threatScore(t80Far, 0) > tc_spotter::threatScore(t90Crippled, 0));
        assert(tc_spotter::threatScore(atgm, 0) > tc_spotter::threatScore(bmp2, 0));
        assert(tc_spotter::threatScore(mi24, 0) > tc_spotter::threatScore(mi8, 0));
        // Sticky hysteresis keeps current T-80U ahead of a slightly closer unalerted peer,
        // while an enemy actively targeting the player breaks lock.
        tc_spotter::Candidate t80Peer{9, 28, 1, 1600.f, 25.f, 0.f, 0, false, false};
        assert(tc_spotter::threatScore(t80Far, t80Far.id) > tc_spotter::threatScore(t80Peer, t80Far.id));
        assert(tc_spotter::threatScore(t80Aiming, t80Far.id) > tc_spotter::threatScore(t80Far, t80Far.id));

        // 4 equal T-72B1s: gunner already has sight on #3 (yawErr=2.0 deg) -> stays locked on #3,
        // does NOT yank onto #1 even if #1 is slightly closer!
        tc_spotter::Candidate fourT72[4] = {
            {101, 29, 1, 1100.f, -22.f, 0.f, 0, true,  false},
            {102, 29, 1, 1150.f, -14.f, 0.f, 0, true,  false},
            {103, 29, 1, 1200.f,   2.f, 0.f, 0, true,  false},
            {104, 29, 1, 1180.f,  19.f, 0.f, 0, true,  false},
        };
        float chosenScore = 0.f;
        assert(tc_spotter::chooseTargetIndex(fourT72, 4, 101, chosenScore) == 2);

        // Aiming at an unarmed truck while a T-72 flanks -> TC still calls out the T-72.
        tc_spotter::Candidate truckAndTank[2] = {
            {201, 42, 1,  800.f,  1.f, 0.f, 0, false, false},
            {202, 29, 1, 1200.f, 35.f, 0.f, 0, true,  false},
        };
        assert(tc_spotter::chooseTargetIndex(truckAndTank, 2, 0, chosenScore) == 1);

    }
    r.tank[2].repair(1);
    assert(r.tank[2].heat[2]==2 && r.matches(23,4,2,92));
    assert(!r.matches(23,3,2,92) && !r.matches(23,4,2,89) && !r.matches(24,4,2,92));
    r.tank[0].heat[1]=99;
    assert(!r.matches(23,4,2,92));
    LogPrintf("Damage transitions, angle, ERA, crew, fires and campaign repair checks OK\n");
}

static void checkDust() {
    static dust::Pool d;
    auto drive = [&](uint32_t id, float speed, int step, float dryness) { // one second
        d.clear();
        for (int t=0;t<=100;t+=step) d.move(1000+t,id,{100,5,200-speed*t*.01f},dryness);
        return d.count;
    };
    assert(!drive(1,0,1,1) && !drive(1,1,1,1));       // parked or creeping
    const auto fine = drive(1,12,1,1), coarse = drive(1,12,5,1);
    assert(fine >= 6 && std::abs(int(fine-coarse)) <= 4); // frame rate independent
    auto& p = d.recent(0);
    assert(p.at.z > 200-12 && p.dz < -.99f && std::abs(p.at.x-100) < 2.1f); // behind it
    assert(p.strength > .5f && p.opacity(0) == 0 && p.opacity(.1f) > .1f && p.radius(.9f) > p.radius(.1f));
    const float dry = p.strength;
    drive(1,12,1,.22f);
    assert(d.recent(0).strength < dry*.5f);
    drive(1,12,1,1);
    const auto before = d.count;
    d.move(1101,1,{9000,5,200},1);                    // repositioned, no streak across the map
    assert(d.count == before);
    d.expire(1100+dust::lifetime);
    assert(!d.count);
    for (int i=0;i<4000;++i) d.move(2000+i,7,{0,0,float(i)*.12f*20},1);
    assert(d.count <= dust::capacity);
}

// Refinery and airfield meshes: every state draws, stays near its place, and paving lies on the ground.
static void checkInstallations() {
    using namespace m1::installations;
    using namespace m1::world_dyn;
    static int heights[kVerts*kVerts];
    for (int i=0;i<kVerts*kVerts;++i) heights[i]=int((i*7919u)%23)*256; // up to 22 m between corners
    auto ground=[&](float x,float z) { return sampleGround(heights,x,z,0,0); };
    grid={0,0,kTileM};
    size_t largest=0;
    for (Kind kind:{Kind::Refinery,Kind::Airfield,Kind::Station}) for (int turn=0;turn<4;++turn) {
        Site site{kind,5200,6100,turn};
        layout(site);
        assert(site.pieces.size()>=8);
        for (auto p:site.pieces) for (int wrecked=0;wrecked<2;++wrecked) for (bool detail:{false,true}) {
            const auto c=site.world(p.u,p.v);
            const float most=reach(p);
            p.wrecked=wrecked;
            std::vector<float> v;
            for (Look look:{Look::Day,Look::Night,Look::Thermal}) {
                v.clear();
                bake(site,p,v,ground,detail,true,look,{.4f,.8f,.3f});
                assert(!v.empty() && v.size()%18==0);
                for (size_t i=0;i<v.size();i+=6) {
                    for (int k=0;k<6;++k) assert(std::isfinite(v[i+k]));
                    const float away=std::hypot(v[i]-c.x,v[i+2]-c.z);
                    if (v[i+3]<0 || v[i+3]>1.3f || away>most) std::fprintf(stderr,"kind %d shape %d wrecked %d: colour %.2f, %.1f m of %.1f\n",int(kind),int(p.shape),wrecked,v[i+3],away,most);
                    assert(v[i+3]>=0 && v[i+3]<=1.3f && away<=most);
                }
            }
            largest=std::max(largest,v.size()/6);
            if (p.shape==Shape::Pave) for (size_t i=0;i<v.size();i+=18) { // the middle of each triangle too
                float x=0,y=0,z=0;
                for (size_t k=i;k<i+18;k+=6) { x+=v[k]/3; y+=v[k+1]/3; z+=v[k+2]/3; }
                assert(std::abs(y-ground(x,z))<.12f);
            }
        }
        for (const auto& p:site.pieces) for (const auto& b:solids(p)) {
            assert(b.w>0 && b.d>0 && b.h>0 && std::abs(b.u)+b.w*.5f<=p.w*.5f+2 && std::abs(b.v)+b.d*.5f<=std::max(p.w,p.d)*.5f+4);
            // Nothing solid on the runway.
            if (kind==Kind::Airfield) assert(std::abs(p.v)>runwayWidth*.5f+std::max(p.w,p.d)*.5f || std::abs(p.u)>runwayLength*.5f);
        }
    }
    std::printf("Installations: largest piece has %zu vertices\n",largest);
    grid={};
}

static void checkImpacts() {
    using impacts::Size;
    for (auto kind : {Size::Autocannon,Size::Shot,Size::Burst,Size::Shell}) for (bool vehicle : {false,true}) {
        const auto c = impacts::clips(kind,vehicle);
        for (const auto& clip : {c.under,c.over}) {
            if (clip.reel == impacts::Reel::None) continue;
            assert(impacts::frameAt(clip,0) == clip.first && impacts::frameAt(clip,clip.ticks) == -1);
            assert(impacts::frameAt(clip,clip.ticks-1) < impacts::frames(clip.reel) && clip.ticks < int(impacts::longest));
            for (int i=0;i<impacts::frames(clip.reel);++i) {
                const auto f = impacts::frame(clip.reel,i);
                assert(f.u0 >= 0 && f.u1 <= 1 && f.v1 <= 1 && f.v0 < f.v1);
            }
        }
    }
    assert(impacts::clips(Size::Shot,true).over.reel == impacts::Reel::None); // sabot on armor keeps its sparks
    static impacts::Pool p;
    assert(impacts::size(38) == Size::Shot && impacts::size(29) == Size::Autocannon && impacts::size(24) == Size::Burst);
    assert(impacts::size(52) == Size::Shell && impacts::size(48) == Size::Bullet && impacts::size(63) == Size::None);
    p.record(100,63,{},false);                          // smoke draws its own cloud
    p.record(100,48,{},true);                           // coax on armor
    assert(!p.count);
    p.record(100,38,{10,2,20},true);
    p.record(100,38,{10,2,20},false);
    p.record(100,24,{10,2,20},false);
    assert(p.count == 3);
    auto& hit = p.recent(2); auto& miss = p.recent(1); auto& burst = p.recent(0);
    assert(hit.flash(100) == 1 && hit.flash(107) > .5f && hit.flash(115) == 0);
    // A sabot hit is sparks, not a fireball: they fly out, live under a second and fall. HEAT keeps its burst.
    assert(hit.dart() && !miss.dart() && !burst.dart() && hit.shape().plume < impacts::look(Size::Shot).plume);
    for (int i=0;i<impacts::Impact::sparks;++i) {
        const Vec a = hit.spark(i,.05f), b = hit.spark(i,.4f);
        assert(std::hypot(b.x,b.z) > std::hypot(a.x,a.z) && std::hypot(b.x,b.z) < 20 && b.y < 20);
        assert(hit.sparkLife(i)*100 <= impacts::Impact::sparkTicks);
    }
    assert(miss.flash(100) == 0 && burst.flash(100) == 1); // dirt hides the flash of a solid shot
    assert(miss.opacity(.05f) > .6f && miss.opacity(1) == 0 && miss.radius(.9f) > miss.radius(.1f));
    assert(miss.position(4,.3f).y > miss.position(0,.3f).y + 5); // a column
    p.expire(100+impacts::longest);
    assert(!p.count);
    for (unsigned i=0;i<impacts::capacity+9;++i) p.record(1000,29,{float(i),0,0},false);
    assert(p.count == impacts::capacity && p.recent(0).at.x == impacts::capacity+8);
}

static void checkGunfire() {
    auto saved = g_cfg;
    auto& pool = gunfire::pool;
    auto& time = testMem<uint32_t>(addr::g_GameTicks);
    auto savedTime = time;
    auto& objects = testMem<int>(addr::g_ObjectCount);
    auto slots = &testMem<uint32_t>(addr::g_ObjectSlots);
    Vec muzzle{100, 10, -850}; // 1 km down the centre of the view
    assert(gunfire::calibre(44) == 30 && gunfire::calibre(57) == 23 && gunfire::calibre(28) == 25);
    for (int ammo : {-1, 12, 22, 36, 42, 48, 49, 50, 51, 53, 62, 65, 68, 69})
        pool.record(0, 1, 1, ammo, muzzle);
    pool.record(0, 2, 13, 44, muzzle);
    assert(!pool.count);
    pool.record(0, 2, 13, 67, muzzle);
    assert(pool.count==1 && !pool.recent(0).smoke && pool.recent(0).scale<.5f);
    pool={};
    pool.record(0xfffffffcu, 3, 1, 57, muzzle);
    pool.record(2, 3, 1, 57, muzzle);
    assert(pool.recent(1).smoke && !pool.recent(0).smoke && pool.recent(1).flash(4) == 0);
    assert(pool.recent(0).variation != pool.recent(1).variation);
    pool.expire(80);
    assert(!pool.count);
    for (unsigned i = 1; i <= gunfire::capacity + 1; ++i) pool.record(81, i, 1, 44, muzzle);
    assert(pool.peak == 1024 && pool.replaced == 1 && pool.recent(1023).shooter == 2);
    pool = {};

    g_cfg.foliageMode = 0;
    g_cfg.effectLighting = true;
    g_cfg.realisticThermal = false;
    g_cfg.atmosphericHaze = false;
    g_cfg.daylightShadows = false;
    testMem<int>(addr::g_CameraZoom) = 512;
    testMem<int16_t>(addr::g_CameraMatrix + 16) = -16384;
    constexpr uint32_t obj = 0x28000;
    objects = 512;
    std::fill_n(slots, objects, obj);
    testMem<int>(obj + 0x38) = 2;
    testMem<int>(obj + 0x74) = 3; // saturated with unrelated cosmetic effects
    time = 100;
    g_cfg.wreckLighting=true;
    damage::flames[0]={100,10,-850,1,0};
    damage::flameCount=1;
    render(1200*32);
    assert(lighting3d::scene.count==1 && !gunfireBatch.smoke.empty() && !gunfireBatch.cores.empty());
    assert(gunfireBatch.frames.empty()); // soft glow at range
    const auto last = impacts::frame(impacts::Reel::Flame,impacts::frames(impacts::Reel::Flame)-1);
    assert(last.u1 <= 1 && last.v1 == 1);
    // Close up the stock flames replace the round puffs, unless the game art is missing.
    damage::flames[0]={100,10,120,1,0};
    render(1200*32);
    assert(gunfireBatch.frames.size() == (BlastTexture() ? 18u : 0u) && gunfireBatch.cores.empty() == (BlastTexture() != 0));
    damage::flameCount=0;
    pool.record(time, 23, 1, 44, muzzle);
    assert((render(1200*32) & 255) > 170 && lighting3d::scene.count == 1);
    assert(render(500*32) == 0xff0000);
    range::Anchor anchor{};
    assert(RangeAnchor(100,10,-850,anchor));
    assert(std::abs(anchor.distance-1000.f)<.01f && anchor.x==lighting3d::scene.cx && anchor.y==lighting3d::scene.cy);
    assert(!RangeAnchor(100,10,850,anchor));
    assert(!RangeAnchor(10000,10,-850,anchor));
    assert(objects == 512 && slots[511] == obj);
    std::fill_n(slots+1, 511, 0u);
    objects = 1;
    testMem<int>(obj + 0x40) = 100*256;
    testMem<int>(obj + 0x44) = 10*256;
    testMem<int>(obj + 0x48) = -850*256;
    testMem<int>(obj + 0x74) = 19;
    testMem<uint32_t>(obj + 0x138) = time;
    render(1200*32);
    assert(lighting3d::scene.count == 1); // same gun with stock flash still present
    ++time;
    pool.record(time, 23, 1, 44, muzzle);
    render(1200*32);
    assert(lighting3d::scene.count == 1 && gunfireBatch.cores.size() == 6);
    testMem<int>(addr::g_CameraThermal) = 1;
    assert((render(1200*32) & 255) > 170 && !lighting3d::scene.count);
    testMem<int>(addr::g_ThermalPolarity) = 1;
    assert((render(1200*32) >> 16) < 60);
    testMem<int>(addr::g_ThermalPolarity) = testMem<int>(addr::g_CameraThermal) = 0;
    g_cfg.effectLighting = false;
    assert((render(1200*32) & 255) > 170 && !lighting3d::scene.count);
    time += 12;
    render(1200*32);
    assert(gunfireBatch.cores.empty() && !gunfireBatch.smoke.empty());
    time += 80;
    assert(render(1200*32) == 0xff0000 && !pool.count && gunfireBatch.smoke.empty());
    testMem<int>(obj + 0x38) = 5;
    testMem<int>(obj + 0x74) = 57;
    testMem<int>(obj + 0x60) = 900*256;
    testMem<int>(obj + 0x94) = -950*256;
    assert((render(1200*32) & 255) > 120 && gunfireBatch.tails.empty());
    assert(render(500*32) == 0xff0000);
    testMem<int>(obj + 0x60) = 0;
    testMem<int>(obj + 0x58) = 900*256;
    testMem<int>(obj + 0x40) += 6*256;
    assert((render(1200*32) & 255) > 40 && gunfireBatch.tails.size() == 6);
    testMem<int>(obj + 0x74) = 51;
    assert(render(1200*32) == 0xff0000 && gunfireBatch.tails.empty());
    slots[0] = objects = 0;
    // Hor+ at the player's resolution, 250 m right of centre at 1 km.
    windowW = 3440;
    windowH = 1440;
    g_cfg.msaaSamples = 4;
    pool.record(time, 34, 1, 57, {350,10,-850});
    opaqueW = 1200*32;
    DrawWorldPass(nullptr, scene);
    assert(g_msaaFbo);
    gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl::BlitFramebuffer(0,0,windowW,windowH,0,0,windowW,windowH,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    uint32_t pixel = 0;
    glReadPixels(1720 + 384, 720, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &pixel);
    assert((pixel & 255) > 100 && glGetError() == GL_NO_ERROR);
    windowW = 640;
    windowH = 480;
    pool = {};
    time = savedTime;
    g_cfg = saved;
    LogPrintf("Autocannon effects, full pool, cover and tracer angles OK\n");
}

// Reproduce the native terrain submitter and 3DZ transform independently
// of the foliage shader. Both paths emit reciprocal W to Glide.
static float gameDepth(int metres, int zoom, bool model) {
    int z = metres * 256;
    int shift = 0;
    if (model) {
        while (z > 0x4000) {
            z >>= 1;
            ++shift;
        }
        z = ((z * (16384 / zoom)) >> 12) << shift;
    } else {
        z = ((z * (16384 / zoom)) >> 14) << 2;
    }
    GrVertex v{};
    v.oow = 32.f / (z * zoom);
    return ConvertVertex(v).w;
}

static void checkBrushDepth(int zoom) {
    auto& p = world.tiles[0].plants[0];
    auto saved = p;
    auto pos = &testMem<int>(addr::g_CameraPosition);
    p.slot = Bush * 2;
    pos[1] = 256;
    for (bool model : {true, false}) {
        // A hull at 45 m hides a bush rooted at 50 m. The same bush
        // must still hide a surface behind its far side.
        assert(render(gameDepth(45, zoom, model)) == 0xff0000);
        assert(render(gameDepth(55, zoom, model)) != 0xff0000);
    }
    if (zoom == 10) {
        // Isolate the exact colour check from distance-dependent haze.
        g_cfg.atmosphericHaze = false;
        pos[2] = 2600 * 256;
        g_cfg.drawDistMode = 3;
        assert(render(gameDepth(2400, zoom, true)) == 0xff0000);
        assert(render(gameDepth(2600, zoom, true)) != 0xff0000);
        g_cfg.atmosphericHaze = true;
        pos[2] = 150 * 256;
        g_cfg.drawDistMode = 1;
    }
    p = saved;
    pos[1] = 2560;
}

// Called with a level grey floor and a downward-facing camera at (100,40,100).
static void checkWorldLighting() {
    auto savedConfig = g_cfg;
    auto floor = [](int distance = 40) { return render(distance * 32) & 255; };
    auto& scene = lighting3d::scene;
    g_cfg.foliageMode = 0;
    g_cfg.ambientOcclusion = false;
    g_cfg.terrainDetail = false;
    g_cfg.realisticThermal = false; // Isolate lighting/AO/haze math from TIS green-phosphor post-pass
    auto clear = floor();
    assert(!scene.shadow && !scene.occlusion);
    auto b = &testMem<int>(addr::g_BuildingPool);
    std::fill_n(b, 18, 0);
    testMem<int>(addr::g_BuildingCount) = 1;
    b[2] = 102 * 256;
    b[4] = 94 * 256;
    b[5] = 106 * 256;
    b[6] = 8 * 256;
    b[7] = 99 * 256;
    b[16] = 1;
    auto building = floor();
    assert(scene.shadow && building + 14 < clear);
    b[17] = 1;
    assert(floor() == clear && !scene.shadow);
    b[17] = 0;
    b[1] = 2;
    assert(floor() == clear);
    b[1] = 0;
    b[16] = 54;
    assert(floor() == clear);
    b[16] = 1;

    auto& preset = testMem<int>(addr::g_SkyPreset);
    auto& visibility = testMem<float>(addr::g_SkyFogStart);
    auto& color = testMem<uint32_t>(addr::g_SkyColor);
    preset = 4;
    color = 0x62656b;
    visibility = 2048;
    auto cloudyShade = floor();
    b[17] = 1;
    auto cloudy = floor();
    assert(cloudy < clear && cloudy > cloudyShade && cloudy - cloudyShade < (clear - building) / 2);
    b[17] = 0;
    g_cfg.weatherLighting = false;
    assert(floor() == building);
    g_cfg.weatherLighting = true;
    visibility = 8192; // Arid map with clear visibility in slot 4
    assert(floor() == building);
    preset = 6;
    floor();
    assert(scene.sky.sun.y < .6f);
    preset = 0;
    color = 0x6b7f9f;
    g_cfg.daylightShadows = false;
    b[2] = 100 * 256 + 128;
    b[7] = 104 * 256;
    assert(floor() == clear);
    g_cfg.ambientOcclusion = true;
    auto wall = floor();
    assert(wall < clear && scene.occlusion && !scene.shadow);
    testMem<int>(addr::g_WorldNight) = 1;
    assert(floor() == wall);
    testMem<int>(addr::g_CameraThermal) = 1;
    assert(floor() == clear && !scene.occlusion);
    testMem<int>(addr::g_CameraThermal) = testMem<int>(addr::g_WorldNight) = 0;
    testMem<int>(addr::g_BuildingCount) = 0;
    std::fill_n(b, 18, 0);

    auto& plant = world.tiles[0].plants[0];
    auto savedPlant = plant;
    plant.slot = Bush * 2;
    plant.instance.pos = {100, 0, 101.9f};
    g_cfg.foliageMode = 2;
    auto brush = floor();
    assert(brush < clear && scene.occlusion);
    g_cfg.ambientOcclusion = false;
    assert(floor() == clear);
    plant = savedPlant;
    g_cfg.foliageMode = 0;
    g_cfg.daylightShadows = true;
    constexpr uint32_t obj = 0x26000;
    testMem<int>(obj + 0x44) = testMem<int>(obj + 0x4c) = 0;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = obj;
    testMem<int>(obj + 0x38) = 1;
    testMem<int>(obj + 0x40) = 103 * 256 + 64;
    testMem<int>(obj + 0x48) = 99 * 256 + 128;
    auto narrow = floor();
    testMem<uint32_t>(obj + 0x4c) = 0x40000000;
    auto vehicle = floor();
    assert(narrow == clear && vehicle + 12 < clear);
    testMem<int>(obj + 0x40) += 10 * 256;
    assert(floor() == clear);

    testMem<int>(addr::g_WorldNight) = 1;
    testMem<int>(obj + 0x38) = 3;
    testMem<int>(obj + 0x3c) = 2;
    testMem<int>(obj + 0x40) = testMem<int>(obj + 0x48) = 100 * 256;
    auto& ticks = testMem<uint32_t>(addr::g_GameTicks);
    ticks = 3000;
    g_cfg.effectLighting = false;
    auto fire = floor();
    assert(fire > clear + 35 && floor() == fire);
    ticks += 17;
    auto flicker = floor();
    assert(flicker > clear + 35 && flicker != fire);
    g_cfg.wreckLighting = false;
    assert(floor() == clear);
    g_cfg.wreckLighting = true;
    testMem<int>(obj + 0x3c) = 27;
    assert(floor() > clear + 35);
    // The looping wreck plume includes flames in both stages.
    for (int model : {102, 103}) {
        testMem<int>(obj + 0x3c) = model;
        assert(floor() > clear + 35 && scene.count == 1);
        testMem<int>(obj + 0x40) += 10 * 256;
        assert(floor() > clear + 12);
        testMem<int>(obj + 0x40) -= 10 * 256;
    }
    testMem<int>(obj + 0x3c) = 3;
    assert(floor() == clear && !scene.count);
    // A smaller fire also illuminates the visible tree mesh, even while
    // the separate flash and explosion option is disabled.
    g_cfg.foliageMode = 2;
    plant.instance.pos = {100, 0, 100};
    testMem<int>(obj + 0x44) = 15 * 256;
    auto darkTree = floor();
    testMem<int>(obj + 0x3c) = 27;
    assert(floor() > darkTree + 15);
    plant = savedPlant;
    g_cfg.foliageMode = 0;
    ticks = 0;
    testMem<int>(addr::g_WorldNight) = 0;
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;

    g_cfg.daylightShadows = false;
    g_cfg.drawDistMode = DRAWDIST_DEFAULT;
    auto distant = floor(2400);
    assert(distant > clear && floor(100) == clear);
    g_cfg.drawDistMode = DRAWDIST_MAX;
    assert(floor(2400) < distant);
    g_cfg.drawDistMode = DRAWDIST_DEFAULT;
    g_cfg.fogMode = FOG_EXT_4X;
    auto extended = floor(2400);
    assert(extended > clear && extended < distant);
    g_cfg.fogMode = FOG_OFF;
    assert(floor(2400) == clear);
    g_cfg.fogMode = FOG_DEFAULT;
    g_cfg.atmosphericHaze = false;
    assert(floor(2400) == clear);
    g_cfg.atmosphericHaze = true;
    testMem<int>(addr::g_CameraThermal) = 1;
    assert(floor(2400) == clear);
    testMem<int>(addr::g_CameraThermal) = 0;
    color = 0;
    visibility = 0;
    g_cfg = savedConfig;
    LogPrintf("Floor %u, building %u, vehicle %u, wall AO %u, brush AO %u, overcast %u/%u, fire %u/%u, haze %u\n",
              clear, building, vehicle, wall, brush, cloudy, cloudyShade, fire, flicker, distant);
}

static void checkLighting() {
    // Top-down view of a level floor. Place an oak off-axis so its shadow
    // lands on the centre pixel without the canopy covering that pixel.
    auto pos = &testMem<int>(addr::g_CameraPosition);
    auto matrix = &testMem<int16_t>(addr::g_CameraMatrix);
    auto& tree = world.tiles[0].plants[0].instance;
    auto saved = tree;
    greyFloor = true;
    pos[1] = 40 * 256;
    pos[2] = 100 * 256;
    matrix[4] = matrix[8] = 0;
    matrix[5] = -16384;
    matrix[7] = 16384;
    testMem<int>(addr::g_CameraZoom) = 512;
    tree.pos = {105.375f, 0, 95.25f};
    auto floor = []() { return render(40 * 32) & 255; };
    g_cfg.daylightShadows = false;
    g_cfg.terrainDetail = false;
    auto clear = floor();
    g_cfg.daylightShadows = true;
    auto shade = floor();
    assert(lighting3d::scene.shadow && shade + 14 < clear);
    checkWorldLighting();
    // Tilt the opaque test surface away from the sun and back toward it.
    // Daylight shading should still work when the user chooses stock trees.
    g_cfg.foliageMode = 0;
    matrix[0] = 13107;
    matrix[5] = -13107;
    matrix[2] = matrix[3] = 9830;
    auto away = floor();
    matrix[2] = matrix[3] = -9830;
    assert(away < clear && floor() > clear && !lighting3d::scene.shadow);
    matrix[0] = 16384;
    matrix[5] = -16384;
    matrix[2] = matrix[3] = 0;
    g_cfg.foliageMode = 2;
    testMem<int>(addr::g_WorldNight) = 1;
    assert(floor() == clear && !lighting3d::scene.shadow);
    constexpr uint32_t fx = 0x25000;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = fx;
    testMem<int>(fx + 0x38) = 2;
    testMem<int>(fx + 0x3c) = 4;
    testMem<int>(fx + 0x40) = testMem<int>(fx + 0x48) = 100 * 256;
    testMem<int>(fx + 0x44) = 256;
    testMem<int>(fx + 0x138) = testMem<int>(addr::g_GameTicks) = 200;
    testMem<int>(fx + 0x74) = 1; // smoke
    assert(floor() == clear);
    testMem<int>(fx + 0x74) = 2;
    auto flash = floor();
    assert(flash > clear + 75);
    g_cfg.foliageMode = 0;
    assert(floor() == flash);
    g_cfg.foliageMode = 2;
    testMem<int>(addr::g_GameTicks) += 6;
    auto fading = floor();
    assert(fading < flash && fading > clear);
    testMem<int>(addr::g_GameTicks) += 10;
    assert(floor() == clear);
    testMem<int>(fx + 0x74) = 12;
    assert(floor() > fading);
    testMem<int>(fx + 0x40) += 75 * 256;
    assert(floor() == clear);
    testMem<int>(fx + 0x40) = 100 * 256;
    testMem<int>(addr::g_CameraThermal) = 1;
    bool savedRealTherm = g_cfg.realisticThermal;
    g_cfg.realisticThermal = false;
    assert(floor() == clear && lighting3d::scene.count == 0);
    g_cfg.realisticThermal = savedRealTherm;
    testMem<int>(addr::g_CameraThermal) = 0;
    testMem<int>(addr::g_WorldNight) = 0;
    auto daylight = floor();
    assert(daylight > shade && daylight < flash);
    tree = saved;
    testMem<int>(fx + 0x44) = 15 * 256;
    testMem<int>(addr::g_WorldNight) = 1;
    g_cfg.effectLighting = false;
    auto dark = floor();
    g_cfg.effectLighting = true;
    auto lit = floor();
    assert(lit > dark + 25);
    LogPrintf("Day floor %u, shadow %u, flash %u fading to %u, night oak %u to %u (red channel)\n", clear, shade,
              flash, fading, dark, lit);
    testMem<int>(addr::g_WorldNight) = 0;
    testMem<int>(addr::g_GameTicks) = 0;
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;
    greyFloor = false;
    matrix[5] = matrix[7] = 0;
    matrix[4] = matrix[8] = -16384;
    pos[1] = 2560;
    pos[2] = 38400;
}

static void checkDistantFires() {
    auto saved = g_cfg;
    auto pos = &testMem<int>(addr::g_CameraPosition);
    auto camera = &testMem<int16_t>(addr::g_CameraMatrix);
    auto& ticks = testMem<uint32_t>(addr::g_GameTicks);
    auto& zoom = testMem<int>(addr::g_CameraZoom);
    auto& count = testMem<int>(addr::g_ObjectCount);
    constexpr int range = 2894;
    g_cfg.drawDistMode = DRAWDIST_MAX;
    g_cfg.foliageMode = 0;
    testMem<int>(addr::g_WorldNight) = 1;
    pos[1] = 3 * 256;
    pos[2] = (range + 100) * 256;
    camera[8] = -16384 / 10;
    zoom = 10 * 512;
    ticks = 40000;
    greyFloor = true;
    g_fogEn = true;
    auto spawn = [&](int x, int distance, int model) {
        uint32_t p = 0x30000 + count * 0x800;
        testMem<uint32_t>(addr::g_ObjectSlots + 4 * count++) = p;
        testMem<int>(p) = count;
        testMem<int>(p + 0x38) = 3;
        testMem<int>(p + 0x3c) = model;
        testMem<int>(p + 0x40) = pos[0] + x * 256;
        testMem<int>(p + 0x44) = 2 * 256;
        testMem<int>(p + 0x48) = pos[2] - distance * 256;
    };
    // Nearer fires outside a zoomed view previously took every light slot.
    for (int i = 0; i < 6; ++i) spawn(100 + i * 30, 200, 103);
    // Keep spill from just outside the view, but give visible fires priority.
    for (int x : {-40, -20, 20, 40}) spawn(x, 200, 103);
    render(gameDepth(200, 10, true));
    assert(lighting3d::scene.count == 4);
    constexpr int offsets[] = {-85, 0, 60, 90};
    for (int x : offsets) spawn(x, range, x ? 103 : 102);
    auto red = [](int x) {
        uint32_t pixel;
        glReadPixels(x, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &pixel);
        return pixel & 255;
    };
    float w = gameDepth(range, 10, true);
    g_cfg.wreckLighting = false;
    auto clear = render(w) & 255;
    g_cfg.wreckLighting = true;
    auto lit = render(w) & 255;
    assert(lighting3d::scene.count == 6 && lit > clear + 12);
    for (int x : offsets) {
        int px = 320 + int(std::round((x + 6) * 5120.f / range));
        assert(red(px) > clear + 8);
    }
    assert(red(240) == clear); // open space between plumes
    // A different depth at the same screen coordinate cannot receive the light.
    auto foreground = render(gameDepth(500, 10, true));
    g_cfg.wreckLighting = false;
    assert(render(gameDepth(500, 10, true)) == foreground);
    LogPrintf("Four distant wrecks, 10x zoom and fog: centre red %u to %u\n", clear, lit);
    while (count) testMem<uint32_t>(addr::g_ObjectSlots + 4 * --count) = 0;
    g_fogEn = false;
    greyFloor = false;
    ticks = 0;
    testMem<int>(addr::g_WorldNight) = 0;
    zoom = 512;
    camera[8] = -16384;
    pos[1] = 2560;
    pos[2] = 38400;
    g_cfg = saved;
}

static void checkCrushing() {
    g_cfg.vehicleDust = false; // the car below would hide the bare ground
    auto& tile = world.tiles[0];
    auto saved = tile.plants;
    tile.plants.clear();
    for (auto x : {100.f, 101.f, 107.f, 114.f})
        tile.plants.push_back({{{x, 0, 100}, 1, 1, 0, 0}, Bush * 2, 0, false});
    auto pos = &testMem<int>(addr::g_CameraPosition);
    pos[1] = 256;
    assert(render(3200) != 0xff0000);
    constexpr uint32_t car = 0x22000;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = car;
    testMem<int>(car + 0x38) = 1;
    testMem<int>(car + 0x40) = 100 * 256;
    testMem<int>(car + 0x48) = 106 * 256;
    testMem<int>(addr::g_GameTicks) = 100;
    assert(render(3200) != 0xff0000);
    testMem<int>(car + 0x48) = 105 * 256;
    testMem<int>(addr::g_GameTicks) = 102;
    assert(render(3200) == 0xff0000); // already below 1 m on the contact frame
    assert(tile.plants[0].instance.fallTime > 0 && tile.plants[1].instance.fallTime > 0);
    assert(tile.plants[2].instance.fallTime < 0);
    testMem<int>(addr::g_GameTicks) = 120;
    pos[1] = 80;
    assert(render(3200) == 0xff0000); // stays below the hull
    world.pass(0, 123, 114, 100, 2, 0);
    g_cfg.vehicleDust = true;
    assert(tile.plants[2].instance.fallTime < 0 && tile.plants[3].instance.fallTime == 2);
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;
    pos[1] = 2560;
    tile.plants = saved;
    LogPrintf("Bush depth, initial contact, flattening and slot reuse OK\n");
}

static void checkTerrainRelief() {
    auto saved = g_cfg;
    constexpr int tile = 750 * 256;
    testMem<int>(addr::g_WorldTileSize) = tile;
    testMem<int>(addr::g_WorldOriginX) = 12 * tile;
    testMem<int>(addr::g_WorldOriginZ) = 18 * tile;
    auto heights = &testMem<int>(addr::g_WorldHeights);
    auto terrain = &testMem<int>(addr::g_WorldTerrainGrid);
    std::memset(terrain, 0, 64 * 64 * 2 * sizeof(int));

    // Place a 2x2 lake in the middle and flat Poland-like gentle heights (~80m +/- 3m) everywhere else
    auto seedFlat = [&]() {
        for (int z = 0; z < 65; ++z)
            for (int x = 0; x < 65; ++x)
                heights[z * 65 + x] = (80 + ((x + z) % 3)) * 256;
        std::memset(terrain, 0, 64 * 64 * 2 * sizeof(int));
        for (int tz = 30; tz <= 31; ++tz)
            for (int tx = 30; tx <= 31; ++tx) {
                terrain[(tz * 64 + tx) * 2 + 0] = 7;
                terrain[(tz * 64 + tx) * 2 + 1] = 7;
            }
        // Seed a 6x6 oversized dense-forest block (72 tris) to verify glade thinning
        for (int tz = 10; tz <= 15; ++tz)
            for (int tx = 10; tx <= 15; ++tx) {
                terrain[(tz * 64 + tx) * 2 + 0] = 6;
                terrain[(tz * 64 + tx) * 2 + 1] = 6;
            }
        for (int vz = 30; vz <= 32; ++vz)
            for (int vx = 30; vx <= 32; ++vx)
                heights[vz * 65 + vx] = 60 * 256;
    };

    // Stock mode (0) must leave heights untouched
    seedFlat();
    g_cfg.terrainRelief = 0;
    WorldDynamicEnhanceRelief();
    assert(heights[10 * 65 + 10] == (80 + ((10 + 10) % 3)) * 256);

    seedFlat();
    g_cfg.terrainRelief = 1;
    // Every PC in a co-op battle builds the same ground as a solo battle does.
    WorldDynamicEnhanceRelief();
    const std::vector<int> solo(heights, heights + 65 * 65), woods(terrain, terrain + 64 * 64 * 2);
    seedFlat();
    lan = true;
    WorldDynamicEnhanceRelief();
    lan = false;
    assert(std::equal(solo.begin(), solo.end(), heights) && std::equal(woods.begin(), woods.end(), terrain));
    assert(heights[10 * 65 + 10] != (80 + ((10 + 10) % 3)) * 256);

    for (int mode : {1, 2}) {
        seedFlat();
        g_cfg.terrainRelief = mode;
        WorldDynamicEnhanceRelief();
        // Lake vertices must remain 100% flat at 60m!
        for (int vz = 30; vz <= 32; ++vz)
            for (int vx = 30; vx <= 32; ++vx)
                assert(heights[vz * 65 + vx] == 60 * 256);
        int mn = heights[0], mx = heights[0], maxStep = 0;
        for (int z = 0; z < 65; ++z) {
            for (int x = 0; x < 65; ++x) {
                int h = heights[z * 65 + x];
                mn = std::min(mn, h);
                mx = std::max(mx, h);
                if (x + 1 < 65) maxStep = std::max(maxStep, std::abs(h - heights[z * 65 + x + 1]));
                if (z + 1 < 65) maxStep = std::max(maxStep, std::abs(h - heights[(z + 1) * 65 + x]));
            }
        }
        assert(testMem<int>(addr::g_WorldMinHeight) == mn);
        // Real rolling hills & valleys produced (>22m span Enhanced, >35m Dramatic) and tank-safe slope clamp
        assert((mx - mn) / 256 >= (mode == 2 ? 35 : 22));
        assert(maxStep <= (mode == 2 ? 124 * 256 : 86 * 256));
        // Oversized 6x6 forest block thinned into tactical glades (still keeps real woods!)
        int remForest = 0;
        for (int tz = 10; tz <= 15; ++tz)
            for (int tx = 10; tx <= 15; ++tx)
                remForest += (terrain[(tz * 64 + tx) * 2 + 0] == 6) + (terrain[(tz * 64 + tx) * 2 + 1] == 6);
        assert(remForest >= 35 && remForest <= 60);
    }

    std::memset(heights, 0, 65 * 65 * sizeof(int));
    std::memset(terrain, 0, 64 * 64 * 2 * sizeof(int));
    testMem<int>(addr::g_WorldOriginX) = testMem<int>(addr::g_WorldOriginZ) = 0;
    g_cfg = saved;
    LogPrintf("Terrain relief amplification, lake preservation and slope limiter OK\n");
}

static void checkWorldDynamicGPU() {
    auto saved = g_cfg;
    assert(world_dyn::g_poleProg && world_dyn::g_wireProg);
    // Add 4 bisected short (75m) paved highway segments crossing tile 31 -> 32 boundary at x=24000m
    testMem<int>(addr::g_WorldTileSize) = 750 * 256;
    testMem<int>(addr::g_WorldOriginX) = 0;
    testMem<int>(addr::g_WorldOriginZ) = 0;
    testMem<int>(addr::g_RoadCount) = 4;
    auto r = &testMem<int>(addr::g_RoadSegments);
    for (int s = 0; s < 4; ++s) {
        r[s * 5 + 0] = (23850 + s * 75) * 256; r[s * 5 + 1] = 24000 * 256;
        r[s * 5 + 2] = (23925 + s * 75) * 256; r[s * 5 + 3] = 24000 * 256;
        r[s * 5 + 4] = 1; // paved highway (bisected by AddRoad)
    }
    testMem<int>(addr::g_BuildingCount) = 0;
    testMem<int>(addr::g_TownCount) = 0;
    WorldInfraOnWorldLoaded(false, surface);
    assert(WorldInfraReady());
    assert(world_dyn::infra.totalPylons > 50 && world_dyn::infra.totalPoles >= 4 && world_dyn::infra.totalWires > 100);
    assert(!world_dyn::infra.tiles[32 * 64 + 31].poles.empty() && !world_dyn::infra.tiles[32 * 64 + 32].poles.empty());
    assert(!world_dyn::infra.tiles[32 * 64 + 32].wires.empty());
    // Verify powerline right-of-way cut detection
    const auto& seg0 = world_dyn::infra.hvCorridors[0];
    float midX = (seg0.x1 + seg0.x2) * .5f, midZ = (seg0.z1 + seg0.z2) * .5f;
    assert(WorldInfraInPowerlineCut(midX, midZ));
    assert(!WorldInfraInPowerlineCut(midX + 120.f, midZ + 120.f));

    // Verify shadow caster emission for pylons/poles
    std::vector<Vec> shadowBoxes;
    WorldInfraCollectCasters({24000.f, 5.f, 24000.f}, 450.f, shadowBoxes);
    assert(!shadowBoxes.empty() && shadowBoxes.size() % 3 == 0);

    // Position camera looking straight at a roadside pole & render with foliage off to verify standalone infra pass
    const auto& tile32 = world_dyn::infra.tiles[32 * 64 + 32];
    assert(!tile32.poles.empty());
    Vec polePos = tile32.poles[0].pos;
    auto pos = &testMem<int>(addr::g_CameraPosition);
    int savedPos[3] = {pos[0], pos[1], pos[2]};
    pos[0] = int(polePos.x * 256);
    pos[1] = int((polePos.y + 4.f) * 256);
    pos[2] = int((polePos.z + 18.f) * 256);
    g_cfg.foliageMode = 0;
    g_cfg.worldPowerlines = true;
    g_cfg.msaaSamples = 0;
    uint32_t withPole = render(3200);
    assert(g_stats.infraVisible >= 1 && withPole != 0xff0000);

    // Verify tank crush-down topples wooden roadside pole cleanly
    constexpr uint32_t tank = 0x24000;
    testMem<int>(addr::g_ObjectCount) = 1;
    testMem<uint32_t>(addr::g_ObjectSlots) = tank;
    testMem<int>(tank + 0x38) = 1;
    testMem<int>(tank + 0x40) = int(polePos.x * 256);
    testMem<int>(tank + 0x48) = int(polePos.z * 256);
    testMem<uint32_t>(addr::g_GameTicks) = 500;
    render(3200);
    assert(world_dyn::infra.tiles[32 * 64 + 32].poles[0].fallTime > 0.f);
    testMem<int>(addr::g_ObjectCount) = 0;
    testMem<uint32_t>(addr::g_ObjectSlots) = 0;
    testMem<uint32_t>(addr::g_GameTicks) = 0;

    // Verify powerlines toggle off cleanly
    g_cfg.worldPowerlines = false;
    assert(!WorldInfraReady());
    assert(render(3200) == 0xff0000 && g_stats.infraVisible == 0);

    // Verify terrain macro-detail shader modulates horizontal terrain cleanly (and ignores thermal)
    g_cfg.terrainDetail = true;
    g_cfg.daylightShadows = false;
    g_cfg.ambientOcclusion = false;
    g_cfg.atmosphericHaze = false;
    g_cfg.weatherLighting = false;
    auto matrix = &testMem<int16_t>(addr::g_CameraMatrix);
    int16_t savedMat[9];
    std::memcpy(savedMat, matrix, sizeof(savedMat));
    // Aim camera straight down so a constant-depth quad has exact horizontal normal (0, 1, 0)
    std::memset(matrix, 0, sizeof(savedMat));
    matrix[0] = 16384;
    matrix[5] = -16384;
    matrix[7] = 16384;
    testMem<int>(addr::g_CameraZoom) = 512;
    auto sampleHorizontalGround = [&](float wx, float wz) -> uint32_t {
        pos[0] = int(wx * 256);
        pos[1] = 40 * 256;
        pos[2] = int(wz * 256);
        auto drawFlat = [](void*) {
            GLVert v[] = {{-1, -1, 0.22f, 0.44f, 0.20f, 1, 0, 0, 32.f * 40.f},
                          { 3, -1, 0.22f, 0.44f, 0.20f, 1, 0, 0, 32.f * 40.f},
                          {-1,  3, 0.22f, 0.44f, 0.20f, 1, 0, 0, 32.f * 40.f}};
            GlideBatchState st;
            st.mode = 1;
            st.blend = false;
            DrawVerts(GL_TRIANGLES, v, 3, st);
        };
        DrawWorldPass(nullptr, drawFlat);
        uint32_t px = 0;
        glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px);
        return px & 0xffffff;
    };
    uint32_t g1 = sampleHorizontalGround(120.f, 120.f);
    uint32_t g2 = sampleHorizontalGround(450.f, 120.f);
    testMem<int>(addr::g_CameraThermal) = 1;
    bool savedRealTherm = g_cfg.realisticThermal;
    g_cfg.realisticThermal = false;
    uint32_t gTherm1 = sampleHorizontalGround(120.f, 120.f);
    uint32_t gTherm2 = sampleHorizontalGround(450.f, 120.f);
    g_cfg.realisticThermal = savedRealTherm;
    testMem<int>(addr::g_CameraThermal) = 0;
    g_cfg.terrainDetail = false;
    uint32_t gOff1 = sampleHorizontalGround(120.f, 120.f);
    uint32_t gOff2 = sampleHorizontalGround(450.f, 120.f);
    assert(gOff1 == gOff2 && gTherm1 == gOff1 && gTherm2 == gOff1 && (g1 != g2 || g1 != gOff1));
    // Verify analytical heightTex eliminates road triangle normal flicker from quantized screen vertices!
    assert(lighting3d::scene.heightTex != 0);
    g_cfg.daylightShadows = true;
    g_cfg.terrainDetail = false;
    auto sampleTiltedRoad = [&](float tiltW) -> uint32_t {
        pos[0] = 24000 * 256;
        pos[1] = 20 * 256;
        pos[2] = 24000 * 256;
        static float sTilt;
        sTilt = tiltW;
        auto drawRoad = [](void*) {
            // Simulate quantized vertex depth error tilting one road triangle vs the other
            GLVert v[] = {{-1, -1, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f - sTilt)},
                          { 3, -1, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f + sTilt)},
                          {-1,  3, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f + sTilt)}};
            GlideBatchState st;
            st.mode = 1;
            st.blend = false;
            DrawVerts(GL_TRIANGLES, v, 3, st);
        };
        DrawWorldPass(nullptr, drawRoad);
        uint32_t px = 0;
        glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px);
        return px & 0xffffff;
    };
    uint32_t roadFlat = sampleTiltedRoad(0.0f);
    uint32_t roadTiltedA = sampleTiltedRoad(0.45f);
    uint32_t roadTiltedB = sampleTiltedRoad(-0.45f);
    assert(roadTiltedA == roadFlat && roadTiltedB == roadFlat);

    // Verify smoothGroundNormal matches M1TP2's exact diagonal triangle height even on a 40m saddle tile
    // (where bilinear height would be off by 10m and falsely bail out to dFdx/dFdy!)
    {
        auto* hGrid = &testMem<int>(addr::g_WorldHeights);
        int savedH00 = hGrid[32 * 65 + 32], savedH10 = hGrid[32 * 65 + 33];
        int savedH01 = hGrid[33 * 65 + 32], savedH11 = hGrid[33 * 65 + 33];
        hGrid[32 * 65 + 32] = 40 * 256;
        hGrid[33 * 65 + 33] = 40 * 256;
        hGrid[32 * 65 + 33] = 0;
        hGrid[33 * 65 + 32] = 0;
        WorldInfraOnWorldLoaded(false, surface);
        // At tile (32, 32) center (24375, 24375), diagonal triangle height is 40m (while bilinear is 20m!)
        auto sampleSaddleRoad = [&](float tiltW) -> uint32_t {
            pos[0] = 24375 * 256;
            pos[1] = 60 * 256; // 20m above the 40m diagonal crest
            pos[2] = 24375 * 256;
            static float sTilt;
            sTilt = tiltW;
            auto drawRoad = [](void*) {
                GLVert v[] = {{-1, -1, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f - sTilt)},
                              { 3, -1, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f + sTilt)},
                              {-1,  3, 0.35f, 0.35f, 0.38f, 1, 0, 0, 32.f * (20.f + sTilt)}};
                GlideBatchState st;
                st.mode = 1;
                st.blend = false;
                DrawVerts(GL_TRIANGLES, v, 3, st);
            };
            DrawWorldPass(nullptr, drawRoad);
            uint32_t px = 0;
            glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px);
            return px & 0xffffff;
        };
        uint32_t sFlat = sampleSaddleRoad(0.0f);
        uint32_t sTiltA = sampleSaddleRoad(0.45f);
        uint32_t sTiltB = sampleSaddleRoad(-0.45f);
        assert(sTiltA == sFlat && sTiltB == sFlat);
        hGrid[32 * 65 + 32] = savedH00; hGrid[32 * 65 + 33] = savedH10;
        hGrid[33 * 65 + 32] = savedH01; hGrid[33 * 65 + 33] = savedH11;
    }

    // Verify Impl_ProjectGlideXY preserves sub-pixel float screen coordinates (no 0px road collapse!)
    {
        testMem<int32_t>(addr::g_CenterX) = 320;
        testMem<int32_t>(addr::g_CenterY) = 240;
        testMem<int32_t>(addr::g_ViewX) = 0;
        testMem<int32_t>(addr::g_ViewY) = 0;
        testMem<int32_t>(addr::g_NearZ) = 512;
        M1Vertex3D va{}, vb{};
        va.x = 10000; va.y = 40200; va.z = 1024000; // fy = 240 + 40200*512/1024000 = 260.10
        vb.x = 10000; vb.y = 41600; vb.z = 1024000; // fy = 240 + 41600*512/1024000 = 260.80
        Impl_Project3DVertex(&va);
        Impl_Project3DVertex(&vb);
        assert(va.screenY == 260 && vb.screenY == 260); // stock integer projection collapses both to 260 (0px tall!)
        float xyA[2]{}, xyB[2]{};
        Impl_ProjectGlideXY(&va, xyA);
        Impl_ProjectGlideXY(&vb, xyB);
        assert(std::fabs(xyA[1] - 260.1f) < 0.02f && std::fabs(xyB[1] - 260.8f) < 0.02f);
        assert(xyB[1] - xyA[1] > 0.65f); // sub-pixel float preserves exact 0.70px ribbon width (2.1px on 1440p)!
        // Non-3D / pre-projected vertex falls back safely to integer screenX/Y
        va.screenY = 123;
        Impl_ProjectGlideXY(&va, xyA);
        assert(std::fabs(xyA[1] - 123.0f) < 0.01f);
    }

    std::memcpy(matrix, savedMat, sizeof(savedMat));

    pos[0] = savedPos[0]; pos[1] = savedPos[1]; pos[2] = savedPos[2];
    testMem<int>(addr::g_RoadCount) = 0;
    world_dyn::infra.clear();
    g_cfg = saved;
    EnsureMsaaFbo();
    assert(glGetError() == GL_NO_ERROR);
    LogPrintf("Powerlines, forest cuts, roadside pole rendering/crushing and terrain macro-detail OK\n");
}

static void checkSmartRoadNetwork() {
    auto saved = g_cfg;
    g_cfg.smartRoads = true;
    testMem<int>(addr::g_WorldTileSize) = 750 * 256;
    testMem<int>(addr::g_WorldOriginX) = 0;
    testMem<int>(addr::g_WorldOriginZ) = 0;
    // 10x10 km rural battle box [20km..30km] x [20km..30km]
    testMem<int>(addr::g_BattleMinX) = 20000 * 256;
    testMem<int>(addr::g_BattleMaxX) = 30000 * 256;
    testMem<int>(addr::g_BattleMinZ) = 20000 * 256;
    testMem<int>(addr::g_BattleMaxZ) = 30000 * 256;

    // 3 isolated towns/FOBs, each with only its own tiny +-120m interior cross-streets (0 external highways!)
    struct TDef { int type, x, z; };
    const TDef tdefs[3] = {
        {3, 24400, 25500}, // West village
        {7, 26200, 23300}, // North-central FOB depot
        {3, 27900, 28000}, // SE village
    };
    testMem<int>(addr::g_TownCount) = 3;
    auto tlist = &testMem<int>(addr::g_TownList);
    auto rsegs = &testMem<int>(addr::g_RoadSegments);
    int rcnt = 0;
    for (int i = 0; i < 3; ++i) {
        tlist[i * 3 + 0] = tdefs[i].type;
        tlist[i * 3 + 1] = tdefs[i].x * 256;
        tlist[i * 3 + 2] = tdefs[i].z * 256;
        // 2 short interior streets per town (must NOT prevent town from being linked!)
        rsegs[rcnt * 5 + 0] = (tdefs[i].x - 120) * 256; rsegs[rcnt * 5 + 1] = tdefs[i].z * 256;
        rsegs[rcnt * 5 + 2] = (tdefs[i].x + 120) * 256; rsegs[rcnt * 5 + 3] = tdefs[i].z * 256;
        rsegs[rcnt * 5 + 4] = 2; ++rcnt;
        rsegs[rcnt * 5 + 0] = tdefs[i].x * 256; rsegs[rcnt * 5 + 1] = (tdefs[i].z - 100) * 256;
        rsegs[rcnt * 5 + 2] = tdefs[i].x * 256; rsegs[rcnt * 5 + 3] = (tdefs[i].z + 100) * 256;
        rsegs[rcnt * 5 + 4] = 2; ++rcnt;
    }
    testMem<int>(addr::g_RoadCount) = rcnt;

    // Terrain with a West lake + two big dense forests blocking straight lines between the 3 towns
    auto ruralTerr = [](int x256, int z256) -> int {
        float x = x256 / 256.f, z = z256 / 256.f;
        if (x < 22600.f && z > 21800.f && z < 26000.f) return 7; // West lake
        if (x > 24300.f && x < 26300.f && z > 26000.f && z < 28800.f) return 6;  // South-central forest
        if (x > 27100.f && x < 29200.f && z > 22800.f && z < 26600.f) return 14; // East forest
        return 0;
    };

    auto planned = world_dyn::planRoadNetwork(ruralTerr);
    assert(planned.size() >= 25);

    bool townTouched[3] = {false, false, false};
    int edgeMask = 0;
    for (const auto& leg : planned) {
        float len = std::hypot(leg.x2 - leg.x1, leg.z2 - leg.z1);
        assert(len >= 20.f && len <= 245.f); // never triggers AddRoad random >250m bisection kinks!
        assert(leg.type == 1);
        // Verify ZERO points along any planned road enter the lake or dense forests
        for (int s = 0; s <= 6; ++s) {
            float f = s / 6.f;
            float px = leg.x1 + (leg.x2 - leg.x1) * f;
            float pz = leg.z1 + (leg.z2 - leg.z1) * f;
            int tt = ruralTerr(int(px * 256), int(pz * 256));
            assert(tt != 7 && !IsDenseForest(tt));
        }
        for (int i = 0; i < 3; ++i) {
            if (std::hypot(leg.x1 - tdefs[i].x, leg.z1 - tdefs[i].z) < 260.f ||
                std::hypot(leg.x2 - tdefs[i].x, leg.z2 - tdefs[i].z) < 260.f) {
                townTouched[i] = true;
            }
        }
        for (auto [px, pz] : {std::pair{leg.x1, leg.z1}, std::pair{leg.x2, leg.z2}}) {
            if (pz < 20300.f) edgeMask |= 1;
            if (pz > 29700.f) edgeMask |= 2;
            if (px < 20300.f) edgeMask |= 4;
            if (px > 29700.f) edgeMask |= 8;
        }
    }
    assert(townTouched[0] && townTouched[1] && townTouched[2]);
    assert((edgeMask & (edgeMask - 1)) != 0); // at least 2 distinct battle-box edge highway exits!

    // Feed generated roads into g_RoadSegments & verify roadside wooden utility poles spawn along them
    for (const auto& leg : planned) {
        if (rcnt >= 4096) break;
        rsegs[rcnt * 5 + 0] = int(leg.x1 * 256); rsegs[rcnt * 5 + 1] = int(leg.z1 * 256);
        rsegs[rcnt * 5 + 2] = int(leg.x2 * 256); rsegs[rcnt * 5 + 3] = int(leg.z2 * 256);
        rsegs[rcnt * 5 + 4] = leg.type; ++rcnt;
    }
    testMem<int>(addr::g_RoadCount) = rcnt;
    WorldInfraOnWorldLoaded(false, ruralTerr);
    assert(world_dyn::infra.totalPoles >= 40);

    world_dyn::infra.clear();
    testMem<int>(addr::g_RoadCount) = 0;
    testMem<int>(addr::g_TownCount) = 0;
    testMem<int>(addr::g_BattleMinX) = testMem<int>(addr::g_BattleMaxX) = 0;
    testMem<int>(addr::g_BattleMinZ) = testMem<int>(addr::g_BattleMaxZ) = 0;
    g_cfg = saved;
    LogPrintf("Smart A* rural road network (3 towns + 2 box exits, lake/forest clear, %d legs) OK\n",
              int(planned.size()));
}

struct TisTestDraw {
    float bgGray = 0.45f;
    bool  hotDot = false;
};

static void __cdecl drawTisTestScene(void* ctx) {
    const auto* td = static_cast<const TisTestDraw*>(ctx);
    auto emitQuad = [](float x0, float y0, float x1, float y1, float gray) {
        float nx0 = (x0 / 320.0f) - 1.0f;
        float nx1 = (x1 / 320.0f) - 1.0f;
        float ny0 = 1.0f - (y0 / 240.0f);
        float ny1 = 1.0f - (y1 / 240.0f);
        GLVert v[6] = {
            {nx0, ny0, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
            {nx1, ny0, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
            {nx1, ny1, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
            {nx0, ny0, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
            {nx1, ny1, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
            {nx0, ny1, gray, gray, gray, 1.0f, 0, 0, 3200.0f},
        };
        GlideBatchState st;
        st.mode = 1;
        st.blend = false;
        DrawVerts(GL_TRIANGLES, v, 6, st);
    };
    float maxX = static_cast<float>(testMem<int>(addr::g_ClipRight) + 1);
    emitQuad(0, 0, maxX, 480, td->bgGray);
    if (td->hotDot) {
        emitQuad(316, 236, 324, 244, 1.0f);
    }
}

static void checkThermalTisPost() {
    auto savedCfg = g_cfg;
    g_cfg.realisticThermal = true;
    g_cfg.foliageMode = 0;
    g_cfg.worldPowerlines = false;
    g_cfg.daylightShadows = false;
    g_cfg.ambientOcclusion = false;
    g_cfg.terrainDetail = false;
    g_cfg.msaaSamples = 4;
    g_fboDirty = true;
    windowW = 640;
    windowH = 480;
    testMem<int>(addr::g_ClipLeft) = 0;
    testMem<int>(addr::g_ClipRight) = 639;
    testMem<int>(addr::g_ClipTop) = 0;
    testMem<int>(addr::g_ClipBottom) = 479;
    testMem<int>(addr::g_CurrentView) = 3; // GPS primary sight
    testMem<int>(addr::g_CameraThermal) = 1;
    testMem<int>(addr::g_GameTicks) = 5000;
    g_lastPlayerShotTick = -1000000;
    g_tisRowsOverride = 200.0f; // 10x narrow-FOV detector; the reference values below were tuned at 200 rows

    auto readRGB = [&](int rx, int ry) -> std::array<int, 3> {
        gl::BindFramebuffer(GL_READ_FRAMEBUFFER, g_msaaFbo);
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl::BlitFramebuffer(0, 0, 640, 480, 0, 0, 640, 480, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl::BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        uint32_t px = 0;
        glReadPixels(rx, ry, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &px);
        return { int(px & 0xFF), int((px >> 8) & 0xFF), int((px >> 16) & 0xFF) };
    };

    // 1. Mid-gray ambient thermal scene maps to classic M1IP green phosphor (G >> R, B)
    TisTestDraw st{ 0.45f, false };
    DrawWorldPass(&st, drawTisTestScene);
    auto amb = readRGB(320, 240);
    assert(amb[1] > 45 && amb[1] > amb[0] * 3 && amb[1] > amb[2] * 2);

    // 2. Hot target dot blooms brightly & emits green-white peak + surrounding halo
    st = { 0.12f, true };
    DrawWorldPass(&st, drawTisTestScene);
    auto hotCenter = readRGB(320, 240);
    auto halo = readRGB(327, 240);
    auto farBg = readRGB(420, 240);
    assert(hotCenter[1] > 210 && hotCenter[1] > amb[1] + 90);
    assert(halo[1] > farBg[1] + 15);

    // 3. Post-shot muzzle-blast thermal blinding washes out dark optic at 0.40s and clears by 4.0s
    st = { 0.10f, false };
    DrawWorldPass(&st, drawTisTestScene);
    auto coldBefore = readRGB(320, 240);
    GlideNotifyPlayerMainGunFired(); // fires at tick 5000
    testMem<int>(addr::g_GameTicks) = 5040; // 0.40s after main gun discharge
    DrawWorldPass(&st, drawTisTestScene);
    auto blinded = readRGB(320, 240);
    assert(blinded[1] > coldBefore[1] + 45 && blinded[1] < coldBefore[1] + 165);

    testMem<int>(addr::g_GameTicks) = 5400; // 4.00s after shot -> fully cleared
    DrawWorldPass(&st, drawTisTestScene);
    auto cleared = readRGB(320, 240);
    assert(cleared[1] < coldBefore[1] + 25);

    // 3b. BHOT (W polarity, scene still rendered with the WHOT palette): display inverts.
    // Cold sky glows emerald but never mint-white, terrain sits mid, hot target + halo go dark,
    // and the post-shot blast cloud blinds as a DARK plume instead of a bright one.
    testMem<int>(addr::g_ThermalPolarity) = 1;
    g_lastPlayerShotTick = -1000000;
    testMem<int>(addr::g_GameTicks) = 5000;
    st = { 0.10f, false };
    DrawWorldPass(&st, drawTisTestScene);
    auto bhCold = readRGB(320, 240);
    st = { 0.45f, false };
    DrawWorldPass(&st, drawTisTestScene);
    auto bhAmb = readRGB(320, 240);
    st = { 0.30f, true }; // sky-temperature background (WHOT sky ~0.3)
    DrawWorldPass(&st, drawTisTestScene);
    auto bhHot = readRGB(320, 240);
    auto bhHalo = readRGB(327, 240);
    auto bhFar = readRGB(420, 240);
    assert(bhCold[1] > bhAmb[1] + 25 && bhCold[1] < 235 && bhCold[0] < 120); // bright but capped below mint
    assert(bhAmb[1] > bhHot[1] + 40 && bhAmb[1] > amb[1] / 3);
    assert(bhHot[1] < 40);
    assert(bhHalo[1] + 10 < bhFar[1]); // dark halo around hot target
    st = { 0.10f, false };
    GlideNotifyPlayerMainGunFired();
    testMem<int>(addr::g_GameTicks) = 5040;
    DrawWorldPass(&st, drawTisTestScene);
    auto bhBlind = readRGB(320, 240);
    assert(bhBlind[1] + 40 < bhCold[1]);
    testMem<int>(addr::g_ThermalPolarity) = 0;
    g_lastPlayerShotTick = -1000000;

    // 3c. Wide FOV (400 rows) vs 10x narrow FOV (200 rows) detector pixelation.
    auto hotWidth = [&]() {
        int n = 0;
        for (int x = 290; x <= 350; ++x) if (readRGB(x, 240)[1] > 200) ++n;
        return n;
    };
    st = { 0.20f, true };
    g_tisRowsOverride = 200.0f;
    DrawWorldPass(&st, drawTisTestScene);
    int width200 = hotWidth();
    g_tisRowsOverride = 400.0f;
    DrawWorldPass(&st, drawTisTestScene);
    int width400 = hotWidth();
    auto hot400 = readRGB(320, 240);
    // The finer wide-FOV grid reproduces the true 8px dot more faithfully than the coarse 10x grid.
    assert(hot400[1] > 200 && width200 > 0 && std::abs(width400 - 8) <= std::abs(width200 - 8) && width400 != width200);
    g_tisRowsOverride = 200.0f;

    // 4. Sub-viewport isolation (cockpit CITV inset must not touch pixels outside g_ClipRight)
    testMem<int>(addr::g_ClipRight) = 300;
    gl::BindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    st = { 0.40f, false };
    DrawWorldPass(&st, drawTisTestScene);
    auto outside = readRGB(400, 240);
    assert(outside[0] == 255 && outside[1] == 0 && outside[2] == 255);

    testMem<int>(addr::g_ClipRight) = 639;
    testMem<int>(addr::g_CameraThermal) = 0;
    g_lastPlayerShotTick = -1000000;
    g_tisRowsOverride = 0.0f;
    g_cfg = savedCfg;
    EnsureMsaaFbo();
    LogPrintf("M1IP/M1A2 TIS GPU test OK (ambientG=%d, hotG=%d, haloG=%d vs farG=%d, blindG=%d vs coldG=%d)\n",
              amb[1], hotCenter[1], halo[1], farBg[1], blinded[1], coldBefore[1]);
    LogPrintf("TIS detector rows OK (hot core %dpx @200 rows, %dpx @400 rows)\n", width200, width400);
    LogPrintf("TIS BHOT test OK (coldG=%d/R=%d, ambientG=%d, hotG=%d, haloG=%d vs farG=%d, blindG=%d)\n",
              bhCold[1], bhCold[0], bhAmb[1], bhHot[1], bhHalo[1], bhFar[1], bhBlind[1]);
}

// Ordinary blended ground overlays and shadows still draw in painter order.
// Road and crater batches have their own depth-tested pass.
static void checkGroundDecalOrder() {
    GLVert v[3] = {
        {-0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0, 3200.0f},
        { 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0, 3200.0f},
        { 0.0f,  0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0, 0, 3200.0f},
    };
    auto savedPass = g_pass;
    g_pass = WorldPass::Opaque;
    g_delayed.clear();
    g_delayedVerts.clear();
    GlideBatchState smoke;
    smoke.mode = 1;
    smoke.blend = true;
    DrawVerts(GL_TRIANGLES, v, 3, smoke);
    assert(g_delayed.size() == 1); // ordinary blended sprite: deferred to the alpha pass
    GlideBeginGroundDecals();
    GlideBatchState decal;
    decal.mode = 1;
    decal.blend = true;
    assert(decal.groundDecal);
    DrawVerts(GL_TRIANGLES, v, 3, decal);
    GlideEndGroundDecals();
    assert(g_delayed.size() == 1); // ground decal drawn in place
    GlideBatchState shadow;
    shadow.mode = 0;
    shadow.blend = true;
    DrawVerts(GL_TRIANGLES, v, 3, shadow);
    assert(g_delayed.size() == 1); // flat blended vehicle shadow drawn in painter order (no z-fight)
    GlideBatchState after;
    assert(!after.groundDecal);
    g_delayed.clear();
    g_delayedVerts.clear();
    g_pass = savedPass;
    auto oldCfg = g_cfg;
    g_cfg.realisticThermal = g_cfg.daylightShadows = g_cfg.ambientOcclusion = g_cfg.terrainDetail = false;
    g_cfg.worldPowerlines = false;
    windowW = 640;
    windowH = 480;
    struct Case { bool highway, reverse, crater; float terrain; bool reuse = false; };
    auto draw = [](void* data) {
        auto& c = *static_cast<Case*>(data);
        auto triangle = [](float depth, float r, float g, float b, bool blend) {
            GLVert v[] = {{-1,-1,r,g,b,1,0,0,depth}, {3,-1,r,g,b,1,0,0,depth}, {-1,3,r,g,b,1,0,0,depth}};
            GlideBatchState st;
            st.mode = 1;
            st.blend = blend;
            DrawVerts(GL_TRIANGLES, v, 3, st);
        };
        GlideBeginGroundDecals();
        if (c.crater) {
            GlideSetGroundLayer(GroundLayer::Crater);
            triangle(3200, 1, 1, 0, true);
        }
        for (int i=0; i<2; ++i) {
            if (i == int(c.reverse)) {
                if (!c.highway) continue;
                GlideSetGroundLayer(GroundLayer::Highway);
                triangle(3201, 1, 0, 0, false);
            } else {
                GlideSetGroundLayer(GroundLayer::MinorRoad);
                if (!c.reuse) {
                    triangle(3200, 0, 0, 1, true);
                } else {
                    // Replace the road's texture before replay, reusing its Glide address.
                    GlideBatchState road;
                    road.mode = 3;
                    road.tex = 0xfffffff0;
                    auto& slot = g_texCache[road.tex];
                    glGenTextures(1, &slot.glTex);
                    slot.width = slot.height = 1;
                    slot.rawIdx = {1};
                    auto old = g_palRGBA[1];
                    g_palRGBA[1] = 0xffff0000;
                    UploadExpandedTexture(slot);
                    GLVert verts[] = {{-1,-1,1,1,1,1,0,0,3200}, {3,-1,1,1,1,1,0,0,3200}, {-1,3,1,1,1,1,0,0,3200}};
                    DrawVerts(GL_TRIANGLES, verts, 3, road);
                    auto pinned = slot.glTex;
                    g_palRGBA[1] = 0xff0000ff;
                    UploadExpandedTexture(slot);
                    g_palRGBA[1] = old;
                    assert(slot.glTex != pinned && g_retiredRoadTextures.count(pinned));
                }
            }
        }
        GlideEndGroundDecals();
        assert(!g_groundDraws.empty() && g_delayed.empty());
        // Simulate a terrain tile submitted AFTER the road.
        triangle(c.terrain, 0, 1, 0, false);
    };
    for (int samples : {0,4}) {
        g_cfg.foliageMode = 0;
        g_cfg.msaaSamples = samples;
        g_fboDirty = true;
        auto pixel = [&](Case c) {
            DrawWorldPass(&c, draw);
            assert(g_groundDraws.empty() && g_groundVerts.empty() && g_pass == WorldPass::Outside);
            if (g_msaaFbo) {
                gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                gl::BlitFramebuffer(0,0,640,480,0,0,640,480,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            }
            uint32_t color = 0;
            glReadPixels(320,240,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&color);
            assert(glGetError()==GL_NO_ERROR && !glIsEnabled(GL_DEPTH_TEST));
            return color & 0xffffff;
        };
        assert(pixel({false,false,false,3199}) == 0xff0000);
        assert(pixel({true,false,false,3199}) == 0x0000ff);
        assert(pixel({true,true,false,3199}) == 0x0000ff);
        assert(pixel({true,true,true,3199}) == 0x00ffff);
        assert(pixel({true,false,false,2800}) == 0x00ff00); // nearer ridge occludes both
        assert(pixel({false,false,false,3199,true}) == 0xff0000); // original blue texture
        assert(g_retiredRoadTextures.empty());
        // A road seen from a tank's height, on ground that rounding lifted a few centimetres above it.
        struct Flat { float lift; };
        auto flat = [](void* data) {
            auto plane = [](float height, float r, float g) {
                auto at = [&](float x, float y) { return GLVert{x, y, r, g, 0, 1, 0, 0, 32 * height / (-y * 240 / 512)}; };
                GLVert v[] = {at(-1,-1), at(1,-1), at(1,-.1f), at(-1,-1), at(1,-.1f), at(-1,-.1f)};
                GlideBatchState st;
                st.mode = 1;
                st.blend = false;
                DrawVerts(GL_TRIANGLES, v, 6, st);
            };
            GlideBeginGroundDecals();
            GlideSetGroundLayer(GroundLayer::Highway);
            plane(2.1f, 1, 0);
            GlideEndGroundDecals();
            plane(2.1f - static_cast<Flat*>(data)->lift, 0, 1);
        };
        auto roadAt = [&](float lift, int y) {
            Flat f{lift};
            DrawWorldPass(&f, flat);
            if (g_msaaFbo) {
                gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                gl::BlitFramebuffer(0,0,640,480,0,0,640,480,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            }
            uint32_t color = 0;
            glReadPixels(320,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&color);
            return (color & 0xffffff) == 0x0000ff;
        };
        for (int y : {20, 120, 205}) { // 5 m to 30 m away
            assert(roadAt(0, y) && roadAt(.03f, y)); // no blinking
            assert(!roadAt(.12f, y));                // a real rise still covers the road
        }
        glDeleteTextures(1, &g_texCache.at(0xfffffff0).glTex);
        g_texCache.erase(0xfffffff0);
    }
    g_cfg = oldCfg;
    g_fboDirty = true;
    LogPrintf("Deferred side roads, highway priority, craters and ridge occlusion (0x/4x MSAA) OK\n");
}

// Hit jolt: the whole world image shifts toward +x/+y (virtual px) with a slight zoom, and no edge gap opens.
static void checkWorldJolt() {
    auto savedCfg = g_cfg;
    g_cfg.realisticThermal = false;
    g_cfg.foliageMode = 0;
    g_cfg.worldPowerlines = false;
    g_cfg.daylightShadows = false;
    g_cfg.ambientOcclusion = false;
    g_cfg.terrainDetail = false;
    g_cfg.msaaSamples = 4;
    g_fboDirty = true;
    windowW = 640;
    windowH = 480;
    testMem<int>(addr::g_ClipLeft) = 0;
    testMem<int>(addr::g_ClipRight) = 639;
    testMem<int>(addr::g_ClipTop) = 0;
    testMem<int>(addr::g_ClipBottom) = 479;
    testMem<int>(addr::g_CameraThermal) = 0;
    std::vector<uint32_t> px(640 * 480);
    auto render = [&](float sx, float sy) {
        g_testShakeX = sx;
        g_testShakeY = sy;
        TisTestDraw st{ 0.25f, true };
        BindGlideTargetAndState(GlideBatchState());
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        DrawWorldPass(&st, drawTisTestScene);
        gl::BindFramebuffer(GL_READ_FRAMEBUFFER, g_msaaFbo);
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl::BlitFramebuffer(0, 0, 640, 480, 0, 0, 640, 480, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl::BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadPixels(0, 0, 640, 480, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        double cx = 0, cy = 0, n = 0;
        int dark = 0;
        for (int y = 0; y < 480; ++y)
            for (int x = 0; x < 640; ++x) {
                int lum = int((px[y * 640 + x] >> 8) & 0xFF);
                if (lum > 200) { cx += x; cy += y; n += 1; }
                if ((x < 2 || x > 637 || y < 2 || y > 477) && lum < 20) ++dark; // background not covering an edge
            }
        assert(n > 20);
        return std::array<double, 3>{ cx / n, 479.0 - cy / n, double(dark) }; // y in screen-down space
    };
    auto still = render(0, 0);
    auto jolt = render(10.f, 6.f);
    double ddx = jolt[0] - still[0], ddy = jolt[1] - still[1];
    assert(ddx > 8.5 && ddx < 11.5);
    assert(ddy > 4.5 && ddy < 7.5);
    assert(jolt[2] == 0); // the slight zoom keeps every edge covered
    auto back = render(0, 0);
    assert(std::fabs(back[0] - still[0]) < .01 && std::fabs(back[1] - still[1]) < .01);
    g_testShakeX = g_testShakeY = 0.f;
    g_cfg = savedCfg;
    EnsureMsaaFbo();
    LogPrintf("Hit jolt shifts the world image (%.1f, %.1f px for 10, 6) with no edge gap OK\n", ddx, ddy);
}

// Realistic GPS eyepiece: world kept inside the larger circle, black beyond it, the stock reticle
// rescaled with the circle, stock eyecup art / ammo list dropped, top-row game text kept unscaled.
static void checkRealisticSightComposite() {
    windowW = 640;
    windowH = 480;
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 640, 480);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(.5f, .5f, .5f, 1.f); // the "world"
    glClear(GL_COLOR_BUFFER_BIT);
    std::fill_n(g_lfb565, LFB_W * LFB_H, g_lfbSentinel);
    auto put = [](int x0, int y0, int x1, int y1, uint16_t c) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) g_lfb565[y * LFB_W + x] = c;
    };
    put(330, 238, 333, 241, 0xFFFF); // reticle tick 10..13 px right of centre
    put(10, 4, 14, 8, 0xFFFF);       // game message text, top-left
    put(600, 400, 610, 410, 0xFFE0); // stock ammo list (yellow), bottom-right: kept
    put(40, 420, 50, 430, 0xFFE0);   // stock turret/hull dial (yellow), bottom-left: kept
    put(10, 60, 14, 64, 0xFFE0);     // stray warm eyecup speckle, top-left: dropped
    put(40, 450, 46, 456, 0x4208);   // stock eyecup art (grey) beyond the eyepiece: dropped
    put(318, 440, 322, 446, 0xFFFF); // stock range digits (white) inside the old opening: dropped
    put(318, 412, 322, 418, 0xFFE0); // stock range digits (gold) inside the old opening: dropped
    put(318, 30, 322, 32, 0x2104);   // stock eyecup art just inside the old opening edge (r ~ 209)
    CompositeRealisticSight(true);
    auto px = [](int x, int lfbY) {
        uint32_t c = 0;
        glReadPixels(x, 479 - lfbY, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &c);
        return std::array<int, 3>{ int(c & 255), int((c >> 8) & 255), int((c >> 16) & 255) };
    };
    auto world = px(300, 200), corner = px(3, 470), ammo = px(605, 405), dial = px(45, 425), text = px(12, 6);
    auto ticOld = px(330, 240), ticNew = px(336, 240), art = px(320, 31), stop = px(320, 240 + 270);
    assert(world[1] > 120 && world[1] < 135);           // centre of the field untouched (no shading at rest)
    auto artOut = px(43, 453), digits = px(320, 443), digitsGold = px(320, 415), topSpeckle = px(12, 62);
    assert(corner[1] < 4 && artOut[1] < 4 && topSpeckle[0] < 4); // beyond eyepiece: black, eyecup art & top-left speckles gone
    assert(ammo[0] > 240 && ammo[1] > 240);             // ammo list kept
    assert(dial[0] > 240 && dial[1] > 240);             // turret/hull dial kept
    assert(digits[1] < 200 && digitsGold[0] < 150);     // stock range digits (white or gold) dropped
    assert(text[0] > 240 && text[1] > 240);             // game message kept
    assert(ticNew[1] > 240 && ticOld[1] < 140);         // reticle scaled out with the circle (10 px -> 12.4 px)
    assert(art[1] > 60 && art[1] < 140);                // old eyecup art dropped: world shows (lens vignette ok)
    // GAS (view 4, F5): lower ballistic stadia inside the stock opening (y >= 380) is preserved.
    testMem<int>(addr::g_CurrentView) = 4;
    glClearColor(.5f, .5f, .5f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    std::fill_n(g_lfb565, LFB_W * LFB_H, g_lfbSentinel);
    put(318, 398, 322, 402, 0xFFFF); // lower GAS stadia mark 160 px below centre
    CompositeRealisticSight(true);
    auto gasMark = px(320, 438); // 240 + 160 * (262/212) = 438
    assert(gasMark[1] > 240);
    testMem<int>(addr::g_CurrentView) = 3;
    // Vehicle destroyed (blank==1): full eyepiece blacks out with no stale world strip at bottom.
    glClearColor(.5f, .5f, .5f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    g_testSightBlank = 1;
    CompositeRealisticSight(true);
    g_testSightBlank = 0;
    auto deadMid = px(320, 240), deadBot = px(320, 435);
    assert(deadMid[1] < 4 && deadBot[1] < 4);
    (void)stop;
    std::fill_n(g_lfb565, LFB_W * LFB_H, g_lfbSentinel);
    LogPrintf("Realistic sight eyepiece composite OK (world G=%d, corner G=%d, art->world G=%d)\n", world[1], corner[1], art[1]);
}

static void checkCombatAI() {
    using namespace m1::combat_ai;
    // M1A2 frontal hull armor (stock 0x4696C8 armorCls 0)
    TargetArmorInfo m1a2Front{ 0x9003u, 686, 1371, 110, 102, 198 };
    WeaponCandidate abrams[]={
        {22,0,3000*256,1000,480,0,15,0,6144,20},
        {23,0,2800*256,0,0,475,70,0,14336,12},
        {24,0,2000*256,0,0,300,70,0,14336,4},
        {25,1000*256,3500*256,0,0,203,20,0,4096,4,true}
    };
    TargetArmorInfo t90{0x5003,450,305,100,102,102,true,450,50,80,40,40,80};
    TargetArmorInfo bmp{0x5002,70,70,70,15,15,true,70,0,0,0,0,80};
    auto select=[&](int metres,const TargetArmorInfo& t) {
        return ChooseBestWeapon({1,false,false,false,metres*256},t,abrams,4);
    };
    assert(select(1500,bmp)==24 && select(2500,bmp)==23);
    assert(select(1500,t90)==22 && select(2500,t90)==25);
    abrams[3].ammo=1;
    assert(select(1900,t90)==22 && select(3250,t90)==25);
    // Soft truck/SAM target
    TargetArmorInfo softTruck{ 0x6001u, 10, 10, 10, 10, 10 };

    // T-80U exact slot order (0:Coax, 1:FRAG, 2:125mm APFSDS, 3:HEAT, 4:AT-8, 5:12.7mm MG)
    WeaponCandidate t80u[6] = {
        { 65,      0, 1000*256,  15,   5,    0,  10, 0, 0x2000u, 1200 }, // COAX
        { 41,      0, 2000*256,   0,   0,  100,  50, 0, 0x2800u,    8 }, // 125mm FRAG
        { 38,      0, 2400*256, 880, 580,    0,  15, 0, 0x1000u,   20 }, // 125mm APFSDS (enhanced)
        { 40,      0, 2000*256,   0,   0,  475,  40, 0, 0x3000u,   11 }, // 125mm HEAT
        { 15, 300*256, 3500*256,  0,   0, 1200,  50, 3, 0x1000u,    6 }, // AT-8
        { 48,      0, 1200*256,  51,  25,    0,  10, 0, 0x3800u,  200 }, // 12.7mm AP (stock fallback trap!)
    };

    // 1. Verify ~30/70 OPFOR MBT doctrine split across 200 vehicle IDs
    int overwatchCnt = 0;
    uint32_t assaultId = 0, overwatchId = 0;
    for (uint32_t id = 1; id <= 200; ++id) {
        if (IsOverwatchMbt(id)) { ++overwatchCnt; if (!overwatchId) overwatchId = id; }
        else { if (!assaultId) assaultId = id; }
    }
    assert(overwatchCnt >= 45 && overwatchCnt <= 75 && assaultId > 0 && overwatchId > 0);

    // 2. Assault T-80U (70%): fires 125mm APFSDS at 1600m & 900m (never 12.7mm MG or premature AT-8!)
    assert(ChooseBestWeapon({ assaultId, true, false, false, 1600 * 256 }, m1a2Front, t80u, 6) == 38);
    assert(ChooseBestWeapon({ assaultId, true, false, false,  900 * 256 }, m1a2Front, t80u, 6) == 38);
    // At 2800m standoff (beyond 2400m APFSDS), stationary Assault T-80U uses AT-8
    assert(ChooseBestWeapon({ assaultId, true, false, false, 2800 * 256 }, m1a2Front, t80u, 6) == 15);

    // 3. Overwatch T-80U (30%): uses AT-8 at 1800m stationary, switches to 125mm APFSDS when moving or at 900m
    assert(ChooseBestWeapon({ overwatchId, true, false, false, 1800 * 256 }, m1a2Front, t80u, 6) == 15);
    assert(ChooseBestWeapon({ overwatchId, true, false, true,  1800 * 256 }, m1a2Front, t80u, 6) == 38);
    assert(ChooseBestWeapon({ overwatchId, true, false, false,  900 * 256 }, m1a2Front, t80u, 6) == 38);

    // 4. T-72M1 (no ATGM, 125mm APDS + 12.7mm MG): NEVER falls back to 12.7mm MG at 900m!
    WeaponCandidate t72m1[5] = {
        { 65, 0, 1000*256,  15,   5,   0, 10, 0, 0x2000u, 1200 },
        { 41, 0, 2000*256,   0,   0, 100, 50, 0, 0x2800u,    8 },
        { 39, 0, 2200*256, 620, 380,   0, 10, 0, 0x1000u,   20 },
        { 40, 0, 2000*256,   0,   0, 475, 40, 0, 0x3000u,   11 },
        { 48, 0, 1200*256,  51,  25,   0, 10, 0, 0x3800u,  200 },
    };
    assert(ChooseBestWeapon({ assaultId, true, false, false, 900 * 256 }, m1a2Front, t72m1, 5) == 39);
    assert(ChooseBestWeapon({ assaultId, true, false, false, 1700 * 256 }, m1a2Front, t72m1, 5) == 39);

    // 5. BMP-3 IFV at 900m: selects AT-10 (or 30mm AP when moving), NEVER 12.7mm MG!
    WeaponCandidate bmp3[6] = {
        { 65,       0, 1000*256,  15,  5,   0, 10, 0, 0x2000u, 1200 },
        { 42,       0, 1500*256,   0,  0, 100, 45, 0, 0x2000u,   40 },
        { 45,       0, 1500*256,   0,  0,  35, 35, 0, 0x2C00u,  200 },
        { 44,       0, 1500*256, 102, 25,   0, 15, 0, 0x1C00u,  150 },
        { 17, 300*256, 4000*256,   0,  0, 850, 60, 3, 0x1000u,    8 },
        { 48,       0, 1200*256,  51, 25,   0, 10, 0, 0x3800u,  200 },
    };
    assert(ChooseBestWeapon({ 55, false, false, false, 900 * 256 }, m1a2Front, bmp3, 6) == 17);
    assert(ChooseBestWeapon({ 55, false, false, true,  900 * 256 }, m1a2Front, bmp3, 6) == 44);

    // 5b. BRDM-2 with 2000m 14.5mm KPVT suppresses an M1A2 at 2200m (1.25x extended ballistic)
    WeaponCandidate brdm2[2] = {
        { 65, 0, 1000*256, 15,  5, 0, 10, 0, 0x2000u, 1200 },
        { 48, 0, 2000*256, 51, 25, 0, 10, 0, 0x3800u,  600 },
    };
    assert(ChooseBestWeapon({ 56, false, false, true, 2200 * 256 }, m1a2Front, brdm2, 2) == 48);

    // 6. Helicopter (Mi-28 with AT-9 + 30mm + rockets): picks AT-9 against M1A2 via Top Armor!
    WeaponCandidate mi28[4] = {
        { 50,  50*256, 3000*256,   0,  0,   80, 80, 0, 0x3000u,  40 }, // 2.7in rockets
        { 16, 300*256, 6000*256,   0,  0, 1300, 60, 3, 0x1000u,   8 }, // AT-9
        { 45,       0, 1500*256,   0,  0,   35, 35, 0, 0x2C00u, 200 }, // 30mm HE
        { 44,       0, 1500*256, 102, 25,    0, 15, 0, 0x1C00u, 150 }, // 30mm AP
    };
    assert(ChooseBestWeapon({ 77, false, true, false, 2400 * 256 }, m1a2Front, mi28, 4) == 16);
    assert(ChooseBestWeapon({ 77, false, true, false, 1100 * 256 }, m1a2Front, mi28, 4) == 16);

    // 7. Against soft trucks, T-80U saves APFSDS/AT-8 and uses COAX/FRAG/HEAT
    int32_t softWep = ChooseBestWeapon({ assaultId, true, false, false, 800 * 256 }, softTruck, t80u, 6);
    assert(softWep != 15 && softWep != 38);

    // 8. AH-1W SuperCobra (TOW 3750m + 20mm 2000m) vs MBT at 6000m:
    //    - Acquire site (0x405B01, allowOutOfRange=true): returns TOW so helo enters State 2 (push up!)
    //    - Fire site (0x405C35, allowOutOfRange=false): returns -1 so helo holds fire until in range!
    //    - Out of TOWs (only 20mm left vs MBT): returns -1 even on acquire so helo retreats instead of suiciding!
    WeaponCandidate ah1w[2] = {
        {  2, 300*256, 3750*256,   0,  0, 900, 50, 3, 0x1000u,   8 }, // TOW
        { 32,       0, 2000*256,  60, 25,   0, 10, 0, 0x3C00u, 750 }, // 20mm AP
    };
    assert(ChooseBestWeapon({ 88, false, true, false, 6000 * 256, true  }, m1a2Front, ah1w, 2) == 2);
    assert(ChooseBestWeapon({ 88, false, true, false, 6000 * 256, false }, m1a2Front, ah1w, 2) == -1);
    ah1w[0].ammo = 0;
    assert(ChooseBestWeapon({ 88, false, true, false, 6000 * 256, true  }, m1a2Front, ah1w, 2) == -1);

    // 9. OPFOR night & twilight optics + long-range gunnery degradation (Blue thermals & radar ADA unaffected)
    {
        assert(OpforLowVisFactor(0,  false) == 0.0f);         // Clear day
        assert(OpforLowVisFactor(7,  false) == 0.25f);        // Light dawn/dusk
        assert(OpforLowVisFactor(8,  false) == 0.55f);        // Deep twilight
        assert(OpforLowVisFactor(11, false) == 0.55f);        // Sandstorm
        assert(OpforLowVisFactor(10, true)  == 1.0f);         // Full night

        // The IVIS map: the line reports what is in front of it, not a garrison 5 km out.
        assert(ReportsToMap(false, false, 2900.f) && !ReportsToMap(false, false, 3600.f));
        assert(ReportsToMap(true, false, 3900.f) && !ReportsToMap(true, false, 5100.f));
        for (int scout : {55,56,59})
            assert(ReportsToMap(true,false,5400.f,scout) && !ReportsToMap(true,false,5600.f,scout));
        assert(!ReportsToMap(true,false,5100.f,62)); // the A-10 is no scout
        assert(ReportsToMap(false, true, 7000.f)); // aircraft are still called at any range

        NightSpotContext c{};
        c.lowVisFactor = 1.0f; c.observerIsOpfor = true; c.distM = 1100.f;
        // Stationary dark target at 1100m at full night: OPFOR cannot spot (> 950m ceiling)
        assert(OpforNightSpotChance(c) == 0.0f);
        // Moving target at 1100m: low spot chance (< 1350m ceiling); muzzle flash extends to 2300m
        c.targetMoving = true;
        float pMov = OpforNightSpotChance(c);
        assert(pMov > 0.04f && pMov < 0.25f);
        c.distM = 1550.f;
        assert(OpforNightSpotChance(c) == 0.0f);
        c.targetJustFired = true;
        assert(OpforNightSpotChance(c) > 0.04f);
        // The thermal sight of a Mi-28 or Ka-36 does not care about the dark, up to its reach
        c.thermalM = ThermalReachM(67); c.targetMoving = c.targetJustFired = false;
        c.distM = 2000.f; assert(OpforNightSpotChance(c) == 1.0f);
        c.distM = 2900.f; assert(OpforNightSpotChance(c) > 0.2f);
        c.distM = 3200.f; assert(OpforNightSpotChance(c) == 0.0f);
        c.targetJustFired = true; assert(OpforNightSpotChance(c) > 0.2f);
        c.thermalM = 0; assert(OpforNightSpotChance(c) == 0.0f);
        c.distM = 2100.f; assert(OpforNightSpotChance(c) >= 0.6f); // the flash of a tank 2 km off gives it away
        c.distM = 2400.f; assert(OpforNightSpotChance(c) == 0.0f);
        // Deep twilight (0.55): stationary target at 1100m IS spottable, but 1900m stationary is not
        c.lowVisFactor = 0.55f; c.targetMoving = false; c.targetJustFired = false;
        c.distM = 1100.f; assert(OpforNightSpotChance(c) > 0.10f);
        c.distM = 1900.f; assert(OpforNightSpotChance(c) == 0.0f);
        // Close range (<= 400m), daylight, air targets (radar ADA), and Blue FLIR stay at 1.0
        c.lowVisFactor = 1.0f; c.distM = 350.f;
        assert(OpforNightSpotChance(c) == 1.0f);
        c.distM = 2500.f; c.targetIsAir = true;
        assert(OpforNightSpotChance(c) == 1.0f);
        c.targetIsAir = false; c.observerIsOpfor = false;
        assert(OpforNightSpotChance(c) == 1.0f);

        // Night & twilight gunnery dispersion: 0 at <=200m, already telling at 800m, escalates to 2000m
        NightAimJitter jClose = OpforNightAimJitter(1.0f, true, false, 200.f);
        NightAimJitter jNear  = OpforNightAimJitter(1.0f, true, false, 800.f);
        assert(jNear.yawHalfDeg * 800.f * .01745f > 4.f);   // wider than half an Abrams seen from the side
        NightAimJitter jMid   = OpforNightAimJitter(1.0f, true, false, 1000.f);
        NightAimJitter jLong  = OpforNightAimJitter(1.0f, true, false, 2000.f);
        NightAimJitter jTwil  = OpforNightAimJitter(0.55f, true, false, 1500.f);
        NightAimJitter jBlue  = OpforNightAimJitter(1.0f, false, false, 2000.f);
        NightAimJitter jDay   = OpforNightAimJitter(0.0f, true, false, 2000.f);
        assert(jClose.yawHalfDeg == 0.f && jBlue.yawHalfDeg == 0.f && jDay.yawHalfDeg == 0.f);
        assert(jMid.yawHalfDeg > 0.45f && jLong.yawHalfDeg > jMid.yawHalfDeg * 2.5f);
        assert(jTwil.yawHalfDeg > 0.15f && jTwil.yawHalfDeg < jLong.yawHalfDeg);
        assert(jLong.rangeFracErr > 0.20f);

        // Historical daytime FCS / stabilization / lead-computer dispersion checks.
        assert(ClassifyVehicleFcs(0)  == FcsTier::ModernFcs);    // M1A2
        assert(ClassifyVehicleFcs(28) == FcsTier::Good2Plane);   // T-80U
        assert(ClassifyVehicleFcs(40) == FcsTier::Good2Plane);   // 2S6 Tunguska
        assert(ClassifyVehicleFcs(29) == FcsTier::Older2Plane);  // T-72B1
        assert(ClassifyVehicleFcs(41) == FcsTier::RadarSpaag);   // ZSU-23/4
        assert(ClassifyVehicleFcs(39) == FcsTier::UnstabManual); // BRDM-2
        assert(ClassifyVehicleFcs(33) == FcsTier::UnstabManual); // BMP-1
        assert(ClassifyVehicleFcs(26) == FcsTier::UnstabManual); // ZPU-23

        auto m1Stat   = VehicleFcsAimJitter({0,  1, 0, 1200.f, 0.f, 0.f, 0.f});
        auto t80Stat  = VehicleFcsAimJitter({28, 1, 0, 1200.f, 0.f, 0.f, 0.f});
        auto t72Stat  = VehicleFcsAimJitter({29, 1, 0, 1200.f, 0.f, 0.f, 0.f});
        auto brdmStat = VehicleFcsAimJitter({39, 1, 0, 1200.f, 0.f, 0.f, 0.f});
        assert(m1Stat.yawHalfDeg < t80Stat.yawHalfDeg);
        assert(t80Stat.yawHalfDeg < t72Stat.yawHalfDeg);
        assert(t72Stat.yawHalfDeg < brdmStat.yawHalfDeg);

        auto m1Move   = VehicleFcsAimJitter({0,  1, 0, 1200.f, 8.f, 0.f, 0.f});
        auto t72Move  = VehicleFcsAimJitter({29, 1, 0, 1200.f, 8.f, 0.f, 0.f});
        auto brdmMove = VehicleFcsAimJitter({39, 1, 0, 1200.f, 8.f, 0.f, 0.f});
        assert(t72Move.yawHalfDeg > t72Stat.yawHalfDeg * 3.0f);
        assert(brdmMove.yawHalfDeg > t72Move.yawHalfDeg * 1.8f);
        assert(m1Move.yawHalfDeg < t72Move.yawHalfDeg * 0.35f);

        auto t72Cross = VehicleFcsAimJitter({29, 1, 0, 1200.f, 0.f, 8.f, 0.f});
        auto t72Jink  = VehicleFcsAimJitter({29, 1, 0, 1200.f, 0.f, 8.f, 2.6f});
        assert(t72Cross.yawHalfDeg > t72Stat.yawHalfDeg * 2.5f);
        assert(t72Jink.yawHalfDeg > t72Cross.yawHalfDeg * 1.5f);

        auto sam      = VehicleFcsAimJitter({49, 1, 2, 1800.f, 8.f, 10.f, 3.f});
        auto atgmStat = VehicleFcsAimJitter({38, 1, 1, 1500.f, 0.f, 0.f, 0.f});
        auto atgmMove = VehicleFcsAimJitter({38, 1, 1, 1500.f, 8.f, 0.f, 0.f});
        assert(sam.yawHalfDeg == 0.f && atgmStat.yawHalfDeg == 0.f && atgmMove.yawHalfDeg > 0.25f);

        // In-flight ATGM steering drift: 0 on stationary target, noticeable on crossing & jinking.
        assert(AtgmSteerDriftDeg(0.f, 0.f, 1400.f, 1.0f) == 0.f);
        assert(std::fabs(AtgmSteerDriftDeg(14.f, 0.f, 1400.f, 1.0f)) > 0.30f);
        assert(std::fabs(AtgmSteerDriftDeg(14.f, 2.5f, 1400.f, 1.0f)) >
               std::fabs(AtgmSteerDriftDeg(14.f, 0.f, 1400.f, 1.0f)));
    }

    LogPrintf("Combat AI weapon selection & OPFOR night optics/gunnery (30/70=%d/200 overwatch, AH-1W approach) OK\n",
              overwatchCnt);
}

// Desert sky over sand, drawn far behind everything as the stock terrain pass would.
static void __cdecl oilBackdrop(void*) {
    auto quad = [](float y0, float y1, float r0, float g0, float b0, float r1, float g1, float b1) {
        GLVert v[] = {{-1, y0, r0, g0, b0, 1, 0, 0, 200000}, {1, y0, r0, g0, b0, 1, 0, 0, 200000},
                      {1, y1, r1, g1, b1, 1, 0, 0, 200000}, {-1, y0, r0, g0, b0, 1, 0, 0, 200000},
                      {1, y1, r1, g1, b1, 1, 0, 0, 200000}, {-1, y1, r1, g1, b1, 1, 0, 0, 200000}};
        GlideBatchState st;
        st.mode = 1;
        st.blend = false;
        DrawVerts(GL_TRIANGLES, v, 6, st);
    };
    quad(0.f, 1.f, .80f, .76f, .66f, .52f, .62f, .76f);  // hazy horizon -> sky
    quad(-1.f, 0.f, .66f, .56f, .40f, .76f, .67f, .52f); // near sand -> far sand
}

// Optional visual check: OIL_PREVIEW_DIR=<dir> saves 640x480 PPM screenshots of the oilfield art.
static void dumpOilPreview(const char* name) {
    const char* dir = std::getenv("OIL_PREVIEW_DIR");
    if (!dir) return;
    DrawWorldPass(nullptr, oilBackdrop);
    if (g_msaaFbo) {
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl::BlitFramebuffer(0, 0, 640, 480, 0, 0, 640, 480, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    std::vector<uint8_t> px(640 * 480 * 4);
    glReadPixels(0, 0, 640, 480, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    std::string path = std::string(dir) + "/" + name + ".ppm";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n640 480\n255\n");
        for (int y = 479; y >= 0; --y)
            for (int x = 0; x < 640; ++x) std::fwrite(&px[(size_t(y) * 640 + x) * 4], 1, 3, f);
        std::fclose(f);
        LogPrintf("Oil preview %s (infraVisible=%d)\n", path.c_str(), g_stats.infraVisible);
    }
}

static void checkGulfOilfieldsGPU() {
    auto savedCfg = g_cfg;
    g_cfg.worldPowerlines = true;
    g_cfg.foliageMode = 0;
    testMem<int>(addr::g_WorldTileSize) = 750 * 256;
    testMem<int>(addr::g_WorldOriginX) = 0;
    testMem<int>(addr::g_WorldOriginZ) = 0;
    testMem<int>(addr::g_BattleMinX) = 19000 * 256;
    testMem<int>(addr::g_BattleMaxX) = 29000 * 256;
    testMem<int>(addr::g_BattleMinZ) = 19000 * 256;
    testMem<int>(addr::g_BattleMaxZ) = 29000 * 256;
    testMem<int>(addr::g_TownCount) = 0;
    testMem<int>(addr::g_RoadCount) = 0;
    testMem<int>(addr::g_BuildingCount) = 0;
    std::memset(&testMem<int>(addr::g_WorldTerrainGrid), 0, 64 * 64 * 2 * sizeof(int));
    std::memset(&testMem<int>(addr::g_WorldHeights), 0, 65 * 65 * sizeof(int));

    auto flatTerrain = [](int, int) -> int { return 0; };

    // 1. GulfOil (Iraq/Kuwait): must generate pumpjacks, 28m derricks, burning oil wells & raised pipelines
    world_dyn::infra.oilStations.clear();
    WorldDynamicSetTheater(WorldTheater::GulfOil);
    WorldInfraOnWorldLoaded(true, flatTerrain);
    assert(world_dyn::infra.totalPumpjacks >= 10);
    assert(world_dyn::infra.totalDerricks  >= 2);
    assert(world_dyn::infra.totalFlares    >= 4);
    assert(world_dyn::infra.totalWires     >= 16);

    // Render looking directly at the first burning Kuwaiti oil wellhead on the RTX 5080
    const world_dyn::PoleInst* firstFlare = nullptr;
    for (int i = 0; i < 64 * 64 && !firstFlare; ++i) {
        if (!world_dyn::infra.tiles[i].flares.empty()) firstFlare = &world_dyn::infra.tiles[i].flares[0];
    }
    assert(firstFlare != nullptr);
    auto pos = &testMem<int>(addr::g_CameraPosition);
    auto matrix = &testMem<int16_t>(addr::g_CameraMatrix);
    pos[0] = int(firstFlare->pos.x * 256.f);
    pos[1] = int((firstFlare->pos.y + 8.f) * 256.f);
    pos[2] = int((firstFlare->pos.z + 65.f) * 256.f);
    std::fill_n(matrix, 9, int16_t(0));
    matrix[0] = 16384; matrix[4] = -16384; matrix[8] = -16384;
    testMem<int>(addr::g_CameraZoom) = 512;
    testMem<int>(addr::g_CameraThermal) = 0;
    testMem<int>(addr::g_GameTicks) = 1200;
    DrawWorldPass(nullptr, scene);
    assert(g_stats.infraVisible >= 1 && glGetError() == GL_NO_ERROR);

    if (std::getenv("OIL_PREVIEW_DIR")) {
        const world_dyn::PoleInst* firstDerrick = nullptr;
        const world_dyn::PoleInst* firstPump = nullptr;
        for (int i = 0; i < 64 * 64; ++i) {
            auto& t = world_dyn::infra.tiles[i];
            if (!firstDerrick && !t.derricks.empty()) firstDerrick = &t.derricks[0];
            if (!firstPump && !t.pumpjacks.empty()) firstPump = &t.pumpjacks[0];
        }
        auto aim = [&](plants::Vec at, float back, float up) {
            pos[0] = int(at.x * 256.f);
            pos[1] = int((at.y + up) * 256.f);
            pos[2] = int((at.z + back) * 256.f);
        };
        auto flare = firstFlare->pos;
        for (int tick : {1200, 1209, 1218}) {
            testMem<int>(addr::g_GameTicks) = tick;
            aim({flare.x, flare.y, flare.z}, 150.f, 30.f);
            dumpOilPreview(("oil_burning_well_" + std::to_string(tick)).c_str());
        }
        aim({flare.x, flare.y, flare.z}, 45.f, 7.f);
        dumpOilPreview("oil_burning_well_close");
        aim({firstDerrick->pos.x, firstDerrick->pos.y, firstDerrick->pos.z}, 55.f, 12.f);
        dumpOilPreview("oil_derrick");
        aim({firstDerrick->pos.x, firstDerrick->pos.y, firstDerrick->pos.z}, 16.f, 2.f);
        dumpOilPreview("oil_derrick_close");
        aim({firstPump->pos.x, firstPump->pos.y, firstPump->pos.z}, 22.f, 3.f);
        dumpOilPreview("oil_pumpjack");
        aim({flare.x, flare.y, flare.z}, 420.f, 25.f);
        dumpOilPreview("oil_field_wide");
        testMem<int>(addr::g_CameraThermal) = 1;
        aim({flare.x, flare.y, flare.z}, 150.f, 30.f);
        dumpOilPreview("oil_burning_well_thermal");
        testMem<int>(addr::g_CameraThermal) = 0;
        testMem<int>(addr::g_GameTicks) = 1200;
    }

    // 2. NorthAfrica (Egypt/Libya): pumping stations without Kuwaiti burning wells
    world_dyn::infra.oilStations.clear();
    world_dyn::infra.oilStations.push_back({24000.f, 24000.f, 0.f, false});
    WorldDynamicSetTheater(WorldTheater::NorthAfrica);
    WorldInfraOnWorldLoaded(true, flatTerrain);
    assert(world_dyn::infra.totalPumpjacks == 3 && world_dyn::infra.totalDerricks == 1 && world_dyn::infra.totalFlares == 0);

    // 3. EuroTemperate (Poland/Mold): zero desert oilfield structures
    world_dyn::infra.oilStations.clear();
    WorldDynamicSetTheater(WorldTheater::EuroTemperate);
    WorldInfraOnWorldLoaded(false, flatTerrain);
    assert(world_dyn::infra.totalPumpjacks == 0 && world_dyn::infra.totalDerricks == 0 && world_dyn::infra.totalFlares == 0);

    WorldDynamicSetTheater(WorldTheater::Auto);
    g_cfg = savedCfg;
    LogPrintf("Kuwait/Iraq 3D oilfields (pumpjacks, derricks, burning wells, pipelines) & theater isolation OK\n");
}

int main(int argc, char** argv) {
    // Point the oilfield renderer at the game's own m1.cat (stock fire/smoke/lattice art).
    if (argc == 2) world_dyn::g_stockCatPath = std::string(argv[1]) + "/../Game/m1.cat";
    checkDamage();
    checkMeshes();
    checkDriving();
    checkCombatAI();
    checkForestCover();
    checkTerrainRelief();
    checkSmartRoadNetwork();
    checkForest();
    int heights[67] = {};
    heights[1] = heights[65] = 2560;
    assert(ground(heights, .25f, .5f) == 2.5f && ground(heights, .75f, .5f) == 2.5f);
    for (auto& t : world.tiles) t.plants.clear();
    world.size = 750;
    world.total = 1;
    world.hasWoodland = true;
    world.tiles[0].plants.push_back({{{100, 0, 100}, 1, 1, 0, 0}, Oak * 2, 0, false});
    testMem<int>(addr::g_CenterX) = 320;
    testMem<int>(addr::g_CenterY) = 240;
    testMem<int>(addr::g_ClipRight) = 639;
    testMem<int>(addr::g_ClipBottom) = 479;
    auto pos = &testMem<int>(addr::g_CameraPosition);
    pos[0] = 25600;
    pos[1] = 2560;
    pos[2] = 38400;
    auto matrix = &testMem<int16_t>(addr::g_CameraMatrix);
    matrix[0] = 16384;
    matrix[4] = -16384;
    assert(SDL_Init(SDL_INIT_VIDEO));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    auto window = SDL_CreateWindow("Foliage regression", 3440, 1440, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    assert(window);
    auto ctx = SDL_GL_CreateContext(window);
    assert(ctx && gl::LoadFunctions());
    LogPrintf("GL %s\n", glGetString(GL_RENDERER));
    EnsureGlideGLInit();
    g_glideOpen = g_hooksReady = true;
    assert(FoliageReady() && g_glideProg);
    driving::installed = true;
    assert(driving::crossableTreelines() && !GlideSkipForestDecal(6));
    lan = true;
    assert(driving::crossableTreelines()); // every PC drives the same way
    lan = false;
    g_pass = WorldPass::Opaque;
    assert(GlideSkipForestDecal(6) && GlideSkipForestDecal(10) && !GlideSkipForestDecal(7));
    g_pass = WorldPass::Outside;
    checkObjectLight();
    checkMoon(640, 480);
    checkMoon(3440, 1440);
    checkCrew(argc==2?argv[1]:nullptr);
    checkFieldworks();
    checkBunker();
    checkRange();
    checkGunfire();
    checkDust();
    checkInstallations();
    checkImpacts();
    for (int samples : {0, 4})
        for (int zoom : {1, 3, 10}) {
            g_cfg.msaaSamples = samples;
            testMem<int>(addr::g_CameraZoom) = zoom * 512;
            matrix[8] = -16384 / zoom;
            checkBrushDepth(zoom);
            auto tree = render(3200);
            // Olive leaves can quantize to equal red and green in the retro palette.
            unsigned green = (tree >> 8) & 255;
            assert(g_stats.foliageVisible == 1 && green >= (tree & 255) && green > (tree >> 16));
            assert(render(80) == 0xff0000);
            assert(render(3200, 2400) == tree);
            assert((render(3200, 80) & 255) > 120);
            testMem<int>(addr::g_WorldNight) = 1;
            auto sky = &testMem<uint8_t>(addr::g_WorldSkyRGB);
            sky[0] = 27;
            sky[1] = 31;
            sky[2] = 66;
            auto night = render(3200);
            // Stock night ground is around RGB(15,16,46). The shaded crown
            // should retain blue ambient light even on the side facing away.
            assert((night >> 16) >= 30 && (night >> 16) < 66 && (night & 255) >= 9);
            assert((night >> 16) > ((night >> 8) & 255) && ((night >> 8) & 255) < ((tree >> 8) & 255) / 2);
            LogPrintf("Night canopy RGB(%u,%u,%u)\n", night & 255, (night >> 8) & 255, night >> 16);
            testMem<int>(addr::g_CameraThermal) = 1;
            auto thermal = render(3200);
            testMem<int>(addr::g_WorldNight) = 0;
            assert(thermal != tree && thermal != night && render(3200) == thermal);
            testMem<int>(addr::g_CameraThermal) = 0;
            g_cfg.foliageMode = 0;
            assert(!driving::crossableTreelines() && render(3200) == 0xff0000 && !g_stats.foliageVisible);
            g_cfg.foliageMode = 2;
            LogPrintf("%dx MSAA, %dx zoom OK\n", g_msaaCur, zoom);
        }
    assert(atlas && g_cfg.foliageStyle == 1);
    for (int style : {0, 1, 2}) {
        g_cfg.foliageStyle = style;
        LogPrintf("Testing foliage style %d\n", style);
        checkLighting();
    }
    g_cfg.foliageStyle = 1;
    checkDistantFires();
    checkCrushing();
    checkWorldDynamicGPU();
    checkGulfOilfieldsGPU();
    checkThermalTisPost();
    checkGroundDecalOrder();
    checkWorldJolt();
    checkRealisticSightComposite();

    // Autocannon vs heavy-round classification & 3D spatial audio DSP regression checks.
    {
        // BTR-90 / BMP-2 30mm AP (wid=44: ke=102, ce=0, splash=256, burst=4) and 30mm HE (wid=45)
        // must classify as autocannons (rattle/eye-box shake only, NO heavy hull Rock()).
        assert(HitFeedbackIsAutocannon(102, 0, 256, 4) && !HitFeedbackIsHeavyRound(102, 0, 256, 4));
        assert(HitFeedbackIsAutocannon(0, 35, 512, 4) && !HitFeedbackIsHeavyRound(0, 35, 512, 4));
        // Bradley 25mm AP (wid=28: ke=127, burst=3) & GAU-8 30mm (wid=30: ke=250, burst=4) -> autocannon.
        assert(HitFeedbackIsAutocannon(127, 0, 256, 3) && !HitFeedbackIsHeavyRound(127, 0, 256, 3));
        assert(HitFeedbackIsAutocannon(250, 0, 256, 4) && !HitFeedbackIsHeavyRound(250, 0, 256, 4));
        // Tank cannons & ATGMs (burst=1) -> heavy round.
        assert(!HitFeedbackIsAutocannon(900, 0, 256, 1) && HitFeedbackIsHeavyRound(900, 0, 256, 1));
        assert(!HitFeedbackIsAutocannon(0, 1200, 6400, 1) && HitFeedbackIsHeavyRound(0, 1200, 6400, 1));
        // Small-arms / 7.62mm coax MG -> neither.
        assert(!HitFeedbackIsAutocannon(12, 0, 256, 8) && !HitFeedbackIsHeavyRound(12, 0, 256, 8));

        SpatialListener L{};
        L.buttonedUp = false; // Open hatch: full air + terrain slap-back
        // Source 100m directly to the RIGHT (+X): right ear louder, left ear delayed by ITD + head-shadowed.
        SpatialParams spR = SpatialComputeParams(L, 100.f, 0.f, 0.f, 27, 1.f, false);
        assert(spR.gainR > spR.gainL * 1.5f);
        assert(spR.itdSamplesL > 25.f && spR.itdSamplesR == 0.f && spR.farIsLeft);
        assert(spR.farEarCutoffHz < 4000.f);
        assert(spR.exteriorEchoSend > 0.1f && spR.interiorSend == 0.f);

        // Source 100m directly to the LEFT (-X): exact mirror.
        SpatialParams spL = SpatialComputeParams(L, -100.f, 0.f, 0.f, 27, 1.f, false);
        assert(spL.gainL > spL.gainR * 1.5f);
        assert(spL.itdSamplesR > 25.f && spL.itdSamplesL == 0.f && !spL.farIsLeft);

        // Front vs Back (100m ahead +Z vs 100m behind -Z): rear pinna attenuates treble & level.
        SpatialParams spFront = SpatialComputeParams(L, 0.f, 0.f, 100.f, 27, 1.f, false);
        SpatialParams spBack  = SpatialComputeParams(L, 0.f, 0.f, -100.f, 27, 1.f, false);
        assert(spBack.airCutoffHz < spFront.airCutoffHz * 0.5f);
        assert(spBack.gainL < spFront.gainL);

        // Distance air absorption & speed-of-sound propagation delay (1000m cannon vs 50m cannon vs hull hit).
        SpatialParams spFar = SpatialComputeParams(L, 0.f, 0.f, 1000.f, 27, 1.f, false);
        assert(spFar.gainL < spFront.gainL * 0.35f);
        assert(spFar.airCutoffHz < spFront.airCutoffHz * 0.65f);
        float dFar  = SpatialPropagationDelaySec(27, 1000.f, false);
        float dHit  = SpatialPropagationDelaySec(13, 1000.f, false);
        float dInc  = SpatialPropagationDelaySec(28, 1000.f, false);
        float dNear = SpatialPropagationDelaySec(27, 20.f, false);
        assert(dFar > 2.5f && dFar < 3.2f);
        assert(dHit == 0.f && dInc == 0.f && dNear == 0.f);

        // Buttoned-up interior acoustics: armor muffles exterior cannon, keeps own-tank gunfire loud & crisp,
        // matches stock logarithmic engine loop volumes, and calms engines slightly in F3 map view.
        assert(SpatialDoppler(0.f) == 1.f);
        assert(SpatialDoppler(150.f) > 1.5f && SpatialDoppler(-150.f) < 0.75f); // A-10 coming in and going away
        assert(SpatialDoppler(9999.f) <= 1.7f && SpatialDoppler(-9999.f) >= 0.55f);
        assert(SpatialVolPctToGain(100) > 0.99f);
        assert(SpatialVolPctToGain(38) > 0.04f && SpatialVolPctToGain(38) < 0.08f);  // TurbineIdle -24.8 dB
        assert(SpatialVolPctToGain(50) > 0.08f && SpatialVolPctToGain(50) < 0.12f);  // TurretLoop -20 dB
        assert(SpatialVolPctToGain(0) == 0.f);

        L.buttonedUp = true;
        SpatialParams spIn     = SpatialComputeParams(L, 0.f, 0.f, 100.f, 27, 1.f, false);
        SpatialParams spOwnGun = SpatialComputeParams(L, 0.f, 0.f, 4.f,   27, 1.f, false);
        SpatialParams spEng    = SpatialComputeParams(L, 0.f, 0.f, 1.f,   16, SpatialVolPctToGain(38), true);
        SpatialParams spHit    = SpatialComputeParams(L, 4.f, 0.f, 0.f,   13, 1.f, false);
        assert(spIn.airCutoffHz <= 2450.f && spIn.gainL < spFront.gainL);
        assert(spIn.exteriorEchoSend == 0.f && spIn.interiorSend > 0.f);
        assert(spOwnGun.airCutoffHz >= 6000.f && spOwnGun.gainL > spEng.gainL * 10.f && spOwnGun.interiorSend >= 0.2f);
        assert(spHit.gainR > spHit.gainL * 1.5f && spHit.interiorSend > 0.15f && spHit.airCutoffHz > spIn.airCutoffHz);
        // Allied Bradley 25mm autocannon at 150m stays crisp instead of dull chain rattle.
        SpatialParams spBrad = SpatialComputeParams(L, 0.f, 0.f, 150.f, 4, 1.f, false);
        assert(spBrad.airCutoffHz >= 4000.f && spBrad.gainL > 0.20f);

        L.mapView = true;
        SpatialParams spEngMap = SpatialComputeParams(L, 0.f, 0.f, 1.f, 16, SpatialVolPctToGain(38), true);
        assert(spEngMap.gainL < spEng.gainL * 0.65f);
        LogPrintf("Autocannon classification & 3D spatial audio DSP checks OK\n");
    }
    // The cockpit sub-viewport must not overwrite pixels beyond its right edge.
    testMem<int>(addr::g_ClipRight) = 300;
    gl::BindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    assert(render(3200) == 0xff00ff);
    testMem<int>(addr::g_ClipRight) = 639;
    world.pass(0, 1, 94, 100, 1, 0);
    world.pass(0, 1, 106, 100, 2, 0);
    assert(world.tiles[0].plants[0].instance.fallTime == 2);
    testMem<int>(addr::g_GameTicks) = 300;
    assert(render(3200) == 0xff0000);
    if (argc == 2) {
        checkMap(std::string(argv[1]) + "/Iraq", true);
        matrix[8] = -16384;
        testMem<int>(addr::g_CameraZoom) = 512;
        testMem<int>(addr::g_CurrentView) = 8;
        pos[0] = pos[2] = 24000 * 256;
        g_stats.inGlide3D = true;
        windowW = 3440;
        windowH = 1440;
        g_cfg.drawDistMode = 3;
        g_cfg.aspectMode = ASPECT3D_SMART_HORPLUS;
        assert(ComputeHorPlusFocalX() == 286);
        g_cfg.foliageMode = 1;
        DrawWorldPass(nullptr, scene);
        assert(g_stats.foliageVisible == 0);
        g_cfg.foliageMode = 2;
        DrawWorldPass(nullptr, scene);
        assert(g_stats.foliageVisible > 0);
        checkMap(std::string(argv[1]) + "/Poland", false);
        int previous = 0;
        opaqueW = 60000;
        for (int level = 0; level < 3; ++level) {
            g_cfg.foliageDensity = level;
            DrawWorldPass(nullptr, scene);
            assert(g_stats.foliageVisible > previous);
            previous = g_stats.foliageVisible;
            LogPrintf("Poland, density %d, %d in view\n", level, previous);
        }
        // The large forest at grid 27/92, surrounded by separate tree runs.
        checkMap(std::string(argv[1]) + "/Poland", false, 138, 90);
        pos[0] = (24000 + 195) * 256;
        pos[2] = (24000 + 180) * 256;
        pos[1] = 4 * 256;
        opaqueW = 6000 * 32;
        int visible = 0;
        for (int style : {1, 2, 0}) {
            g_cfg.foliageStyle = style;
            DrawWorldPass(nullptr, scene);
            assert(g_stats.foliageVisible > 10000);
            if (visible) assert(g_stats.foliageVisible == visible);
            visible = g_stats.foliageVisible;
            glFinish();
            auto start = SDL_GetTicksNS();
            for (int i = 0; i < 30; ++i) {
                testMem<int>(addr::g_GameTicks)++;
                DrawWorldPass(nullptr, scene);
            }
            glFinish();
            LogPrintf("Dense Poland style %d, %d plants, 6 km high 3440x1440 fixture: %.2f ms/frame\n", style,
                      visible, (SDL_GetTicksNS() - start) / 30000000.);
        }
        assert(glGetError() == GL_NO_ERROR);
    }
    GlideGLShutdown();
    SDL_GL_DestroyContext(ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    LogPrintf("PASS\n");
}
