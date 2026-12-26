#pragma once
#include "common.h"
#include "gl_loader.h"
#include "foliage_mesh.h"
#include "gunfire.h"
#include "vehicle_damage.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace m1::lighting3d {
using plants::Vec;
constexpr int maxLights = 6;
constexpr int shadowSize = 2048;
constexpr float shadowWidth = 768.f;
// A second, sharper map around the camera. At 37 cm a texel the wide map cannot follow a moving
// tank: the light on its hull pulsed each time it crossed one.
constexpr float closeShadowWidth = 128.f;
constexpr int aoSize = 1024;
constexpr float aoWidth = 256.f;

// Keep atmospheric perspective and the original Glide fog on the same distance scale.
inline float fogDistanceScale() {
    if (g_cfg.fogMode == FOG_EXT_4X) return 4.f;
    if (g_cfg.fogMode == FOG_EXT_2X) return 2.f;
    constexpr float automatic[] = {1.f, 1.5f, 2.2f, 3.2f};
    return automatic[std::clamp(g_cfg.drawDistMode, 0, 3)];
}

struct Sky {
    Vec sun{.43f, .8f, -.38f}, tint{1, 1, 1}, horizon{};
    float direct = 1, haze = 0;

    void sample(bool night, bool thermal) {
        *this = Sky{};
        if (thermal) return;
        int preset = mem<int>(addr::g_SkyPreset);
        auto rgb = mem<uint32_t>(addr::g_SkyColor);
        horizon = {float((rgb >> 16) & 255) / 255.f, float((rgb >> 8) & 255) / 255.f, float(rgb & 255) / 255.f};
        if (!rgb) horizon = {.52f, .59f, .68f};
        // The arid maps can reuse a clear sky in slots 4/5. Use the actual
        // visibility setting as well as the slot to distinguish those cases.
        float start = mem<float>(addr::g_SkyFogStart);
        bool overcast = (preset == 4 || preset == 5) && start < 4096.f;
        bool twilight = preset >= 6 && preset <= 9;
        if (night) {
            auto c = &mem<uint8_t>(addr::g_WorldSkyRGB);
            horizon = c[2] >= 8 && c[2] <= 128 && c[2] >= c[0] ? Vec{c[0] / 255.f, c[1] / 255.f, c[2] / 255.f}
                                                               : Vec{.106f, .122f, .259f};
        } else if (g_cfg.weatherLighting) {
            if (overcast) {
                direct = preset == 4 ? .31f : .16f;
                tint = {.83f, .87f, .94f};
            } else if (preset == 11) {
                direct = .14f;
                tint = {.96f, .82f, .65f};
            } else if (twilight) {
                direct = preset >= 8 ? .36f : .69f;
                tint = preset >= 8 ? Vec{.85f, .83f, .97f} : Vec{1.06f, .88f, .75f};
                sun = {.72f, .49f, -.31f};
            } else if (preset == 2 || preset == 3) {
                direct = .78f;
                tint = {.97f, .98f, 1.f};
            }
        }
        if (g_cfg.atmosphericHaze && g_cfg.fogMode != FOG_OFF) {
            float density = night ? .13f : preset == 11 ? .55f : overcast ? .39f : twilight ? .25f : .17f;
            haze = density / fogDistanceScale();
        }
    }
};

// How bright the stock ground is beside clear midday, from its own palette. Entries 104-111 are its middle tones.
inline Vec groundLevel(const uint32_t* palette, bool arid) {
    Vec sum{};
    for (int i = 104; i < 112; ++i) {
        sum.x += float(palette[i] & 255);
        sum.y += float((palette[i] >> 8) & 255);
        sum.z += float((palette[i] >> 16) & 255);
    }
    const Vec day = arid ? Vec{169, 152, 122} : Vec{63, 73, 47};
    return {sum.x / 8 / day.x, sum.y / 8 / day.y, sum.z / 8 / day.z};
}

