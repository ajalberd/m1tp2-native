#pragma once
#include "common.h"
#include <cstdlib>

// A line round the signs of the player's own platoon on the map.
namespace m1::map_outline {
// The pixels of one unit's sign.
struct Outline {
    static constexpr int R = 24;
    bool on[2*R+3][2*R+3]{}; // a free row on every side
    void add(int x, int y) { if (std::abs(x) <= R && std::abs(y) <= R) on[y+R+1][x+R+1] = true; }
    template<class Plot> void draw(Plot plot) const {
        for (int y = 0; y < 2*R+3; ++y) for (int x = 0; x < 2*R+3; ++x)
            if (!on[y][x] && ((x && on[y][x-1]) || (y && on[y-1][x]) || (x < 2*R+2 && on[y][x+1]) || (y < 2*R+2 && on[y+1][x])))
                plot(x-R-1,y-R-1);
    }
};

inline uint8_t* pixel(SurfaceObj* s, int x, int y) {
    const unsigned xx = x, yy = y;
    return xx < s->width && yy < s->clipY1 && xx+s->clipX0 < s->pitch && yy+s->clipY0 < s->height
        ? &s->pixels[(yy+s->clipY0)*s->pitch+xx+s->clipX0] : nullptr;
}

// The gray of the game's palette. The fire colours 176 to 191 flicker.
inline int gray() {
    int best = 0, least = 1 << 30;
    for (int i = 1; i < 256; ++i) {
        if (i >= 176 && i < 192) continue;
        const auto* c = &mem<uint8_t>(addr::g_Palette768 + 3*i);
        const int r = c[0]-130, g = c[1]-130, b = c[2]-130, d = r*r+g*g+b*b;
        if (d < least) { least = d; best = i; }
    }
    return best;
}

// Lets the game draw its sign at x, y: a dot, a sprite or two. What that changes in the picture is the shape.
template<class Draw> void around(SurfaceObj* s, int x, int y, Draw draw) {
    if (!s->pixels || s->bytesPerPx != 1) return draw();
    constexpr int R = Outline::R;
    uint8_t before[2*R+1][2*R+1]{};
    auto each = [&](auto f) {
        for (int dy = -R; dy <= R; ++dy) for (int dx = -R; dx <= R; ++dx)
            if (const auto* at = pixel(s,x+dx,y+dy)) f(dx,dy,*at);
    };
    each([&](int dx, int dy, uint8_t c) { before[dy+R][dx+R] = c; });
    draw();
    Outline line;
    bool sign[256]{}; // its colours, to leave the next tank's alone
    each([&](int dx, int dy, uint8_t c) { if (before[dy+R][dx+R] != c) { line.add(dx,dy); sign[c] = true; } });
    const int c = gray();
    line.draw([&](int dx, int dy) { if (auto* at = pixel(s,x+dx,y+dy); at && !sign[*at]) *at = uint8_t(c); });
}

// Draws one object itself and answers true, or leaves it to the stock map.
using Painter = bool (*)(SurfaceObj*, int x, int y, uint32_t p, int zoom, int icons, int flash);
bool replace(Painter painter); // false while the map is not hooked
void install();
} // namespace m1::map_outline
