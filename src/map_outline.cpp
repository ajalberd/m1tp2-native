#include "map_outline.h"
#include "patch.h"

namespace m1::map_outline {
namespace {
constexpr uint32_t kStock = 0x4556c0, kCall = 0x455a2d; // once per visible object, scenery included
Painter other;

// A tank of the player's own NATO platoon has one of the crew numbers 1 to 4.
bool own(uint32_t p) {
    if (mem<int>(p + 0x38) != 1) return false;
    const auto td = mem<uint32_t>(p + 0x288);
    return td && (mem<uint32_t>(td + 0x30) & 0xc000) == 0x8000 && mem<unsigned>(td + 0xe8) - 1u < 4u;
}
void __cdecl unit(SurfaceObj* s, int x, int y, uint32_t p, int zoom, int icons, int flash) {
    if (other && other(s, x, y, p, zoom, icons, flash)) return;
    auto stock = [&] { reinterpret_cast<void(__cdecl*)(SurfaceObj*, int, int, uint32_t, int, int, int)>(kStock)(s, x, y, p, zoom, icons, flash); };
    own(p) ? around(s, x, y, stock) : stock();
}
bool installed;
} // namespace

void install() {
    if (installed) return;
    installed = InstallCallVerified(kCall, kStock, reinterpret_cast<void*>(&unit));
    LogPrintf("[MAP] Line round the own platoon: %s\n", installed ? "OK" : "SKIP");
}
bool replace(Painter painter) {
    install(); // OPFOR may be on before the other hooks are set
    other = painter;
    return installed;
}
} // namespace m1::map_outline