// Light on plants and structures. They have to darken with the ground they stand on: an average of the whole
// palette, with its sky and its bright markings, kept trees near their midday colours in deep twilight.
// A `soft` below 1 darkens less than the ground does and leaves midday alone.
inline Vec objectLight(const uint32_t* palette, bool thermal, bool arid, float soft = 1.f) {
    if (!thermal) {
        const Vec level = groundLevel(palette, arid);
        if (level.x + level.y + level.z <= 0) return {1, 1, 1};
        auto part = [soft](float full, float k) { return full * std::pow(std::clamp(k, .05f, 1.3f), soft); };
        return {part(1.14f, level.x), part(1.055f, level.y), part(.86f, level.z)};
    }
    Vec sum{};
    for (int i = 1; i < 255; ++i) {
        sum.x += float(palette[i] & 255);
        sum.y += float((palette[i] >> 8) & 255);
        sum.z += float((palette[i] >> 16) & 255);
    }
    const float peak = std::max({sum.x, sum.y, sum.z});
    if (peak < 1) return {1, 1, 1};
    return {sum.x / peak, sum.y / peak, sum.z / peak};
}

struct Pulse {
    float radius, intensity, lifetime;
};

// Visual sprite families in the stock effect table (0x4792A0).
// Radii, brightness and decay are artistic settings in metres and game ticks.
inline Pulse pulseFor(int kind) {
    switch (kind) {
    case 2:
        return {30, .91f, 15}; // muzz00
    case 19:
    case 21:
        return {15, .60f, 10}; // smaller flash variants
    case 10:
        return {26, .84f, 26}; // expl000
    case 11:
        return {41, 1.15f, 36}; // arty00
    case 12:
    case 13:
        return {64, 1.45f, 52};
    case 14:
    case 15:
        return {38, 1.15f, 25}; // wham1
    case 17:
    case 18:
        return {54, 1.35f, 45}; // self00 / big00
    default:
        return {}; // smoke, dust, debris and unrecognized sprites
    }
}

struct Light {
    Vec offset;
    float inverseRadius2, intensity, priority;
};

struct Scene {
    Vec eye;
    float camera[9], zoom, cx, cy, snapX, snapZ, closeSnapX, closeSnapZ;
    bool night, thermal, daylight;
    Light lights[maxLights];
    int count;
    GLuint shadow, closeShadow, occlusion;
    Sky sky;
    float aoX, aoZ;
    float meanWorldY = 0.f;
    float reliefSpanY = 40.f;
    bool  worldDesert = false;
    GLuint heightTex = 0;
    float heightOrgX = 0.f;
    float heightOrgZ = 0.f;

    void collect(float focalX) {
        count = 0;
        shadow = closeShadow = occlusion = 0;
        auto pos = &mem<int>(addr::g_CameraPosition);
        eye = {pos[0] / 256.f, pos[1] / 256.f, pos[2] / 256.f};
        auto fixed = &mem<int16_t>(addr::g_CameraMatrix);
        for (int i = 0; i < 9; ++i) camera[i] = fixed[i] / 16384.f;
        zoom = std::clamp(mem<int>(addr::g_CameraZoom), 256, 16384) / 512.f;
        cx = float(mem<int>(addr::g_CenterX));
        cy = float(mem<int>(addr::g_CenterY));
        thermal = mem<int>(addr::g_CameraThermal) != 0;
        night = !thermal && mem<int>(addr::g_WorldNight) != 0;
        daylight = !thermal && !night && g_cfg.daylightShadows;
        sky.sample(night, thermal);
        // Snap the two projections independently to avoid crawling shadows.
        snapX = std::remainder(eye.x - eye.y * sky.sun.x / sky.sun.y, shadowWidth / shadowSize);
        snapZ = std::remainder(eye.z - eye.y * sky.sun.z / sky.sun.y, shadowWidth / shadowSize);
        closeSnapX = std::remainder(eye.x - eye.y * sky.sun.x / sky.sun.y, closeShadowWidth / shadowSize);
        closeSnapZ = std::remainder(eye.z - eye.y * sky.sun.z / sky.sun.y, closeShadowWidth / shadowSize);
        aoX = std::remainder(eye.x, aoWidth / aoSize);
        aoZ = std::remainder(eye.z, aoWidth / aoSize);
        if (thermal || (!g_cfg.effectLighting && !g_cfg.wreckLighting)) return;
        // Slopes of the four view edges in camera space. Keep lights just
        // outside the frame if their illuminated area extends into the view.
        const float left = -cx / (focalX * zoom), right = (640.f - cx) / (focalX * zoom);
        const float top = -cy / (512.f * zoom), bottom = (480.f - cy) / (512.f * zoom);
        auto addLight = [&](Vec v, Pulse pulse, float flicker) {
            auto axis = [&](int k) { return v.x * camera[k] + v.y * camera[3 + k] + v.z * camera[6 + k]; };
            float forward = axis(2) * zoom, x = axis(0), y = axis(1);
            if (forward < -pulse.radius) return;
            auto outside = [&](float gap, float slope) {
                return gap > 0.f && gap * gap > pulse.radius * pulse.radius * (1.f + slope * slope);
            };
            if (outside(left * forward - x, left) || outside(x - right * forward, right) ||
                outside(top * forward - y, top) || outside(y - bottom * forward, bottom)) return;
            bool visible = forward > 0 && x >= left * forward && x <= right * forward &&
                           y >= top * forward && y <= bottom * forward;
            float strength = pulse.intensity * (night ? 1.f : .42f);
            float inv = 1.f / (pulse.radius * pulse.radius);
            // Prefer visible sources and avoid reshuffling the six slots on every flicker.
            float priority = strength / (1.f + (v.x * v.x + v.y * v.y + v.z * v.z) * inv);
            if (visible) priority += 2.f;
            int j = count;
            while (j && priority > lights[j - 1].priority) {
                if (j < maxLights) lights[j] = lights[j - 1];
                --j;
            }
            if (j < maxLights) {
                lights[j] = {v, inv, strength * flicker, priority};
                count = std::min(count + 1, maxLights);
            }
        };
        auto now = mem<uint32_t>(addr::g_GameTicks);
        if (g_cfg.wreckLighting) {
            for (unsigned i=0;i<damage::flameCount;i++) {
                auto& f=damage::flames[i];
                addLight({f.x-eye.x,f.y-eye.y,f.z-eye.z},{18.f,.86f*f.heat,0},
                         .89f+.11f*std::sin(f.phase*14.f));
            }
        }
        auto& shots = gunfire::pool;
        if (g_cfg.effectLighting) {
            for (unsigned i = 0; i < shots.count; ++i) {
                const auto& shot = shots.recent(i);
                if (now - shot.tick >= 8) break;
                float intensity = shot.flash(now) * (.95f + .3f * shot.variation);
                if (intensity <= 0) continue;
                auto m = shot.muzzle;
                addLight({m.x - eye.x, m.y - eye.y, m.z - eye.z},
                         {16.f * shot.scale, intensity * shot.scale, 0}, 1.f);
            }
        }
        int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < n; ++i) {
            uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
            if (p < 0x10000 || p >= 0x80000000u) continue;
            int type = mem<int>(p + 0x38), model = mem<int>(p + 0x3c);
            if ((type != 2 && type != 3) || model < 0) continue;
            if (model == 3) continue; // smoke screen
            // Wrecks start with smok0..2 (102) and loop smok3..8 (103).
            // Both animations have flames at their base, unlike the smoke screen.
            bool fire = model == 2 || model == 27 || (type == 3 && (model == 102 || model == 103));
            Pulse pulse;
            int kind = mem<int>(p + 0x74);
            float flicker = 1.f;
            if (fire) {
                if (!g_cfg.wreckLighting) continue;
                float phase = (now % 100000) * .01f + (mem<uint32_t>(p) & 255) * .73f;
                flicker = .83f + .11f * std::sin(phase * 9.4f) + .06f * std::sin(phase * 23.2f);
                pulse = {model == 27 ? 17.f : 32.f, night ? 1.15f : .77f, 0};
            } else {
                if (type != 2 || !g_cfg.effectLighting) continue;
                float age = float(now - mem<uint32_t>(p + 0x138));
                pulse = pulseFor(kind);
                if (age >= pulse.lifetime) continue;
                float fade = 1.f - age / pulse.lifetime;
                pulse.intensity *= fade * fade;
            }
            Vec v{mem<int>(p + 0x40) / 256.f - eye.x, mem<int>(p + 0x44) / 256.f - eye.y,
                  mem<int>(p + 0x48) / 256.f - eye.z};
            // The original kind-19 sprite can still exist when the game has
            // spare slots. Don't light the same muzzle twice or spend two lights.
            if (!fire && kind == 19) {
                bool matched = false;
                for (unsigned j = 0; j < shots.count; ++j) {
                    const auto& shot = shots.recent(j);
                    if (now - shot.tick >= 10) break;
                    auto m = shot.muzzle;
                    float dx = m.x - eye.x - v.x, dy = m.y - eye.y - v.y, dz = m.z - eye.z - v.z;
                    if (dx*dx + dy*dy + dz*dz < 9.f) { matched = true; break; }
                }
                if (matched) continue;
            }
            v.y += 1.25f;
            addLight(v, pulse, flicker);
        }
    }
};
inline Scene scene{};

// Camera-relative metres for both native meshes and reconstructed Glide surfaces.
// Shear onto the XZ plane along the same sun vector used for leaf shading.
inline constexpr char sunGLSL[] = R"GLSL(
uniform vec2 sunSnap;
uniform vec3 sunDirection;
uniform vec2 aoSnap;
uniform float directSun;
vec3 aoCoord(vec3 p) {
    return vec3((p.xz+aoSnap)/256.,-p.y/1024.)+.5;
}
vec3 sunCoord(vec3 p, vec2 snap, float width) {
    return vec3((p.xz-p.y*sunDirection.xz/sunDirection.y+snap)/width,-p.y/1024.)+.5;
}
)GLSL";

inline constexpr char surfaceGLSL[] = R"GLSL(
uniform bool daylight, castShadows;
uniform sampler2DShadow sceneDepth, closeDepth;
uniform vec2 closeSnap;
uniform sampler2D overheadDepth;
uniform bool ambientOcclusion;
uniform vec3 weatherTint;
uniform vec4 air; // horizon colour and optical density per kilometre
uniform vec3 worldEye;
uniform vec4 terrainDetail; // x=strength, y=meanWorldY, z=isDesert, w=reliefSpanY
uniform sampler2D terrainHeightTex;
uniform vec4 terrainHeightInfo; // x=orgX, y=orgZ, z=tileM(750), w=enabled(0/1)
vec3 smoothGroundNormal(vec3 p, vec3 n) {
    if (terrainHeightInfo.w <= .5 || n.y < .25) return n;
    vec3 wp = worldEye + p;
    vec2 g = (wp.xz - terrainHeightInfo.xy) / terrainHeightInfo.z;
    if (g.x < 0. || g.y < 0. || g.x > 64. || g.y > 64.) return n;
    // Exact M1TP2 piecewise-linear diagonal triangle height (zero saddle error on steep rolling hills!)
    ivec2 t = clamp(ivec2(floor(g)), ivec2(0), ivec2(63));
    vec2 f = clamp(g - vec2(t), vec2(0.), vec2(1.));
    float h00 = texelFetch(terrainHeightTex, t, 0).r;
    float h10 = texelFetch(terrainHeightTex, t + ivec2(1, 0), 0).r;
    float h01 = texelFetch(terrainHeightTex, t + ivec2(0, 1), 0).r;
    float h11 = texelFetch(terrainHeightTex, t + ivec2(1, 1), 0).r;
    float gh = (f.x > f.y)
        ? h00 + (h10 - h00) * f.x + (h11 - h10) * f.y
        : h00 + (h01 - h00) * f.y + (h11 - h01) * f.x;
    // Elevated roofs/turret decks keep their 3D normal. Fade over 1.2..2.4m instead of a hard cut so a
    // road quad bridging enhanced terrain doesn't pop between two shadings along its triangle edges.
    float groundW = 1. - smoothstep(1.2, 2.4, abs(wp.y - gh));
    if (groundW <= 0.) return n;
    vec2 uv = (g + .5) / 65.;
    float d = .1 / 65.;
    float hL = texture(terrainHeightTex, uv - vec2(d, 0.)).r;
    float hR = texture(terrainHeightTex, uv + vec2(d, 0.)).r;
    float hB = texture(terrainHeightTex, uv - vec2(0., d)).r;
    float hF = texture(terrainHeightTex, uv + vec2(0., d)).r;
    vec3 ground = normalize(vec3(hL - hR, terrainHeightInfo.z * .2, hB - hF));
    return normalize(mix(n, ground, groundW));
}
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * .1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3. - 2. * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1., 0.));
    float c = hash21(i + vec2(0., 1.));
    float d = hash21(i + vec2(1., 1.));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
vec3 terrainMacro(vec3 base, vec3 p, vec3 normal) {
    if (terrainDetail.x <= .001 || normal.y < .72) return base;
    float flatMask = smoothstep(.72, .90, normal.y) * terrainDetail.x;
    vec3 wp = worldEye + p;
    float nFine = vnoise(wp.xz * .014) - .5;
    float nBroad = vnoise(wp.xz * .0042 + vec2(17.3, 9.1)) - .5;
    float elev = clamp((wp.y - terrainDetail.y) / max(18., terrainDetail.w), -1., 1.);
    float steep = clamp((1. - normal.y) * 14., 0., 1.);
    vec3 tint = vec3(1.);
    if (terrainDetail.z > .5) {
        // Arid desert: warm ochre wadis, paler rocky ridges, subtle wind-blown sand undulation.
        float dune = sin(wp.x * .011 + wp.z * .007 + nBroad * 2.5) * .5;
        tint += vec3(.055, .042, .018) * (nFine * .9 + dune * .45);
        tint += vec3(.045, .042, .036) * elev;
        tint += vec3(-.04, -.045, -.045) * steep;
    } else {
        // Temperate farmland & hills: subtle muted crop plots, damp valley basins, drier crests.
        vec2 plotUV = wp.xz / 310.;
        vec2 cell = floor(plotUV);
        vec2 f = fract(plotUV);
        float border = smoothstep(0., .08, f.x) * smoothstep(0., .08, 1. - f.x) *
                       smoothstep(0., .08, f.y) * smoothstep(0., .08, 1. - f.y);
        float ph = hash21(cell + vec2(3.7, 11.3));
        vec3 plotTint = ph < .28 ? vec3(.06, .04, -.04)   // muted golden stubble
                      : ph < .52 ? vec3(.05, -.02, -.04) // warm tilled loam
                      : ph < .76 ? vec3(-.04, .035, -.02)// rich meadow grass
                                 : vec3(-.02, -.02, -.01);// dark pasture
        // Avoid painting crop plots onto bright concrete/water/roads by weighting toward natural mid-tones.
        float greenBias = smoothstep(.05, .25, base.g) * (1. - smoothstep(.12, .28, base.b - base.g));
        tint += plotTint * (.85 * border * greenBias);
        tint += vec3(.045, .055, .025) * (nFine * .85 + nBroad * .65);
        tint += vec3(.035, .020, -.018) * elev;          // warmer crests, cooler damp valleys
        tint += vec3(.05, .015, -.035) * steep;          // earthy/rocky steeper hillsides
    }
    return base * mix(vec3(1.), clamp(tint, vec3(.82), vec3(1.18)), flatMask);
}
vec3 haze(vec3 c, vec3 p) {
    if(air.w<=0.) return c;
    float km=max(0.,length(p)-120.)*.001;
    float amount=1.-exp(-air.w*km);
    return mix(c,air.rgb,amount);
}
// Approximate the blocked sky around the point using an overhead height
// field. Two rings soften contacts, with reduced weight for high canopies.
float ambientShade(vec3 p) {
    vec3 uv=aoCoord(p);
    float r=max(abs(uv.x-.5),abs(uv.y-.5));
    if(r>.48 || uv.z<=0. || uv.z>=1.) return 0.;
    float sum=0.;
    for(int i=0;i<8;++i) {
        float a=6.2831853*float(i)/8.;
        float distanceM=(i%2==0)?.85:2.1;
        vec2 offset=vec2(cos(a),sin(a))*distanceM/256.;
        float h=(uv.z-textureLod(overheadDepth,uv.xy+offset,0.).r)*1024.;
        sum+=smoothstep(.18,distanceM,h)*(1.-.68*smoothstep(4.,15.,h));
    }
    return (.32/8.)*sum*(1.-smoothstep(.38,.48,r));
}
uniform int lightCount;
uniform vec4 lamps[6];
uniform float strength[6];
vec3 illuminate(vec3 base, vec3 p, vec3 normal, bool terrain) {
    if(terrain) base=terrainMacro(base,p,normal);
    base*=weatherTint;
    if(ambientOcclusion) base*=1.-ambientShade(p);
    if(daylight && terrain && normal.y>.35) {
        vec3 sun=normalize(sunDirection);
        float slope=dot(normal,sun)-sun.y;
        base*=1.+clamp(slope*.33,-.16,.08)*directSun*smoothstep(.35,.8,normal.y);
    }
    if(castShadows) {
        vec3 uv=sunCoord(p,sunSnap,768.), near=sunCoord(p,closeSnap,128.);
        float edge=max(abs(uv.x-.5),abs(uv.y-.5));
        float closeEdge=max(abs(near.x-.5),abs(near.y-.5));
        if(edge<.49 && uv.z>0. && uv.z<1.) {
            float vis=1.;
            uv.z-=.32/1024.;
            near.z=uv.z;
            if(closeEdge>.40) {
                vec2 stepUV=vec2(.62)/vec2(textureSize(sceneDepth,0));
                vis=.25*(texture(sceneDepth,uv+vec3(stepUV,0.))+
                         texture(sceneDepth,uv-vec3(stepUV,0.))+
                         texture(sceneDepth,uv+vec3(stepUV.x,-stepUV.y,0.))+
                         texture(sceneDepth,uv+vec3(-stepUV.x,stepUV.y,0.)));
            }
            if(closeEdge<.48) {
                // Sixteen taps on a 30 cm spiral: a soft edge that moves smoothly with its caster.
                float sharp=0.;
                for(int i=0;i<16;++i) {
                    float a=2.3999632*float(i);
                    sharp+=texture(closeDepth,near+vec3(vec2(cos(a),sin(a))*sqrt((float(i)+.5)/16.)*(.30/128.),0.));
                }
                vis=mix(sharp/16.,vis,smoothstep(.40,.48,closeEdge));
            }
            float shade=directSun*(1.-vis)*(1.-smoothstep(.38,.49,edge));
            base*=1.-vec3(.33,.30,.24)*shade;
        }
    }
    float energy=0.;
    for(int i=0;i<lightCount;i++) {
        vec3 ray=lamps[i].xyz-p;
        float d2=dot(ray,ray);
        float s=max(0.,1.-d2*lamps[i].w);
        float facing=max(0.,dot(normal,ray)*inversesqrt(max(.01,d2)));
        energy+=strength[i]*s*s*(.23+.77*facing)/(1.+5.*d2*lamps[i].w);
    }
    vec3 warm=vec3(1.,.57,.22)*(.55+base)*min(energy,1.65);
    return base+warm*(1.-base);
}
)GLSL";

struct Uniforms {
    GLint daylight, shadows, snap, closeSnap, count, lamps[maxLights], power[maxLights];
    GLint sun, direct, tint, air, ao, aoSnap, worldEye, terrainDetail, terrainHeightInfo;
    void init(GLuint program) {
        auto loc = [program](const char* name) { return gl::GetUniformLocation(program, name); };
        sun = loc("sunDirection");
        direct = loc("directSun");
        tint = loc("weatherTint");
        air = loc("air");
        ao = loc("ambientOcclusion");
        aoSnap = loc("aoSnap");
        worldEye = loc("worldEye");
        terrainDetail = loc("terrainDetail");
        terrainHeightInfo = loc("terrainHeightInfo");
        daylight = loc("daylight");
        shadows = loc("castShadows");
        snap = loc("sunSnap");
        closeSnap = loc("closeSnap");
        count = loc("lightCount");
        for (int i = 0; i < maxLights; ++i) {
            lamps[i] = loc(("lamps[" + std::to_string(i) + "]").c_str());
            power[i] = loc(("strength[" + std::to_string(i) + "]").c_str());
        }
        gl::UseProgram(program);
        gl::Uniform1i(loc("sceneDepth"), 1);
        gl::Uniform1i(loc("overheadDepth"), 2);
        gl::Uniform1i(loc("closeDepth"), 5);
        GLint hLoc = loc("terrainHeightTex");
        if (hLoc >= 0) gl::Uniform1i(hLoc, 4);
    }
    void bind() const {
        const auto& sky = scene.sky;
        gl::Uniform3f(sun, sky.sun.x, sky.sun.y, sky.sun.z);
        gl::Uniform1f(direct, sky.direct);
        gl::Uniform3f(tint, sky.tint.x, sky.tint.y, sky.tint.z);
        gl::Uniform4f(air, sky.horizon.x, sky.horizon.y, sky.horizon.z, sky.haze);
        gl::Uniform1i(ao, scene.occlusion != 0);
        gl::Uniform2f(aoSnap, scene.aoX, scene.aoZ);
        if (worldEye >= 0) gl::Uniform3f(worldEye, scene.eye.x, scene.eye.y, scene.eye.z);
        if (terrainDetail >= 0) {
            float detailStrength = (!scene.thermal && g_cfg.terrainDetail) ? (scene.night ? .38f : 1.f) : 0.f;
            gl::Uniform4f(terrainDetail, detailStrength, scene.meanWorldY, scene.worldDesert ? 1.f : 0.f,
                          scene.reliefSpanY);
        }
        if (terrainHeightInfo >= 0) {
            if (scene.heightTex) {
                gl::ActiveTexture(GL_TEXTURE4);
                glBindTexture(GL_TEXTURE_2D, scene.heightTex);
                gl::ActiveTexture(GL_TEXTURE0);
                gl::Uniform4f(terrainHeightInfo, scene.heightOrgX, scene.heightOrgZ, 750.f, 1.f);
            } else {
                gl::Uniform4f(terrainHeightInfo, 0.f, 0.f, 750.f, 0.f);
            }
        }
        gl::Uniform1i(daylight, scene.daylight);
        gl::Uniform1i(shadows, scene.shadow && scene.closeShadow);
        gl::Uniform2f(snap, scene.snapX, scene.snapZ);
        gl::Uniform2f(closeSnap, scene.closeSnapX, scene.closeSnapZ);
        gl::Uniform1i(count, scene.count);
        for (int i = 0; i < scene.count; ++i) {
            auto& a = scene.lights[i];
            gl::Uniform4f(lamps[i], a.offset.x, a.offset.y, a.offset.z, a.inverseRadius2);
            gl::Uniform1f(power[i], a.intensity);
        }
    }
};
} // namespace m1::lighting3d
