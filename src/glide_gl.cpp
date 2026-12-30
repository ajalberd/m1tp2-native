#include "glide_gl.h"
#include "foliage_3d.h"
#include "world_dynamic.h"
#include "world_lighting.h"
#include "thermal_tis.h"
#include "video_sdl.h"
#include "heap_guard.h"
#include "gl_loader.h"
#include "common.h"
#include "patch.h"
#include "diagnostics.h"
#include "radio_chatter.h"
#include "proving_grounds.h"
#include "campaign_coop.h"
#include "bunker.h"
#include "dust.h"
#include "impacts.h"
#include "combat_ai.h"
#include "combat_ai.h"
#include "hit_feedback.h"
#include "realistic_sight.h"
#include "spatial_audio.h"
#include <windows.h>
#include <SDL3/SDL_opengl.h>
#include <unordered_map>
#include <vector>
#include <cstring>
#include <cmath>
#include <algorithm>

namespace m1 {

namespace {

using FxU8    = uint8_t;
using FxU16   = uint16_t;
using FxU32   = uint32_t;
using FxI32   = int32_t;
using FxBool  = int32_t;
using GrColor = uint32_t;

struct GrTmuVertex {
    float sow;
    float tow;
    float oow;
};

struct GrVertex {
    float x, y, z;
    float r, g, b;
    float ooz;
    float a;
    float oow;
    GrTmuVertex tmuvtx[2];
};

struct GrTexInfo {
    int32_t smallLod;
    int32_t largeLod;
    int32_t aspectRatio;
    int32_t format;
    void*   data;
};

struct GrLfbInfo {
    int32_t  size;
    void*    lfbPtr;
    uint32_t strideInBytes;
    int32_t  writeMode;
    int32_t  origin;
};

// Exact Glide 2.43 enums
constexpr int32_t GR_COMBINE_FUNCTION_ZERO                  = 0;
constexpr int32_t GR_COMBINE_FUNCTION_LOCAL                 = 1;
constexpr int32_t GR_COMBINE_FUNCTION_LOCAL_ALPHA           = 2;
constexpr int32_t GR_COMBINE_FUNCTION_SCALE_OTHER           = 3;
constexpr int32_t GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL = 4;

constexpr int32_t GR_COMBINE_FACTOR_ZERO                    = 0;
constexpr int32_t GR_COMBINE_FACTOR_LOCAL                   = 1;
constexpr int32_t GR_COMBINE_FACTOR_OTHER_ALPHA             = 2;
constexpr int32_t GR_COMBINE_FACTOR_LOCAL_ALPHA             = 3;
constexpr int32_t GR_COMBINE_FACTOR_TEXTURE_ALPHA           = 4;
constexpr int32_t GR_COMBINE_FACTOR_ONE                     = 8;

constexpr int32_t GR_COMBINE_LOCAL_ITERATED                 = 0;
constexpr int32_t GR_COMBINE_LOCAL_CONSTANT                 = 1;

constexpr int32_t GR_COMBINE_OTHER_ITERATED                 = 0;
constexpr int32_t GR_COMBINE_OTHER_TEXTURE                  = 1;
constexpr int32_t GR_COMBINE_OTHER_CONSTANT                 = 2;

constexpr int32_t GR_FOG_DISABLE                            = 0;
constexpr int32_t GR_LFB_WRITE_ONLY                         = 1;
constexpr int32_t GR_LFBWRITEMODE_565                       = 0;

// ---- OpenGL 3.3 Native Glide Resources ----
GLuint g_glideProg = 0;
GLuint g_glideVao  = 0;
GLuint g_glideVbo  = 0;
GLuint g_lfbProg   = 0;
GLuint g_sightProg = 0;
GLint  g_uSightCenter = -1, g_uSightRadius = -1, g_uSightEye = -1, g_uSightShade = -1, g_uSightSoft = -1;
GLuint g_lfbTex    = 0;

// M1IP / M1A2 TIS thermal post-process resolve FBO & shader
GLuint g_tisProg   = 0;
GLuint g_gogglesProg = 0;
GLuint g_postFbo   = 0;
GLuint g_postTex   = 0;
int    g_postW     = 0;
int    g_postH     = 0;
GLint  g_uTisSceneTex   = -1;
GLint  g_uTisUvMin      = -1;
GLint  g_uTisUvSize     = -1;
GLint  g_uTisTexelSize  = -1;
GLint  g_uTisViewPx     = -1;
GLint  g_uTisTimeSec    = -1;
GLint  g_uTisShotAgeSec = -1;
GLint  g_uTisOcular     = -1;
GLint  g_uTisBlackHot   = -1;
GLint  g_uTisRows       = -1;
float  g_tisRowsOverride = 0.0f; // tests only
int32_t g_lastPlayerShotTick = -1000000;

GLuint g_msaaFbo = 0;
GLuint g_msaaRbo = 0;
GLuint g_msaaDepth = 0;
int    g_msaaW   = 0;
int    g_msaaH   = 0;
int    g_msaaCur = 0;
bool   g_fboDirty = true;

GLint g_uMode        = -1; // 0=const, 1=iterated, 2=tex*iterated, 3=tex, 4=tex*const, 5=black, 6/7/8=gas/trail/core
GLint g_uConstColor  = -1;
GLint g_uChromakeyEn = -1;
GLint g_uBlendEn     = -1;
GLint g_uFogEn       = -1;
GLint g_uFogColor    = -1;
GLint g_uFogNear     = -1;
GLint g_uFogFar      = -1;
GLint g_uGamma       = -1;
GLint g_uTex         = -1;
GLint g_uThermalSmokeBoost = -1;
GLint g_uGroundDecal = -1;
GLint g_uLfbTex      = -1;
GLint g_uWorldLighting = -1, g_uRayMatrix = -1;
lighting3d::Uniforms worldLighting;

// Exact Glide pipeline state
int32_t  g_ccFunc   = GR_COMBINE_FUNCTION_LOCAL;
int32_t  g_ccFactor = GR_COMBINE_FACTOR_ZERO;
int32_t  g_ccLocal  = GR_COMBINE_LOCAL_CONSTANT;
int32_t  g_ccOther  = GR_COMBINE_OTHER_CONSTANT;
int32_t  g_ccInvert = 0;

uint32_t g_constColorARGB = 0xFFFFFFFFu;
bool     g_chromakeyEn = false;
uint32_t g_chromakeyARGB = 0;
bool     g_fogEn = false;
uint32_t g_fogColorARGB = 0;
float    g_fogNear = 32.0f;
float    g_fogFar  = 98304.0f;
float    g_gameGamma = 1.0f;
bool     g_gameTexLinear = true;
bool     g_texClampS = false; // 0 = WRAP (GL_REPEAT) by default in M1TP2!
bool     g_texClampT = false;
bool     g_blendEn   = false;
uint32_t g_curTexAddr = 0xFFFFFFFFu;
float    g_curTexMaxS = 256.0f;
float    g_curTexMaxT = 256.0f;

uint32_t g_palRGBA[256] = {};

struct TexSlot {
    GLuint glTex = 0;
    bool roadPending = false;
    int    width = 0;
    int    height = 0;
    float  maxS = 256.0f;
    float  maxT = 256.0f;
    GLint  cachedMinF = 0;
    GLint  cachedMagF = 0;
    GLint  cachedWrapS = 0;
    GLint  cachedWrapT = 0;
    float  cachedAniso = 0.0f;
    std::vector<uint8_t> rawIdx;
};
std::unordered_map<uint32_t, TexSlot> g_texCache;
std::vector<uint32_t> g_texExpandScratch;
// A Glide address can be reused while its previous texture still has queued roads.
std::unordered_map<GLuint, TexSlot> g_retiredRoadTextures;

constexpr int LFB_W = 640;
constexpr int LFB_H = 480;
uint16_t g_lfb565[LFB_W * LFB_H] = {};
uint32_t g_lfbRGBA[LFB_W * LFB_H] = {};
uint16_t g_lfbSentinel = 0x0001;
bool     g_lfbWrittenThisFrame = false;
bool     g_lfbHasPixels = false;
bool     g_lfbLockWritePending = false;
bool     g_glideOpen = false;
bool     g_glInited  = false;

int g_frameDrawCalls = 0;
int g_frameTris      = 0;

struct GLVert {
    float x, y;
    float r, g, b, a;
    float u, v;
    float w;
};
std::vector<GLVert> g_batchVerts;
constexpr size_t    kMaxBatchVerts = 12288;

static void FlushTriBatch();

static const char* kGlideVS = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aCol;
layout(location = 2) in vec2 aUV;
layout(location = 3) in float aW;

out vec4  vCol;
out vec2  vUV;
out float vW;
out vec3 worldDelta;
uniform mat3 rayMatrix;

void main() {
    worldDelta=(rayMatrix*vec3(aPos,1.))*(aW/32.);
    vCol = aCol;
    vUV  = aUV;
    vW   = aW;
    float w = clamp(aW, 0.001, 524287.0);
    gl_Position = vec4(aPos * w, 0.0, w);
}
)GLSL";

static const char* kGlideFS = R"GLSL(
in vec3 worldDelta;
uniform bool worldLightingOn;
in vec4  vCol;
in vec2  vUV;
in float vW;

uniform int       uMode;
uniform vec4      uConstColor;
uniform int       uChromakeyEn;
uniform int       uBlendEn;
uniform int       uFogEn;
uniform vec3      uFogColor;
uniform float     uFogNear;
uniform float     uFogFar;
uniform float     uGamma;
uniform sampler2D uTex;
uniform int       uThermalSmokeBoost;
const float roadTolerance = 0.04; // metres
uniform int       uGroundDecal; // stock ground decal (roads, craters): lit like the terrain even when blended

out vec4 FragColor;

void main() {
    vec3 rgb;
    float alpha = (uBlendEn != 0) ? vCol.a : 1.0;

    if (uMode == 0) {
        rgb = uConstColor.rgb;
    } else if (uMode == 1) {
        rgb = vCol.rgb;
    } else if (uMode == 6) {
        // A soft, uneven cloud of propellant gas, rendered before the hot core.
        vec2 q = vUV + .075*sin(vUV.yx*7. + vUV.xy*3.);
        alpha *= 1. - smoothstep(.02, .84, dot(q,q));
        rgb = vCol.rgb;
    } else if (uMode == 7) {
        float t = .5+.5*vUV.x;
        alpha *= t*(1.-smoothstep(0., .25+.75*t, abs(vUV.y)));
        rgb = mix(vCol.rgb, uConstColor.rgb, .35*t*(1.-abs(vUV.y)));
    } else if (uMode == 8) {
        float r2 = dot(vUV,vUV);
        alpha *= (1.-smoothstep(.02,.18,r2))*.65 + .35*(1.-smoothstep(0.,1.,r2));
        rgb = mix(vCol.rgb, uConstColor.rgb, 1.-smoothstep(.012,.085,r2));
    } else if (uMode == 9) {
        // Stock explosion frame. A negative tint asks for a heat image, darker for hotter below -1.
        vec4 texel = texture(uTex, vUV);
        if (texel.a < .3) discard;
        rgb = texel.rgb / texel.a;
        if (vCol.r < 0.) {
            float heat = clamp(.28 + 1.1*dot(rgb, vec3(.5,.4,.1)), 0., 1.);
            rgb = vec3(vCol.r < -1. ? 1. - heat : heat);
        } else rgb *= mix(vCol.rgb, vec3(1.), smoothstep(.45, .8, rgb.r - .6*rgb.b)); // fire makes its own light
    } else if (uMode == 5) {
        rgb = vec3(0.0);
    } else {
        vec4 texel = texture(uTex, vUV);
        if (uChromakeyEn != 0 && texel.a < 0.5) {
            discard;
        }
        if (uMode == 2) {
            rgb = texel.rgb * vCol.rgb;
        } else if (uMode == 4) {
            rgb = texel.rgb * uConstColor.rgb;
        } else {
            // uMode == 3: GR_COMBINE_FUNCTION_SCALE_OTHER with GR_COMBINE_FACTOR_ONE (pure texture!)
            rgb = texel.rgb;
        }
    }

    if (worldLightingOn && (uBlendEn == 0 || uGroundDecal != 0) && uMode != 5) {
        vec3 n=cross(dFdx(worldDelta),dFdy(worldDelta));
        n*=inversesqrt(max(dot(n,n),1e-18));
        if(dot(n,worldDelta)>0.) n=-n;
        n=smoothGroundNormal(worldDelta,n);
        rgb=haze(illuminate(rgb,worldDelta,n,true),worldDelta);
    }
    if (uFogEn != 0 && uFogFar > uFogNear) {
        float f = clamp((vW - uFogNear) / (uFogFar - uFogNear), 0.0, 1.0);
        if (uMode >= 6) alpha *= 1. - f;
        else rgb = mix(rgb, uFogColor, f);
    }

    if (uGamma > 0.05 && abs(uGamma - 1.0) > 0.01) {
        rgb = pow(max(rgb, vec3(0.0)), vec3(1.0 / uGamma));
    }

    if (uThermalSmokeBoost != 0 && uBlendEn != 0 && uMode < 6) {
        // In TIS thermal view, smoke/dust gently warms and partially veils sightlines
        // without turning faint haze or smoke clouds into an opaque white-out wall.
        float sl = dot(rgb, vec3(0.299, 0.587, 0.114));
        float hotMask = smoothstep(0.16, 0.50, sl);
        // Smoke that has cooled lets heat through. It used to keep its full cover until the sprite
        // was removed, so a tank behind it went from dim to bright in one frame.
        alpha = clamp(alpha * mix(1.0, 1.12, hotMask), 0.0, 0.78);
        alpha *= smoothstep(0.03, 0.34, sl);
        rgb = mix(rgb, vec3(0.76), 0.14 * hotMask);
    }

    // Compare road ribbons against the completed opaque surface. The game rounds camera space to
    // 1/32 m, so a road and the ground under it differ by a few centimetres in height, and by
    // far more along a flat line of sight. Without this allowance whole pieces of road blink.
    float depthW = vW;
    if (uGroundDecal == 2) {
        vec3 plane = cross(dFdx(worldDelta), dFdy(worldDelta));
        plane *= inversesqrt(max(dot(plane, plane), 1e-18));
        float height = max(abs(dot(plane, worldDelta)), 0.01); // of the eye above the road surface
        depthW -= vW * clamp(roadTolerance / height, 0.001, 0.08);
    }
    gl_FragDepth = log2(1.0 + clamp(depthW, 0.25, 524287.0)) / 19.0;
    FragColor = vec4(rgb, alpha);
}
)GLSL";

static const char* kLfbVS = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
out vec2 vUV;
void main() {
    vUV = aUV;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

static const char* kLfbFS = R"GLSL(
#version 330 core
in vec2 vUV;
uniform sampler2D uLfbTex;
out vec4 FragColor;
void main() {
    vec4 c = texture(uLfbTex, vUV);
    if (c.a < 0.5) discard;
    FragColor = c;
}
)GLSL";

// Realistic gunner's sight eyepiece (premultiplied: blend ONE, ONE_MINUS_SRC_ALPHA): black beyond a
// slightly soft field stop, a faint eyecup rim, lens vignette, and exit-pupil shading when the eye is
// off-axis (the image darkens from the side away from the eye).
static const char* kSightFS = R"GLSL(
#version 330 core
uniform vec2  uCenter;  // window px
uniform float uRadius;  // window px
uniform float uSoft;    // width of a soft edge, share of the radius. 0: the sharp field stop of the gunner's sight
uniform vec2  uEye;     // eye offset, window px (GL y up)
uniform float uShade;   // 0..1
out vec4 FragColor;
void main() {
    vec2 p = gl_FragCoord.xy - uCenter;
    float d = length(p) / uRadius;
    float soft = max(max(2.0 / uRadius, 0.006), uSoft);
    float inside = 1.0 - smoothstep(1.0 - soft, 1.0, d);
    float vig = uSoft > 0.0 ? 1.0 : 1.0 - 0.42 * smoothstep(0.62, 1.0, d);
    float pupil = length(p + uEye * 1.6) / uRadius;
    float dark = uShade * smoothstep(0.35, 1.05, pupil);
    float bright = inside * vig * (1.0 - dark);
    float rim = (1.0 - inside) * exp(-pow((d - 1.035) / 0.022, 2.0)) * (uSoft > 0.0 ? 0.0 : 0.07);
    FragColor = vec4(vec3(rim) * vec3(1.0, 0.95, 0.85), 1.0 - bright);
}
)GLSL";

// The commander's night vision goggles. The game's own version only paints the picture in flat greens: here the tube
// gives it depth, glows around lights, and adds its grain.
static const char* kGogglesFS = R"GLSL(
#version 330 core
in vec2 vUV;
uniform sampler2D uSceneTex;
uniform vec2  uUvSize;
uniform vec2  uViewPx;
uniform float uTimeSec;
uniform float uGain; // the tube turns itself down when the sky is still light
out vec4 FragColor;
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float light(vec2 at) { // fires and tracers keep their own colours in the game's picture
    vec3 c = texture(uSceneTex, clamp(at, vec2(0.001), vec2(0.999)) * uUvSize).rgb;
    return max(c.r, c.g);
}
void main() {
    float unit = 1.0 / 480.0; // one line of the original screen
    vec2 px = vec2(unit * uViewPx.y / uViewPx.x, unit);
    float v = 0.6 * light(vUV) + 0.1 * (light(vUV + px * vec2(0.6, 0.0)) + light(vUV - px * vec2(0.6, 0.0)) +
                                         light(vUV + px * vec2(0.0, 0.6)) + light(vUV - px * vec2(0.0, 0.6)));
    float glow = 0.0;
    for (int i = 0; i < 24; ++i) {
        float a = float(i) * 2.39996, r = 1.5 + 17.0 * sqrt(float(i) / 24.0) * float(i) / 24.0;
        glow += max(0.0, light(vUV + px * r * vec2(cos(a), sin(a))) * uGain - 0.72) * (1.0 - 0.7 * float(i) / 24.0);
    }
    // The sky is two to three times as bright as the ground. The tube holds the sky back and lifts the ground, or
    // the ground and everything on it would sink into black.
    float s = pow(v, 1.7);
    float tone = 0.02 + 0.62 * s / (s + 0.32) + 2.2 * max(0.0, v * uGain - 0.68) + 0.16 * glow;
    vec2 cell = floor(vUV * uViewPx / max(1.0, uViewPx.y / 620.0));
    float n = hash12(cell + fract(uTimeSec * 7.13) * 431.0) + hash12(cell.yx + fract(uTimeSec * 5.31) * 733.0) - 1.0;
    tone += n * uGain * (0.032 + 0.045 * sqrt(max(tone, 0.0)));
    tone += step(0.9994, hash12(cell + fract(uTimeSec * 3.7) * 997.0)) * 0.35;
    vec2 p = (vUV - 0.5) * vec2(min(uViewPx.x / uViewPx.y, 1.78), 1.0); // an ultrawide screen keeps its sides
    tone *= 1.0 - 0.65 * smoothstep(0.42, 1.0, length(p * vec2(0.78, 1.0)));
    tone = max(tone, 0.0);
    vec3 col = mix(vec3(0.010, 0.040, 0.014), vec3(0.30, 0.95, 0.38), smoothstep(0.0, 0.85, tone));
    FragColor = vec4(mix(col, vec3(0.86, 1.0, 0.84), smoothstep(0.75, 1.5, tone)), 1.0);
}
)GLSL";

static void UploadExpandedTexture(TexSlot& slot) {
    if (!slot.glTex || slot.rawIdx.empty() || slot.width <= 0 || slot.height <= 0) return;
    if (slot.roadPending) {
        g_retiredRoadTextures[slot.glTex].glTex = slot.glTex;
        glGenTextures(1, &slot.glTex);
        slot.cachedMinF = slot.cachedMagF = slot.cachedWrapS = slot.cachedWrapT = 0;
        slot.cachedAniso = 0;
        slot.roadPending = false;
    }
    int w = slot.width;
    int h = slot.height;
    size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (g_texExpandScratch.size() < n) g_texExpandScratch.resize(n);

    // Some stock 1998 textures (pics/vpics bush_2.pcx) mistakenly store their chromakey background
    // as palette index 1 instead of 0 (dpics\bush_2.pcx uses 0 for the exact same 71.8% mask).
    uint8_t keyIdx = 0;
    if (w > 1 && h > 1 && w <= 256 && h <= 256 &&
        slot.rawIdx[0] == 1 && slot.rawIdx[w - 1] == 1 &&
        slot.rawIdx[size_t(h - 1) * w] == 1 && slot.rawIdx[n - 1] == 1) {
        bool hasZero = false;
        size_t borderOne = 0, borderTotal = 0;
        for (size_t i = 0; i < n; ++i) {
            if (slot.rawIdx[i] == 0) { hasZero = true; break; }
        }
        if (!hasZero) {
            for (int x = 0; x < w; ++x) {
                borderOne += (slot.rawIdx[x] == 1) + (slot.rawIdx[size_t(h - 1) * w + x] == 1);
                borderTotal += 2;
            }
            if (borderOne * 10 >= borderTotal * 9) keyIdx = 1;
        }
    }

    for (size_t i = 0; i < n; ++i) {
        uint8_t idx = slot.rawIdx[i];
        uint32_t c = g_palRGBA[idx];
        g_texExpandScratch[i] = (idx == keyIdx) ? (c & 0x00FFFFFFu) : (c | 0xFF000000u);
    }
    // Bleed neighbor RGB into transparent texels so mipmaps & AF never create dark fringes
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = static_cast<size_t>(y) * w + x;
            if (slot.rawIdx[i] != keyIdx) continue;
            int sr = 0, sg = 0, sb = 0, cnt = 0;
            const int dx[4] = {-1, 1, 0, 0};
            const int dy[4] = { 0, 0,-1, 1};
            for (int d = 0; d < 4; ++d) {
                int nx = x + dx[d], ny = y + dy[d];
                if (nx >= 0 && nx < w && ny >= 0 && ny < h) {
                    uint8_t nidx = slot.rawIdx[static_cast<size_t>(ny) * w + nx];
                    if (nidx != keyIdx) {
                        uint32_t nc = g_palRGBA[nidx];
                        sr += (nc & 0xFF);
                        sg += ((nc >> 8) & 0xFF);
                        sb += ((nc >> 16) & 0xFF);
                        cnt++;
                    }
                }
            }
            if (cnt > 0) {
                g_texExpandScratch[i] = (uint32_t(sb / cnt) << 16) | (uint32_t(sg / cnt) << 8) | uint32_t(sr / cnt);
            }
        }
    }

    glBindTexture(GL_TEXTURE_2D, slot.glTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_texExpandScratch.data());
    gl::GenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void EnsureMsaaFbo() {
    int winW, winH;
    VideoGetWindowSize(winW, winH);
    int targetW = std::max(640, winW);
    int targetH = std::max(480, winH);
    int wantSamples = std::clamp(g_cfg.msaaSamples, 0, g_stats.maxMsaa);

    if (!g_fboDirty && g_msaaW == targetW && g_msaaH == targetH && g_msaaCur == wantSamples) {
        return;
    }
    g_fboDirty = false;

    if (g_msaaDepth) { gl::DeleteRenderbuffers(1, &g_msaaDepth); g_msaaDepth = 0; }
    if (g_msaaFbo) { gl::DeleteFramebuffers(1, &g_msaaFbo); g_msaaFbo = 0; }
    if (g_msaaRbo) { gl::DeleteRenderbuffers(1, &g_msaaRbo); g_msaaRbo = 0; }

    g_msaaW = targetW;
    g_msaaH = targetH;
    g_msaaCur = 0;

    if (wantSamples >= 2) {
        gl::GenFramebuffers(1, &g_msaaFbo);
        gl::BindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
        gl::GenRenderbuffers(1, &g_msaaRbo);
        gl::BindRenderbuffer(GL_RENDERBUFFER, g_msaaRbo);
        gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, wantSamples, GL_RGBA8, targetW, targetH);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_msaaRbo);
        gl::GenRenderbuffers(1, &g_msaaDepth);
        gl::BindRenderbuffer(GL_RENDERBUFFER, g_msaaDepth);
        gl::RenderbufferStorageMultisample(GL_RENDERBUFFER, wantSamples, GL_DEPTH_COMPONENT24, targetW, targetH);
        gl::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_msaaDepth);
        if (gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
            g_msaaCur = wantSamples;
            LogPrintf("[GLIDE-GL] MSAA FBO ready: %dx%d @ %dx MSAA (zero-realloc dynamic viewport)\n",
                      targetW, targetH, g_msaaCur);
        } else {
            gl::DeleteRenderbuffers(1, &g_msaaDepth); g_msaaDepth = 0;
            LogPrintf("[GLIDE-GL] MSAA FBO incomplete, falling back to 0x MSAA\n");
            gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            gl::DeleteFramebuffers(1, &g_msaaFbo); g_msaaFbo = 0;
            gl::DeleteRenderbuffers(1, &g_msaaRbo); g_msaaRbo = 0;
        }
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    int vx, vy, vw, vh;
    VideoGetViewport(true, vx, vy, vw, vh);
    g_stats.renderW    = vw;
    g_stats.renderH    = vh;
    g_stats.activeMsaa = g_msaaCur;
}

static void EnsureGlideGLInit() {
    if (g_glInited) return;
    g_glInited = true;

    // Seed palette from M1TP2's current 0x518150 RGB palette if already populated
    const uint8_t* p768 = &mem<uint8_t>(addr::g_Palette768);
    for (int i = 0; i < 256; ++i) {
        g_palRGBA[i] = 0xFF000000u |
                       (uint32_t(p768[i * 3 + 2]) << 16) |
                       (uint32_t(p768[i * 3 + 1]) << 8)  |
                        uint32_t(p768[i * 3 + 0]);
    }

    std::string fs = std::string("#version 330 core\n") + lighting3d::sunGLSL + lighting3d::surfaceGLSL + kGlideFS;
    g_glideProg     = gl::BuildProgram(kGlideVS, fs.c_str(), "Glide3D_RGBA8");
    worldLighting.init(g_glideProg);
    g_uWorldLighting = gl::GetUniformLocation(g_glideProg, "worldLightingOn");
    g_uRayMatrix = gl::GetUniformLocation(g_glideProg, "rayMatrix");
    g_uMode         = gl::GetUniformLocation(g_glideProg, "uMode");
    g_uConstColor   = gl::GetUniformLocation(g_glideProg, "uConstColor");
    g_uChromakeyEn  = gl::GetUniformLocation(g_glideProg, "uChromakeyEn");
    g_uBlendEn      = gl::GetUniformLocation(g_glideProg, "uBlendEn");
    g_uFogEn        = gl::GetUniformLocation(g_glideProg, "uFogEn");
    g_uFogColor     = gl::GetUniformLocation(g_glideProg, "uFogColor");
    g_uFogNear      = gl::GetUniformLocation(g_glideProg, "uFogNear");
    g_uFogFar       = gl::GetUniformLocation(g_glideProg, "uFogFar");
    g_uGamma        = gl::GetUniformLocation(g_glideProg, "uGamma");
    g_uTex          = gl::GetUniformLocation(g_glideProg, "uTex");
    g_uThermalSmokeBoost = gl::GetUniformLocation(g_glideProg, "uThermalSmokeBoost");
    g_uGroundDecal = gl::GetUniformLocation(g_glideProg, "uGroundDecal");

    gl::GenVertexArrays(1, &g_glideVao);
    gl::BindVertexArray(g_glideVao);
    gl::GenBuffers(1, &g_glideVbo);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_glideVbo);
    gl::BufferData(GL_ARRAY_BUFFER, 4096 * sizeof(GLVert), nullptr, GL_STREAM_DRAW);
    gl::EnableVertexAttribArray(0);
    gl::VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GLVert), (void*)offsetof(GLVert, x));
    gl::EnableVertexAttribArray(1);
    gl::VertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(GLVert), (void*)offsetof(GLVert, r));
    gl::EnableVertexAttribArray(2);
    gl::VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GLVert), (void*)offsetof(GLVert, u));
    gl::EnableVertexAttribArray(3);
    gl::VertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(GLVert), (void*)offsetof(GLVert, w));
    gl::BindVertexArray(0);

    g_lfbProg = gl::BuildProgram(kLfbVS, kLfbFS, "GlideLFB");
    g_uLfbTex = gl::GetUniformLocation(g_lfbProg, "uLfbTex");

    g_sightProg    = gl::BuildProgram(tis::kTisVS, kSightFS, "RealisticSight");
    g_uSightCenter = gl::GetUniformLocation(g_sightProg, "uCenter");
    g_uSightRadius = gl::GetUniformLocation(g_sightProg, "uRadius");
    g_uSightEye    = gl::GetUniformLocation(g_sightProg, "uEye");
    g_uSightSoft = gl::GetUniformLocation(g_sightProg, "uSoft");
    g_uSightShade  = gl::GetUniformLocation(g_sightProg, "uShade");

    g_gogglesProg = gl::BuildProgram(tis::kTisVS, kGogglesFS, "Goggles");
    g_tisProg        = gl::BuildProgram(tis::kTisVS, tis::kTisFS, "ThermalTIS");
    g_uTisSceneTex   = gl::GetUniformLocation(g_tisProg, "uSceneTex");
    g_uTisUvMin      = gl::GetUniformLocation(g_tisProg, "uUvMin");
    g_uTisUvSize     = gl::GetUniformLocation(g_tisProg, "uUvSize");
    g_uTisTexelSize  = gl::GetUniformLocation(g_tisProg, "uTexelSize");
    g_uTisViewPx     = gl::GetUniformLocation(g_tisProg, "uViewPx");
    g_uTisTimeSec    = gl::GetUniformLocation(g_tisProg, "uTimeSec");
    g_uTisShotAgeSec = gl::GetUniformLocation(g_tisProg, "uShotAgeSec");
    g_uTisOcular     = gl::GetUniformLocation(g_tisProg, "uOcularStrength");
    g_uTisBlackHot   = gl::GetUniformLocation(g_tisProg, "uBlackHot");
    g_uTisRows       = gl::GetUniformLocation(g_tisProg, "uDetectorRows");

    glGenTextures(1, &g_lfbTex);
    glBindTexture(GL_TEXTURE_2D, g_lfbTex);
    GLint lf = g_cfg.linearFilterLfb ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lf);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lf);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    FoliageInit();
    WorldInfraInit();
    g_batchVerts.reserve(4096);
    g_fboDirty = true;
    LogPrintf("[GLIDE-GL] OpenGL 3.3 HD Glide renderer initialized (batched draw + exact combiner + RGBA8 mipmaps + AF + MSAA)\n");
}

static uint16_t PickUnusedLfbSentinel() {
    const uint16_t* lut = reinterpret_cast<const uint16_t*>(addr::g_GlideLut565);
    bool used[65536] = {};
    used[0x0000] = true;
    used[0xFFFF] = true;
    for (int i = 0; i < 256; ++i) used[lut[i]] = true;
    for (uint32_t c : { 0xF81Eu, 0xF81Du, 0x0001u, 0x0821u, 0xF01Fu }) {
        if (!used[c]) return static_cast<uint16_t>(c);
    }
    for (uint32_t c = 1; c < 65535; ++c) {
        if (!used[c]) return static_cast<uint16_t>(c);
    }
    return 0x0001;
}

static void ClearLfbOverlay() {
    g_lfbSentinel = PickUnusedLfbSentinel();
    std::fill_n(g_lfb565, LFB_W * LFB_H, g_lfbSentinel);
    g_lfbWrittenThisFrame = false;
    g_lfbHasPixels = false;
    g_lfbLockWritePending = false;
}

static bool CheckLfbHasPixels(bool clearPending) {
    if (!g_lfbHasPixels && g_lfbLockWritePending) {
        const uint16_t sentinel = g_lfbSentinel;
        for (int i = 0; i < LFB_W * LFB_H; ++i) {
            if (g_lfb565[i] != sentinel) {
                g_lfbHasPixels = true;
                break;
            }
        }
    }
    if (clearPending) {
        g_lfbLockWritePending = false;
    }
    return g_lfbHasPixels;
}

static int ResolveColorCombineMode();

static uint16_t ResolveCurrentGlideColor565(const GrVertex& v) {
    uint32_t r8 = 255, g8 = 255, b8 = 255;
    int mode = ResolveColorCombineMode();
    if (mode == 1) {
        r8 = std::isfinite(v.r) ? static_cast<uint32_t>(std::clamp(std::lround(v.r), 0L, 255L)) : 255u;
        g8 = std::isfinite(v.g) ? static_cast<uint32_t>(std::clamp(std::lround(v.g), 0L, 255L)) : 255u;
        b8 = std::isfinite(v.b) ? static_cast<uint32_t>(std::clamp(std::lround(v.b), 0L, 255L)) : 255u;
    } else if (mode == 5) {
        r8 = g8 = b8 = 0u;
    } else {
        r8 = (g_constColorARGB >> 16) & 0xFFu;
        g8 = (g_constColorARGB >> 8)  & 0xFFu;
        b8 =  g_constColorARGB        & 0xFFu;
    }
    uint16_t c565 = static_cast<uint16_t>(((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
    if (c565 == g_lfbSentinel) {
        c565 ^= 0x0001u;
    }
    return c565;
}

static inline void PutLfbPixel(int x, int y, uint16_t c565) {
    if (x >= 0 && x < LFB_W && y >= 0 && y < LFB_H) {
        g_lfb565[y * LFB_W + x] = c565;
    }
}

static void RasterizeLfbLine(float fx0, float fy0, float fx1, float fy1, uint16_t c565) {
    if (!std::isfinite(fx0) || !std::isfinite(fy0) || !std::isfinite(fx1) || !std::isfinite(fy1)) return;

    // Cohen-Sutherland clip to [0, LFB_W - 1] x [0, LFB_H - 1]
    constexpr float kMinX = 0.0f, kMaxX = float(LFB_W - 1);
    constexpr float kMinY = 0.0f, kMaxY = float(LFB_H - 1);
    auto outCode = [](float x, float y) -> int {
        int code = 0;
        if (x < kMinX)      code |= 1;
        else if (x > kMaxX) code |= 2;
        if (y < kMinY)      code |= 4;
        else if (y > kMaxY) code |= 8;
        return code;
    };

    int c0 = outCode(fx0, fy0);
    int c1 = outCode(fx1, fy1);
    while (true) {
        if ((c0 | c1) == 0) break;
        if ((c0 & c1) != 0) return;
        int cOut = c0 ? c0 : c1;
        float x = 0.0f, y = 0.0f;
        float dx = fx1 - fx0;
        float dy = fy1 - fy0;
        if (cOut & 8) {
            x = (std::fabs(dy) > 1e-6f) ? (fx0 + dx * (kMaxY - fy0) / dy) : fx0;
            y = kMaxY;
        } else if (cOut & 4) {
            x = (std::fabs(dy) > 1e-6f) ? (fx0 + dx * (kMinY - fy0) / dy) : fx0;
            y = kMinY;
        } else if (cOut & 2) {
            y = (std::fabs(dx) > 1e-6f) ? (fy0 + dy * (kMaxX - fx0) / dx) : fy0;
            x = kMaxX;
        } else {
            y = (std::fabs(dx) > 1e-6f) ? (fy0 + dy * (kMinX - fx0) / dx) : fy0;
            x = kMinX;
        }
        if (cOut == c0) {
            fx0 = x; fy0 = y; c0 = outCode(fx0, fy0);
        } else {
            fx1 = x; fy1 = y; c1 = outCode(fx1, fy1);
        }
    }

    int x0 = std::clamp(static_cast<int>(std::lround(fx0)), 0, LFB_W - 1);
    int y0 = std::clamp(static_cast<int>(std::lround(fy0)), 0, LFB_H - 1);
    int x1 = std::clamp(static_cast<int>(std::lround(fx1)), 0, LFB_W - 1);
    int y1 = std::clamp(static_cast<int>(std::lround(fy1)), 0, LFB_H - 1);

    int dx = std::abs(x1 - x0);
    int dy = -std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true) {
        PutLfbPixel(x0, y0, c565);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void UnpackARGB(uint32_t c, float& r, float& g, float& b, float& a) {
    a = ((c >> 24) & 0xFF) / 255.0f;
    r = ((c >> 16) & 0xFF) / 255.0f;
    g = ((c >> 8)  & 0xFF) / 255.0f;
    b = ( c        & 0xFF) / 255.0f;
}

static int ResolveColorCombineMode() {
    if (g_ccFunc == GR_COMBINE_FUNCTION_ZERO) {
        return 5; // black
    }
    if (g_ccFunc == GR_COMBINE_FUNCTION_LOCAL || g_ccFunc == GR_COMBINE_FUNCTION_LOCAL_ALPHA) {
        return (g_ccLocal == GR_COMBINE_LOCAL_CONSTANT) ? 0 : 1;
    }
    if (g_ccFunc == GR_COMBINE_FUNCTION_SCALE_OTHER ||
        g_ccFunc == GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL) {
        if (g_ccFactor == GR_COMBINE_FACTOR_ZERO) {
            return (g_ccFunc == GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL)
                       ? ((g_ccLocal == GR_COMBINE_LOCAL_CONSTANT) ? 0 : 1)
                       : 5;
        }
        if (g_ccOther == GR_COMBINE_OTHER_TEXTURE) {
            // CRITICAL: M1TP2 uses GR_COMBINE_FACTOR_ONE (8) for unlit/fullbright textured polygons!
            if (g_ccFactor == GR_COMBINE_FACTOR_ONE) {
                return 3; // Pure texture RGB!
            }
            if (g_ccFactor == GR_COMBINE_FACTOR_LOCAL) {
                return (g_ccLocal == GR_COMBINE_LOCAL_CONSTANT) ? 4 : 2;
            }
            return 3;
        }
        if (g_ccOther == GR_COMBINE_OTHER_CONSTANT) return 0;
        if (g_ccOther == GR_COMBINE_OTHER_ITERATED) return 1;
    }
    return 3;
}

// The original engine submits in painter order. Keep opaque order intact and
// retain the entire binding state of blended batches until the plant pass ends.
enum class WorldPass { Outside, TerrainOnly, Opaque, Ground, Alpha };
WorldPass g_pass = WorldPass::Outside;
bool g_hooksReady = false;
// True while the stock ground-decal list (roads, craters, scorch marks) is being drawn.
bool g_inGroundDecal = false;
GroundLayer g_groundLayer = GroundLayer::Ordinary;

struct GlideBatchState {
    int mode = ResolveColorCombineMode();
    uint32_t color = g_constColorARGB, tex = g_curTexAddr;
    bool blend = g_blendEn, key = g_chromakeyEn, linear = g_gameTexLinear;
    bool clampS = g_texClampS, clampT = g_texClampT;
    bool groundDecal = g_inGroundDecal;
    bool wire = false; // a thin line of a model, blended with what is behind it
    float lineWidth = 0;
    GroundLayer layer = g_groundLayer;
    GLuint roadTexture = 0;
    FoliageFrame atmosphere;
    GlideBatchState() {
        bool fogActive = g_fogEn && (g_cfg.fogMode != FOG_OFF);
        float fogMult = lighting3d::fogDistanceScale();
        float fr, fg, fb, fa;
        UnpackARGB(g_fogColorARGB, fr, fg, fb, fa);
        atmosphere = {0, g_fogNear * fogMult, fogActive ? g_fogFar * fogMult : 0,
                      fr, fg, fb, g_gameGamma * g_cfg.gamma, g_palRGBA};
    }
};
struct DelayedDraw { GLenum prim; int first, count; GlideBatchState state; };
std::vector<DelayedDraw> g_delayed;
std::vector<GLVert> g_delayedVerts;
std::vector<DelayedDraw> g_groundDraws;
std::vector<GLVert> g_groundVerts;

// Hit jolt for the current world pass (640x480 virtual px, +y = down). Applied as a viewport shift plus a
// slight zoom about the world clip centre so the image moves as one piece and no edge gap opens; the
// sight reticle and HUD are drawn outside the world pass and stay put, as they would in a real optic.
struct WorldJolt { bool on = false; float dx = 0, dy = 0, scale = 1; };
static WorldJolt g_worldJolt;

static void SetGlideViewport(int x, int y, int w, int h) {
    if (!g_worldJolt.on) { glViewport(x, y, w, h); return; }
    int l = std::clamp(mem<int>(addr::g_ClipLeft), 0, 639);
    int r = std::clamp(mem<int>(addr::g_ClipRight), l, 639) + 1;
    int t = std::clamp(mem<int>(addr::g_ClipTop), 0, 479);
    int b = std::clamp(mem<int>(addr::g_ClipBottom), t, 479) + 1;
    float cx = x + (l + r) * .5f * w / 640.f;
    float cy = y + h - (t + b) * .5f * h / 480.f;
    float s = g_worldJolt.scale;
    float nx = cx + (x - cx) * s + g_worldJolt.dx * w / 640.f;
    float ny = cy + (y - cy) * s - g_worldJolt.dy * h / 480.f;
    glViewport(int(std::lround(nx)), int(std::lround(ny)), int(std::lround(w * s)), int(std::lround(h * s)));
}

static void BeginWorldJolt() {
    // Tests: M1TP2_RANGE_MOTION logs the player's tank and the camera in every frame.
    static const bool motion = GetEnvironmentVariableA("M1TP2_RANGE_MOTION", nullptr, 0) != 0;
    if (motion && g_stats.inGlide3D) {
        const auto p = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(addr::FindObjectById)(mem<uint32_t>(addr::g_PlayerVehicleId));
        const auto* c = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
        const int* eye = &mem<int>(addr::g_CameraPosition);
        if (p >= 0x10000 && p < 0x80000000)
            LogPrintf("[MOTION] %.2f %u %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", SDL_GetTicksNS() * 1e-6, mem<uint32_t>(addr::g_GameTicks),
                      mem<int>(addr::g_FrameDelta), mem<int>(p + 0x40), mem<int>(p + 0x44), mem<int>(p + 0x48), mem<int>(p + 0x4c), mem<int>(p + 0x50),
                      mem<int>(p + 0x54), mem<int>(p + 0x58), mem<int>(p + 0x60), mem<int>(p + 0x70), eye[0], eye[1], eye[2], c[2], c[5], c[8]);
    }
    float jx = 0.f, jy = 0.f;
    HitFeedbackGetViewShake(jx, jy);
    BinocularsSway(jx, jy);
    g_worldJolt = WorldJolt{};
    if (std::fabs(jx) < .05f && std::fabs(jy) < .05f) return;
    int l = std::clamp(mem<int>(addr::g_ClipLeft), 0, 639);
    int r = std::clamp(mem<int>(addr::g_ClipRight), l, 639) + 1;
    int t = std::clamp(mem<int>(addr::g_ClipTop), 0, 479);
    int b = std::clamp(mem<int>(addr::g_ClipBottom), t, 479) + 1;
    float halfW = std::max(20.f, (r - l) * .5f), halfH = std::max(20.f, (b - t) * .5f);
    float grow = std::max(std::fabs(jx) / halfW, std::fabs(jy) / halfH) * 1.15f;
    // The picture is larger than the oval. Growing it with every sway of the hands looked like a pulsing zoom.
    if (BinocularsActive()) grow = std::max(0.f, std::max(std::fabs(jx), std::fabs(jy)) - 34.f) / halfH;
    g_worldJolt = WorldJolt{ true, jx, jy, 1.f + std::min(grow, .12f) };
    static const bool measure = GetEnvironmentVariableA("M1TP2_RANGE_SWAY", nullptr, 0) != 0; // tests: how steady the picture is
    if (measure && BinocularsActive()) {
        const auto* c = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
        const SightEye eye = RealisticSightEye();
        LogPrintf("[SWAY] %llu %.2f %.2f %.4f %.3f %.3f %.4f %.4f\n", static_cast<unsigned long long>(SDL_GetTicks()), jx, jy, g_worldJolt.scale,
                  eye.x, eye.y, std::atan2(float(c[2]), float(c[8])) * 1000.f, std::atan2(float(c[5]), std::hypot(float(c[2]), float(c[8]))) * 1000.f);
    }
}

static void BindGlideTargetAndState(const GlideBatchState& st) {
    EnsureMsaaFbo();

    int vx, vy, vw, vh;
    VideoGetViewport(true, vx, vy, vw, vh);
    if (g_msaaFbo && g_msaaCur >= 2) {
        int bw = std::min(vw, g_msaaW);
        int bh = std::min(vh, g_msaaH);
        gl::BindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
        glEnable(GL_MULTISAMPLE);
        SetGlideViewport(0, 0, bw, bh);
    } else {
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        SetGlideViewport(vx, vy, vw, vh);
    }

    if (g_pass == WorldPass::Outside) glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    if (st.blend) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }

    gl::UseProgram(g_glideProg);

    gl::Uniform1i(g_uMode, st.mode);
    gl::Uniform1i(g_uBlendEn, st.blend ? 1 : 0);

    float cr, cg, cb, ca;
    UnpackARGB(st.color, cr, cg, cb, ca);
    gl::Uniform4f(g_uConstColor, cr, cg, cb, 1.0f);
    gl::Uniform1i(g_uChromakeyEn, st.key ? 1 : 0);

    auto& fog = st.atmosphere;
    gl::Uniform1i(g_uFogEn, fog.fogFar > fog.fogNear);
    gl::Uniform3f(g_uFogColor, fog.fogR, fog.fogG, fog.fogB);
    gl::Uniform1f(g_uFogNear, fog.fogNear);
    gl::Uniform1f(g_uFogFar, fog.fogFar);
    gl::Uniform1f(g_uGamma, fog.gamma);
    bool thermalSmoke = g_cfg.realisticThermal && lighting3d::scene.thermal && st.blend && !st.groundDecal && !st.wire;
    gl::Uniform1i(g_uThermalSmokeBoost, thermalSmoke ? 1 : 0);
    gl::Uniform1i(g_uGroundDecal, g_pass == WorldPass::Ground ? 2 : st.groundDecal ? 1 : 0);

    gl::ActiveTexture(GL_TEXTURE0);
    auto it = g_texCache.find(st.tex);
    TexSlot* texture = it != g_texCache.end() ? &it->second : nullptr;
    if (g_pass == WorldPass::Ground && (!texture || texture->glTex != st.roadTexture)) {
        auto saved = g_retiredRoadTextures.find(st.roadTexture);
        texture = saved != g_retiredRoadTextures.end() ? &saved->second : nullptr;
    }
    if (texture && texture->glTex) {
        TexSlot& slot = *texture;
        glBindTexture(GL_TEXTURE_2D, slot.glTex);
        GLint minF = GL_LINEAR_MIPMAP_LINEAR;
        GLint magF = GL_LINEAR;
        switch (g_cfg.texFilter3D) {
            case TEXFILT_TRILINEAR:
                minF = GL_LINEAR_MIPMAP_LINEAR;
                magF = GL_LINEAR;
                break;
            case TEXFILT_BILINEAR:
                minF = GL_LINEAR;
                magF = GL_LINEAR;
                break;
            case TEXFILT_NEAREST:
                minF = GL_NEAREST;
                magF = GL_NEAREST;
                break;
            case TEXFILT_GAME:
            default:
                minF = st.linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST;
                magF = st.linear ? GL_LINEAR : GL_NEAREST;
                break;
        }
        GLint wrapS = st.clampS ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        GLint wrapT = st.clampT ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        if (slot.cachedMinF != minF) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minF);
            slot.cachedMinF = minF;
        }
        if (slot.cachedMagF != magF) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magF);
            slot.cachedMagF = magF;
        }
        if (slot.cachedWrapS != wrapS) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapS);
            slot.cachedWrapS = wrapS;
        }
        if (slot.cachedWrapT != wrapT) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapT);
            slot.cachedWrapT = wrapT;
        }
        if (g_stats.maxAniso > 1) {
            float af = static_cast<float>(std::clamp(g_cfg.anisotropy, 1, g_stats.maxAniso));
            if (slot.cachedAniso != af) {
                glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, af);
                slot.cachedAniso = af;
            }
        }
    } else {
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    if (st.mode == 9) glBindTexture(GL_TEXTURE_2D, BlastTexture());
    gl::Uniform1i(g_uTex, 0);
}

static inline float SafeByteFloat(float val, float fallback) {
    if (!std::isfinite(val)) return fallback;
    return std::clamp(val / 255.0f, 0.0f, 1.0f);
}

static GLVert ConvertVertex(const GrVertex& v) {
    GLVert out;
    out.x = (v.x / 320.0f) - 1.0f;
    out.y = 1.0f - (v.y / 240.0f);
    out.r = SafeByteFloat(v.r, 1.0f);
    out.g = SafeByteFloat(v.g, 1.0f);
    out.b = SafeByteFloat(v.b, 1.0f);
    out.a = SafeByteFloat(v.a, 0.5f);

    float oow = (std::isfinite(v.oow) && v.oow > 1e-7f) ? v.oow : 1.0f;
    float w = 1.0f / oow;
    out.w = w;
    out.u = (std::isfinite(v.tmuvtx[0].sow) ? (v.tmuvtx[0].sow * w) : 0.0f) / g_curTexMaxS;
    out.v = (std::isfinite(v.tmuvtx[0].tow) ? (v.tmuvtx[0].tow * w) : 0.0f) / g_curTexMaxT;
    return out;
}

static void DrawVerts(GLenum prim, const GLVert* verts, int count, const GlideBatchState& state = {}) {
    if (count <= 0) return;
    if ((g_pass == WorldPass::Opaque || g_pass == WorldPass::TerrainOnly) && state.groundDecal &&
        state.layer != GroundLayer::Ordinary) {
        g_groundDraws.push_back({prim, int(g_groundVerts.size()), count, state});
        auto it = g_texCache.find(state.tex);
        if (state.mode >= 2 && state.mode <= 4 && it != g_texCache.end() && it->second.glTex) {
            g_groundDraws.back().state.roadTexture = it->second.glTex;
            it->second.roadPending = true;
        }
        g_groundVerts.insert(g_groundVerts.end(), verts, verts + count);
        return;
    }
    // Keep ordinary terrain overlays and flat ground shadows in stock order.
    bool keepInPainterOrder = !state.wire && (state.groundDecal || state.mode == 0 || state.mode == 5);
    if (g_pass == WorldPass::Opaque && state.blend && !keepInPainterOrder) {
        g_delayed.push_back({prim, int(g_delayedVerts.size()), count, state});
        g_delayedVerts.insert(g_delayedVerts.end(), verts, verts + count);
        return;
    }
    BindGlideTargetAndState(state);
    bool maskDepth = (g_pass == WorldPass::Opaque && state.blend && !state.groundDecal);
    if (maskDepth) glDepthMask(GL_FALSE);
    gl::BindVertexArray(g_glideVao);
    gl::BindBuffer(GL_ARRAY_BUFFER, g_glideVbo);
    // Orphan VBO with glBufferData(GL_STREAM_DRAW) to eliminate GPU pipeline stalls
    gl::BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(count * sizeof(GLVert)), verts, GL_STREAM_DRAW);
    if (state.lineWidth > 0) glLineWidth(state.lineWidth);
    glDrawArrays(prim, 0, count);
    gl::BindVertexArray(0);
    if (maskDepth) glDepthMask(GL_TRUE);
    g_frameDrawCalls++;
    if (prim == GL_TRIANGLES) g_frameTris += count / 3;
}

static void ReplayGroundDecals() {
    if (g_groundDraws.empty()) return;
    static unsigned observed = 0;
    auto previous = g_pass;
    g_pass = WorldPass::Ground;
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    // Preserve submission order inside each class, even at cross-tile junctions.
    for (auto layer : {GroundLayer::MinorRoad, GroundLayer::Highway, GroundLayer::Crater}) {
        for (const auto& cmd : g_groundDraws) {
            if (cmd.state.layer != layer) continue;
            unsigned bit = 1u << unsigned(layer);
            if (!(observed & bit)) {
                observed |= bit;
                LogPrintf("[GLIDE-GL] Deferred %s pass active\n", layer == GroundLayer::MinorRoad ? "side road" :
                          layer == GroundLayer::Highway ? "highway" : "crater");
            }
            DrawVerts(cmd.prim, g_groundVerts.data() + cmd.first, cmd.count, cmd.state);
            if (cmd.state.roadTexture) {
                auto it = g_texCache.find(cmd.state.tex);
                if (it != g_texCache.end()) it->second.roadPending = false;
            }
        }
    }
    for (auto& entry : g_retiredRoadTextures) glDeleteTextures(1, &entry.second.glTex);
    g_retiredRoadTextures.clear();
    g_groundDraws.clear();
    g_groundVerts.clear();
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_ALWAYS);
    g_pass = previous;
}

static void FlushTriBatch() {
    if (g_batchVerts.empty()) return;
    DrawVerts(GL_TRIANGLES, g_batchVerts.data(), static_cast<int>(g_batchVerts.size()));
    g_batchVerts.clear();
}

static uint32_t Expand565(uint16_t p) {
    uint8_t r = static_cast<uint8_t>(((p >> 11) & 0x1F) * 255 / 31);
    uint8_t g = static_cast<uint8_t>(((p >> 5)  & 0x3F) * 255 / 63);
    uint8_t b = static_cast<uint8_t>(( p        & 0x1F) * 255 / 31);
    return 0xFF000000u | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

static void DrawLfbTexture(int width, int height) {
    glDisable(GL_BLEND);
    gl::UseProgram(g_lfbProg);
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_lfbTex);
    GLint lf = g_cfg.linearFilterLfb ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lf);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lf);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_lfbRGBA);
    gl::Uniform1i(g_uLfbTex, 0);
    VideoDrawFullscreenQuad();
}

// Realistic GPS: own eyepiece instead of the stock cockpit art. The stock LFB is split into the part
// inside the stock eyepiece opening (reticle, cursor), drawn scaled up with the larger circle, and bright
// text along the top (game messages), drawn as-is; the eyecup art, ammo list and turret dial are dropped.
static void CompositeRealisticSight(bool lfbHasPixels) {
    int vx, vy, vw, vh;
    if (GlideIsHorPlusView()) VideoGet43Viewport(vx, vy, vw, vh);
    else VideoGetViewport(true, vx, vy, vw, vh);
    int winW = 0, winH = 0;
    VideoGetWindowSize(winW, winH);
    if (vw <= 0 || vh <= 0 || winW <= 0 || winH <= 0 || !g_sightProg) return;
    const SightGeometry geo = RealisticSightGetGeometry();
    const float sx = vw / 640.f, sy = vh / 480.f;
    const float cx = vx + geo.cx * sx, cy = vy + vh - geo.cy * sy; // aim point, GL window px
    SightEye eye = RealisticSightEye();

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, winW, winH);
    const int blank = RealisticSightBlankState();
    if (blank != 0) {
        // Vehicle destroyed (blank==1) or thermal knocked out in thermal mode (blank==2): DrawGPS
        // skipped DrawWorld and only filled the stock 428x426 LFB box. Clear the stale world FBO
        // cleanly so the entire eyepiece blacks out (or shows dead TIS) with no world strip peeking out.
        if (blank == 2) glClearColor(0.03f, 0.09f, 0.04f, 1.0f);
        else            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::UseProgram(g_sightProg);
    gl::Uniform2f(g_uSightCenter, cx, cy);
    gl::Uniform1f(g_uSightRadius, kSightRadius * sy);
    gl::Uniform1f(g_uSightSoft, 0.f);
    gl::Uniform2f(g_uSightEye, eye.x * kSightRadius * sy, -eye.y * kSightRadius * sy);
    gl::Uniform1f(g_uSightShade, eye.shade);
    VideoDrawFullscreenQuad();
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (!lfbHasPixels) return;

    // 1. Reticle & cursor: inside the stock opening, moved from the stock aim point to the new one and
    //    scaled up with the eyepiece. In GPS (view 3) clip at y < 380 to drop stock range digits; in GAS
    //    (view 4) keep the full circle so the lower ballistic drop stadia ladder is preserved.
    const float r0 = kSightStockRadius - 7.f, r0sq = r0 * r0;
    const int dx = static_cast<int>(std::lround(geo.cx - geo.stockCx));
    const int dy = static_cast<int>(std::lround(geo.cy - geo.stockCy));
    const bool isGas = (mem<int32_t>(addr::g_CurrentView) == 4);
    const int reticleMaxY = isGas ? LFB_H : 380;
    std::fill_n(g_lfbRGBA, LFB_W * LFB_H, 0u);
    bool any = false;
    if (blank == 0) {
        for (int y = 0; y < reticleMaxY; ++y)
            for (int x = 0; x < LFB_W; ++x) {
                uint16_t p = g_lfb565[y * LFB_W + x];
                if (p == g_lfbSentinel) continue;
                float ox = x + .5f - geo.stockCx, oy = y + .5f - geo.stockCy;
                int tx = x + dx, ty = y + dy;
                if (ox * ox + oy * oy > r0sq || tx < 0 || tx >= LFB_W || ty < 0 || ty >= LFB_H) continue;
                g_lfbRGBA[ty * LFB_W + tx] = Expand565(p);
                any = true;
            }
        if (any) {
            float s = kSightRadius / kSightStockRadius;
            float vpX = cx - geo.cx * sx * s, vpY = cy - (480.f - geo.cy) * sy * s;
            glViewport(int(std::lround(vpX)), int(std::lround(vpY)), int(std::lround(vw * s)), int(std::lround(vh * s)));
            DrawLfbTexture(LFB_W, LFB_H);
        }
    }

    // 2. Stock HUD outside the opening, unscaled: game messages (bright text, top rows) and the gold
    //    turret/hull dial and ammo list in the bottom corners. The eyecup art (dull grey/brown) is dropped.
    any = false;
    for (int y = 0; y < LFB_H; ++y)
        for (int x = 0; x < LFB_W; ++x) {
            int i = y * LFB_W + x;
            uint16_t p = g_lfb565[i];
            bool keep = false;
            if (p != g_lfbSentinel) {
                float ox = x + .5f - geo.stockCx, oy = y + .5f - geo.stockCy;
                bool outside = ox * ox + oy * oy > r0sq;
                if (outside || y >= reticleMaxY) {
                    uint32_t c = Expand565(p);
                    int r = int(c & 0xFF), g = int((c >> 8) & 0xFF), b = int((c >> 16) & 0xFF);
                    int lum = (r * 3 + g * 6 + b) / 10;
                    // Turret/hull dial and ammo list live in the bottom corners (y >= 330) outside the stock circle;
                    // keeping 'outside && y >= 330' drops both bottom-center stock range digits and top-left eyecup speckles.
                    bool gold = outside && y >= 330 && r > 90 && g > 60 && r - b > 50;
                    bool text = y < 32 && lum > 150;
                    keep = gold || text;
                }
            }
            g_lfbRGBA[i] = keep ? Expand565(p) : 0u;
            any |= keep;
        }
    if (any) {
        glViewport(vx, vy, vw, vh);
        DrawLfbTexture(LFB_W, LFB_H);
    }
    glViewport(vx, vy, vw, vh);
}

// The commander's binoculars: one round field in place of the stock figure eight. Of the stock layer only the
// messages along the top and the coloured mouse pointer stay.
static void CompositeBinoculars(bool lfbHasPixels) {
    int vx, vy, vw, vh, winW = 0, winH = 0;
    if (GlideIsHorPlusView()) VideoGet43Viewport(vx, vy, vw, vh);
    else VideoGetViewport(true, vx, vy, vw, vh);
    VideoGetWindowSize(winW, winH);
    if (vw <= 0 || vh <= 0 || winW <= 0 || winH <= 0 || !g_sightProg) return;
    const float radius = BinocularRadius(winW * 240.f / vh) * vh / 480.f;
    const SightEye eye = RealisticSightEye();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, winW, winH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl::UseProgram(g_sightProg);
    gl::Uniform2f(g_uSightCenter, vx + vw * .5f, vy + vh * .5f);
    gl::Uniform1f(g_uSightRadius, radius);
    gl::Uniform1f(g_uSightSoft, kBinocularSoft);
    gl::Uniform2f(g_uSightEye, eye.x * radius, -eye.y * radius);
    gl::Uniform1f(g_uSightShade, eye.shade);
    VideoDrawFullscreenQuad();
    glDisable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (!lfbHasPixels) return;
    bool any = false;
    for (int i = 0; i < LFB_W * LFB_H; ++i) {
        const uint16_t p = g_lfb565[i];
        g_lfbRGBA[i] = 0;
        if (p == g_lfbSentinel) continue;
        const uint32_t c = Expand565(p);
        const int r = int(c & 255), g = int((c >> 8) & 255), b = int((c >> 16) & 255);
        const bool text = i < 32 * LFB_W && (r * 3 + g * 6 + b) / 10 > 150;
        if (!text && std::max({r, g, b}) - std::min({r, g, b}) < 60) continue;
        g_lfbRGBA[i] = c;
        any = true;
    }
    glViewport(vx, vy, vw, vh);
    if (any) DrawLfbTexture(LFB_W, LFB_H);
}

static void CompositeLfbOverlay() {
    RealisticSightOnFrame(g_lastPlayerShotTick);
    if (BinocularsActive()) {
        CompositeBinoculars(g_lfbWrittenThisFrame && CheckLfbHasPixels(false));
        return;
    }
    if (RealisticSightActive()) {
        CompositeRealisticSight(g_lfbWrittenThisFrame && CheckLfbHasPixels(false));
        return;
    }
    if (!g_lfbWrittenThisFrame || !CheckLfbHasPixels(false)) return;

    for (int i = 0; i < LFB_W * LFB_H; ++i) {
        uint16_t p = g_lfb565[i];
        if (p == g_lfbSentinel) {
            g_lfbRGBA[i] = 0x00000000u;
        } else {
            g_lfbRGBA[i] = Expand565(p);
        }
    }

    int vx, vy, vw, vh;
    if (GlideIsHorPlusView()) {
        // Keep 640x480 LFB cockpit grips, reticles, text & cursor 100% un-stretched in a centered 4:3 safe zone!
        VideoGet43Viewport(vx, vy, vw, vh);
    } else {
        VideoGetViewport(true, vx, vy, vw, vh);
    }
    glViewport(vx, vy, vw, vh);
    DrawLfbTexture(LFB_W, LFB_H);
}

// ==================== 32 Native Glide 2.43 Functions (__stdcall) ====================

void __stdcall gl_grGlideInit() {
    LogPrintf("[GLIDE-GL] grGlideInit()\n");
    EnsureGlideGLInit();
}

void __stdcall gl_grGlideShutdown() {
    LogPrintf("[GLIDE-GL] grGlideShutdown()\n");
}

FxBool __stdcall gl_grSstQueryHardware(void* hwconfig) {
    if (hwconfig) {
        std::memset(hwconfig, 0, 128);
        uint32_t* p = reinterpret_cast<uint32_t*>(hwconfig);
        p[0] = 1; p[1] = 0; p[2] = 4; p[3] = 1;
        p[4] = 1; p[5] = 0; p[6] = 1; p[7] = 4;
    }
    return 1;
}

void __stdcall gl_grSstSelect(int) {}

FxBool __stdcall gl_grSstWinOpen(uint32_t, int32_t res, int32_t, int32_t, int32_t, int32_t, int32_t) {
    EnsureGlideGLInit();
    g_glideOpen = true;
    g_stats.inGlide3D = true;
    g_fboDirty = true;
    g_lastPlayerShotTick = -1000000;
    EnsureMsaaFbo();
    ClearLfbOverlay();
    gunfire::pool = {};
    dust::pool.clear();
    impacts::pool.clear();
    DiagnosticsOnMissionStart();
    RadioOnMissionStart();
    CombatAIOnMissionStart();
    HitFeedbackOnMissionStart();
    SpatialAudioOnMissionStart();
    LogPrintf("[GLIDE-GL] grSstWinOpen(res=%d) -> HD %dx%d @ %dx MSAA, %dx AF active!\n",
              res, g_stats.renderW, g_stats.renderH, g_stats.activeMsaa, g_cfg.anisotropy);
    return 1;
}

void __stdcall gl_grSstWinClose() {
    FlushTriBatch();
    auto& shots = gunfire::pool;
    LogPrintf("[GUNFIRE] Autocannon shots %u, visual pool peak %u/%u, replaced %u\n",
              shots.total, shots.peak, gunfire::capacity, shots.replaced);
    shots = {};
    DiagnosticsOnMissionEnd();
    RadioOnMissionEnd();
    SpatialAudioOnMissionEnd();
    LogPrintf("[GLIDE-GL] grSstWinClose()\n");
    g_glideOpen = false;
    g_stats.foliageVisible = 0;
    g_stats.inGlide3D = false;
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void __stdcall gl_grBufferClear(GrColor color, FxU8, FxU16) {
    g_batchVerts.clear();
    EnsureMsaaFbo();
    float r, g, b, a;
    UnpackARGB(color, r, g, b, a);

    int vx, vy, vw, vh;
    VideoGetViewport(true, vx, vy, vw, vh);
    g_stats.renderW       = vw;
    g_stats.renderH       = vh;
    g_stats.horPlusActive = GlideIsHorPlusView();
    g_stats.currentView   = mem<int32_t>(addr::g_CurrentView);

    if (g_msaaFbo && g_msaaCur >= 2) {
        int bw = std::min(vw, g_msaaW);
        int bh = std::min(vh, g_msaaH);
        gl::BindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
        glViewport(0, 0, bw, bh);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, bw, bh);
        glClearColor(r, g, b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    } else {
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        int winW, winH;
        VideoGetWindowSize(winW, winH);
        glViewport(0, 0, winW, winH);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        glEnable(GL_SCISSOR_TEST);
        glScissor(vx, vy, vw, vh);
        glClearColor(r, g, b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }
    ClearLfbOverlay();
}

static void PresentGlideFrame(bool again = false);
static void EnsurePostFbo(int needW, int needH);
static bool g_pausedSwapSeen = false; // a swap happened with the pause flag up: the game is in its pause loop

void __stdcall gl_grBufferSwap(int) {
    FlushTriBatch();
    DiagnosticsSampleFrame();
    RadioOnFrame();
    CombatAIOnFrame();
    HitFeedbackOnFrame();
    SpatialAudioUpdateListener();
    PresentGlideFrame();
    g_pausedSwapSeen = mem<uint32_t>(addr::g_GamePaused) != 0;
    // While paused the last frame (with its HUD and the PAUSED text) is repainted from the pump, so keep
    // the LFB; the next grBufferClear clears it anyway.
    if (!g_pausedSwapSeen) ClearLfbOverlay();
}

// The game sits in a message-pump loop while paused and never swaps again; repaint the last frame so the
// overlay (radio subtitles, F12 menu) stays up and responsive.
void RepaintPausedImpl() {
    if (!g_glideOpen || !g_pausedSwapSeen || mem<uint32_t>(addr::g_GamePaused) == 0) return;
    PresentGlideFrame(true);
}

static bool GogglesOn() { // T in the hatch view
    if (!g_gogglesProg || !g_stats.inGlide3D || mem<int32_t>(addr::g_CurrentView) != 6) return false;
    const auto me = reinterpret_cast<uint32_t(__cdecl*)(int32_t)>(addr::FindObjectById)(mem<int32_t>(addr::g_PlayerVehicleId));
    const auto td = me >= 0x10000 && me < 0x80000000u ? mem<uint32_t>(me + 0x288) : 0;
    return td >= 0x10000 && td < 0x80000000u && (mem<uint32_t>(td + 0x104) & 8);
}
// The whole picture, with the roof gun in it, on the window.
static void DrawGoggles(int x, int y, int w, int h) {
    EnsurePostFbo(w, h);
    if (!g_postFbo || g_postW < w || g_postH < h) return;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, g_postFbo);
    gl::BlitFramebuffer(x, y, x + w, y + h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(x, y, w, h);
    gl::UseProgram(g_gogglesProg);
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_postTex);
    gl::Uniform1i(gl::GetUniformLocation(g_gogglesProg, "uSceneTex"), 0);
    gl::Uniform2f(gl::GetUniformLocation(g_gogglesProg, "uUvSize"), float(w) / g_postW, float(h) / g_postH);
    gl::Uniform2f(gl::GetUniformLocation(g_gogglesProg, "uViewPx"), float(w), float(h));
    gl::Uniform1f(gl::GetUniformLocation(g_gogglesProg, "uGain"), mem<int>(addr::g_WorldNight) ? 1.f : .66f);
    gl::Uniform1f(gl::GetUniformLocation(g_gogglesProg, "uTimeSec"), float(SDL_GetTicks() % 100000) * .001f);
    VideoDrawFullscreenQuad();
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void PresentGlideFrame(bool again) {
    int vx, vy, vw, vh;
    VideoGetViewport(true, vx, vy, vw, vh);
    g_stats.renderW       = vw;
    g_stats.renderH       = vh;
    g_stats.horPlusActive = GlideIsHorPlusView();
    g_stats.currentView   = mem<int32_t>(addr::g_CurrentView);

    if (g_msaaFbo && g_msaaCur >= 2) {
        int winW, winH;
        VideoGetWindowSize(winW, winH);
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        int bw = std::min(vw, g_msaaW);
        int bh = std::min(vh, g_msaaH);
        gl::BindFramebuffer(GL_READ_FRAMEBUFFER, g_msaaFbo);
        gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        gl::BlitFramebuffer(0, 0, bw, bh,
                            vx, vy, vx + bw, vy + bh,
                            GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    } else {
        // When MSAA is disabled, keep pillarbox/letterbox margins cleanly black on aspect transitions
        int winW, winH;
        VideoGetWindowSize(winW, winH);
        if (vx > 0 || vy > 0 || vw < winW || vh < winH) {
            gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
            glEnable(GL_SCISSOR_TEST);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            if (vx > 0) {
                glScissor(0, 0, vx, winH);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            if (vx + vw < winW) {
                glScissor(vx + vw, 0, winW - (vx + vw), winH);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            if (vy > 0) {
                glScissor(0, 0, winW, vy);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            if (vy + vh < winH) {
                glScissor(0, vy + vh, winW, winH - (vy + vh));
                glClear(GL_COLOR_BUFFER_BIT);
            }
            glDisable(GL_SCISSOR_TEST);
        }
    }

    // A paused picture is shown again. Without the separate buffer it already is what the goggles showed.
    const bool goggles = GogglesOn(), done = again && goggles && !(g_msaaFbo && g_msaaCur >= 2);
    if (!done) CompositeLfbOverlay();
    if (goggles && !done) DrawGoggles(vx, vy, vw, vh);

    g_stats.drawCalls = g_frameDrawCalls;
    g_stats.triangles = g_frameTris;
    g_stats.cachedTex = static_cast<int>(g_texCache.size());
    g_frameDrawCalls  = 0;
    g_frameTris       = 0;

    VideoPresentSwap();
}

void __stdcall gl_grColorCombine(int32_t func, int32_t factor, int32_t local,
                                 int32_t other, FxBool invert) {
    if (g_ccFunc == func && g_ccFactor == factor && g_ccLocal == local &&
        g_ccOther == other && g_ccInvert == invert) return;
    FlushTriBatch();
    g_ccFunc   = func;
    g_ccFactor = factor;
    g_ccLocal  = local;
    g_ccOther  = other;
    g_ccInvert = invert;
}

void __stdcall gl_grAlphaCombine(int32_t, int32_t, int32_t, int32_t, FxBool) {}

void __stdcall gl_grAlphaBlendFunction(int32_t rgbSf, int32_t rgbDf, int32_t, int32_t) {
    bool en = (rgbSf == 1 && rgbDf == 5);
    if (g_blendEn == en) return;
    FlushTriBatch();
    g_blendEn = en;
}

void __stdcall gl_grChromakeyMode(int32_t mode) {
    bool en = (mode != 0);
    if (g_chromakeyEn == en) return;
    FlushTriBatch();
    g_chromakeyEn = en;
}
void __stdcall gl_grChromakeyValue(GrColor value) { g_chromakeyARGB = value; }
void __stdcall gl_grConstantColorValue(GrColor value) {
    if (g_constColorARGB == value) return;
    FlushTriBatch();
    g_constColorARGB = value;
}
void __stdcall gl_grFogColorValue(GrColor value) {
    if (g_fogColorARGB == value) return;
    FlushTriBatch();
    g_fogColorARGB = value;
}
void __stdcall gl_grFogMode(int32_t mode) {
    bool en = (mode != GR_FOG_DISABLE);
    if (g_fogEn == en) return;
    FlushTriBatch();
    g_fogEn = en;
}
void __stdcall gl_grFogTable(const FxU8*) {}

void __stdcall gl_guFogGenerateLinear(FxU8* fogtable, float nearZ, float farZ) {
    if (g_fogNear != nearZ || g_fogFar != farZ) {
        FlushTriBatch();
        g_fogNear = nearZ;
        g_fogFar  = farZ;
    }
    if (fogtable) {
        for (int i = 0; i < 64; ++i) fogtable[i] = static_cast<FxU8>((i * 255) / 63);
    }
}

void __stdcall gl_grGammaCorrectionValue(float value) {
    float g = (value > 0.1f) ? value : 1.0f;
    if (g_gameGamma != g) {
        FlushTriBatch();
        g_gameGamma = g;
    }
}

FxU32 __stdcall gl_grTexMinAddress(int32_t) { return 0; }
FxU32 __stdcall gl_grTexMaxAddress(int32_t) { return 0x007FFFF8u; }

void __stdcall gl_grTexClampMode(int32_t, int32_t sClamp, int32_t tClamp) {
    bool cs = (sClamp != 0), ct = (tClamp != 0);
    if (g_texClampS == cs && g_texClampT == ct) return;
    FlushTriBatch();
    g_texClampS = cs;
    g_texClampT = ct;
}

void __stdcall gl_grTexCombine(int32_t, int32_t, int32_t, int32_t, int32_t, FxBool, FxBool) {}

void __stdcall gl_grTexFilterMode(int32_t, int32_t minFilt, int32_t magFilt) {
    bool lin = (minFilt != 0 || magFilt != 0);
    if (g_gameTexLinear == lin) return;
    FlushTriBatch();
    g_gameTexLinear = lin;
}

void __stdcall gl_grTexDownloadTable(int32_t, int32_t, void* data) {
    if (!data) return;
    const uint32_t* src = reinterpret_cast<const uint32_t*>(data);
    bool changed = false;
    for (int i = 0; i < 256; ++i) {
        uint32_t c = src[i];
        uint8_t r = (c >> 16) & 0xFF;
        uint8_t g = (c >> 8)  & 0xFF;
        uint8_t b =  c        & 0xFF;
        uint32_t rgba = 0xFF000000u | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
        if (g_palRGBA[i] != rgba) {
            g_palRGBA[i] = rgba;
            changed = true;
        }
    }
    if (changed) {
        FlushTriBatch();
        for (auto& kv : g_texCache) {
            UploadExpandedTexture(kv.second);
        }
    }
}

static uint32_t g_texClampWarnCount = 0;

void __stdcall gl_grTexDownloadMipMap(int32_t, FxU32 startAddress, FxU32, GrTexInfo* info) {
    if (!info || !info->data) return;
    if (g_curTexAddr == startAddress) FlushTriBatch();
    int dim = 256 >> std::clamp(info->largeLod, 0, 8);
    if (dim < 1) dim = 1;

    // Exact Glide 2.43 aspect ratios:
    //   0=8x1, 1=4x1, 2=2x1, 3=1x1, 4=1x2, 5=1x4, 6=1x8
    int aspect = std::clamp(info->aspectRatio, 0, 6);
    int w = dim;
    int h = dim;
    float maxS = 256.0f;
    float maxT = 256.0f;
    if (aspect < 3) {
        int shift = 3 - aspect; // 1=2x1, 2=4x1, 3=8x1
        h = std::max(1, dim >> shift);
        maxT = 256.0f / static_cast<float>(1 << shift);
    } else if (aspect > 3) {
        int shift = aspect - 3; // 1=1x2, 2=1x4, 3=1x8
        w = std::max(1, dim >> shift);
        maxS = 256.0f / static_cast<float>(1 << shift);
    }

    TexSlot& slot = g_texCache[startAddress];
    if (!slot.glTex) glGenTextures(1, &slot.glTex);
    slot.width  = w;
    slot.height = h;
    slot.maxS   = maxS;
    slot.maxT   = maxT;

    size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    slot.rawIdx.assign(n, 0);

    // Guard against M1TP2's 0x42394D quirk (surfaces with height <= 16 inherit stale aspectRatio)
    // or any undersized source allocation so memcpy can never read off the end of a page.
    size_t avail = HeapGuardQueryReadableBytes(info->data);
    size_t copyBytes = std::min(n, avail);
    if (copyBytes < n) {
        g_texClampWarnCount++;
        if (g_texClampWarnCount <= 16) {
            LogPrintf("[GLIDE-GL] Clamped texture upload at 0x%X (%dx%d aspect=%d lod=%d): requested=%zu avail=%zu ptr=%p\n",
                      startAddress, w, h, aspect, info->largeLod, n, avail, info->data);
        }
    }
    if (copyBytes > 0) {
        std::memcpy(slot.rawIdx.data(), info->data, copyBytes);
    }
    UploadExpandedTexture(slot);

    if (g_curTexAddr == startAddress) {
        g_curTexMaxS = slot.maxS;
        g_curTexMaxT = slot.maxT;
    }
}

void __stdcall gl_grTexSource(int32_t, FxU32 startAddress, FxU32, GrTexInfo*) {
    if (g_curTexAddr == startAddress) return;
    FlushTriBatch();
    g_curTexAddr = startAddress;
    auto it = g_texCache.find(startAddress);
    if (it != g_texCache.end()) {
        g_curTexMaxS = it->second.maxS;
        g_curTexMaxT = it->second.maxT;
    } else {
        g_curTexMaxS = 256.0f;
        g_curTexMaxT = 256.0f;
    }
}

FxBool __stdcall gl_grLfbLock(int32_t type, int32_t, int32_t, int32_t, FxBool, GrLfbInfo* info) {
    if (!info) return 0;
    info->lfbPtr        = g_lfb565;
    info->strideInBytes = LFB_W * 2;
    info->writeMode     = GR_LFBWRITEMODE_565;
    info->origin        = 0;
    if (type == GR_LFB_WRITE_ONLY) {
        g_lfbWrittenThisFrame = true;
        g_lfbLockWritePending = true;
    }
    return 1;
}

FxBool __stdcall gl_grLfbUnlock(int32_t, int32_t) {
    CheckLfbHasPixels(true);
    return 1;
}

// The star that is being drawn: how far it is from the whole pixel of the 640x480 screen that the game chose.
static float g_starOffX = 0, g_starOffY = 0;

void __stdcall gl_grDrawPoint(const GrVertex* pt) {
    if (!pt) return;
    if (CheckLfbHasPixels(false)) {
        if (std::isfinite(pt->x) && std::isfinite(pt->y)) {
            PutLfbPixel(static_cast<int>(std::lround(pt->x)),
                        static_cast<int>(std::lround(pt->y)),
                        ResolveCurrentGlideColor565(*pt));
        }
        return;
    }
    FlushTriBatch();
    GLVert v = ConvertVertex(*pt);
    v.x += g_starOffX / 320.f * v.w;
    v.y -= g_starOffY / 240.f * v.w;
    // Only the night-sky star field (0x439550) draws points. Original Glide drew 1 pixel at 480 lines.
    glPointSize(std::max(1.0f, g_stats.renderH / 480.0f * std::clamp(g_cfg.starSize, 0.1f, 4.0f)));
    DrawVerts(GL_POINTS, &v, 1);
}

static bool DrawModelLine(const GrVertex& v1, const GrVertex& v2);

void __stdcall gl_grDrawLine(const GrVertex* v1, const GrVertex* v2) {
    if (!v1 || !v2) return;
    // In real Glide, 2D HUD indicators (GPS/GAS tank hull & turret dial 0x435CB0, TC CITV azimuth lines)
    // draw via grDrawLine AFTER the cockpit LFB mask is blitted. Rasterize them directly into g_lfb565
    // so they appear in hardware-exact Z-order on top of the cockpit mask and under any later LFB cursor/frame.
    if (CheckLfbHasPixels(false)) {
        RasterizeLfbLine(v1->x, v1->y, v2->x, v2->y, ResolveCurrentGlideColor565(*v1));
        return;
    }
    if (DrawModelLine(*v1, *v2)) return;
    if (std::fabs(v1->x - v2->x) < 0.5f && std::fabs(v1->y - v2->y) < 0.5f) {
        gl_grDrawPoint(v1);
        return;
    }
    FlushTriBatch();
    GLVert vs[2] = { ConvertVertex(*v1), ConvertVertex(*v2) };
    glLineWidth(std::max(1.5f, g_stats.renderH / 480.0f));
    DrawVerts(GL_LINES, vs, 2);
}

void __stdcall gl_guDrawPolygonVertexListWithClip(int nverts, const GrVertex* vlist) {
    if (nverts < 3 || !vlist) return;
    size_t need = static_cast<size_t>(nverts - 2) * 3u;
    if (g_batchVerts.size() + need > kMaxBatchVerts) {
        FlushTriBatch();
    }
    GLVert v0 = ConvertVertex(vlist[0]);
    for (int i = 1; i + 1 < nverts; ++i) {
        g_batchVerts.push_back(v0);
        g_batchVerts.push_back(ConvertVertex(vlist[i]));
        g_batchVerts.push_back(ConvertVertex(vlist[i + 1]));
    }
}

int __stdcall gl_UnusedStub() { return 0; }

int __cdecl Hook_D3DInitRedirect() {
    if (g_cfg.forceGlideOnD3D) {
        LogPrintf("[GLIDE-GL] Redirecting Direct3D selection -> Native OpenGL Glide HD!\n");
        using GlideInitFn = int(__cdecl*)();
        return reinterpret_cast<GlideInitFn>(addr::GlideInitEntry)();
    }
    return 0;
}

int __cdecl Hook_LoadGlide2x() {
    uint32_t* tbl = reinterpret_cast<uint32_t*>(addr::g_GlideTableBase);
    tbl[0] = 0x1337BEEFu;
    for (int i = 1; i <= 122; ++i) {
        tbl[i] = reinterpret_cast<uint32_t>(&gl_UnusedStub);
    }

    auto setPtr = [](uint32_t va, auto fn) {
        mem<uint32_t>(va) = reinterpret_cast<uint32_t>(fn);
    };
    setPtr(0x46F1C4, &gl_grAlphaBlendFunction);
    setPtr(0x46F1C8, &gl_grAlphaCombine);
    setPtr(0x46F1D8, &gl_grBufferClear);
    setPtr(0x46F1E0, &gl_grBufferSwap);
    setPtr(0x46F1E8, &gl_grChromakeyMode);
    setPtr(0x46F1EC, &gl_grChromakeyValue);
    setPtr(0x46F1F4, &gl_grColorCombine);
    setPtr(0x46F1FC, &gl_grConstantColorValue);
    setPtr(0x46F220, &gl_grDrawLine);
    setPtr(0x46F22C, &gl_grDrawPoint);
    setPtr(0x46F240, &gl_grFogColorValue);
    setPtr(0x46F244, &gl_grFogMode);
    setPtr(0x46F248, &gl_grFogTable);
    setPtr(0x46F24C, &gl_grGammaCorrectionValue);
    setPtr(0x46F258, &gl_grGlideInit);
    setPtr(0x46F264, &gl_grGlideShutdown);
    setPtr(0x46F274, &gl_grLfbLock);
    setPtr(0x46F27C, &gl_grLfbUnlock);
    setPtr(0x46F2B0, &gl_grSstQueryHardware);
    setPtr(0x46F2C0, &gl_grSstSelect);
    setPtr(0x46F2D0, &gl_grSstWinClose);
    setPtr(0x46F2D4, &gl_grSstWinOpen);
    setPtr(0x46F2DC, &gl_grTexClampMode);
    setPtr(0x46F2E0, &gl_grTexCombine);
    setPtr(0x46F2EC, &gl_grTexDownloadMipMap);
    setPtr(0x46F2F8, &gl_grTexDownloadTable);
    setPtr(0x46F300, &gl_grTexFilterMode);
    setPtr(0x46F308, &gl_grTexMaxAddress);
    setPtr(0x46F30C, &gl_grTexMinAddress);
    setPtr(0x46F320, &gl_grTexSource);
    setPtr(0x46F340, &gl_guDrawPolygonVertexListWithClip);
    setPtr(0x46F35C, &gl_guFogGenerateLinear);

    LogPrintf("[GLIDE-GL] Native OpenGL Glide 2.43 table registered (32 active functions)\n");
    return 1;
}

// ==================== True Hor+ 3D Projection & Frustum Hooks ====================

struct M1Vertex3D {
    int32_t  x;       // +0x00
    int32_t  y;       // +0x04
    int32_t  z;       // +0x08
    int32_t  screenX; // +0x0C
    int32_t  screenY; // +0x10
    uint8_t  pad[10]; // +0x14..+0x1D
    uint16_t flags;   // +0x1E
};
static_assert(offsetof(M1Vertex3D, flags) == 0x1E, "M1Vertex3D flags offset mismatch");

// Glide computes 1/W as 32 / cameraZ (0x42419C), then clamps it for
// the original 16-bit W buffer. At 32 W/m this collapses everything past
// 2048 m onto a single plane. Extend both the comparison and its fallback
// together for the GL depth buffer. Only the Glide submitter uses this float.
static void ExtendGlideDepth() {
    constexpr uint32_t compare = 0x4681DC, fallback = 0x4241B7;
    constexpr uint8_t code[] = {
        0xD8,0x15,0xDC,0x81,0x46,0x00, 0xD9,0x5C,0x24,0x1C, 0xDF,0xE0,
        0xF6,0xC4,0x01, 0x74,0x08, 0xC7,0x44,0x24,0x1C
    };
    constexpr float oldMin = 1.f / 65535.f, newMin = 1.f / 524287.f;
    if (std::memcmp(&mem<uint8_t>(0x4241A2), code, sizeof(code)) ||
        std::memcmp(&mem<uint8_t>(compare), &oldMin, sizeof(float)) ||
        std::memcmp(&mem<uint8_t>(fallback), &oldMin, sizeof(float))) {
        LogPrintf("[GLIDE-GL] Unrecognized depth clamp, retaining stock W range\n");
        return;
    }
    if (WriteBytes(compare, &newMin, sizeof(float)) && !WriteBytes(fallback, &newMin, sizeof(float)))
        WriteBytes(compare, &oldMin, sizeof(float));
}

// With TIS optics on, the game always loads the white-hot thermal palette and the TIS
// pass inverts only the final display for black-hot. BHOT is then an exact mirror of
// WHOT (stock BHOT palette made cold ground glare once bloom was applied). W still
// flips g_ThermalPolarity; only the two palette-selection reads are redirected.
static void ApplyThermalPolarityRouting() {
    static int applied = -1;
    int want = g_cfg.realisticThermal ? 1 : 0;
    if (want == applied) return;
    static const uint8_t kStockRead[5] = {0xA1, 0x84, 0x9C, 0x48, 0x00}; // mov eax,[0x489C84]
    static const uint8_t kForceWhot[5] = {0x31, 0xC0, 0x90, 0x90, 0x90}; // xor eax,eax (WHOT palette)
    const uint8_t* bytes = want ? kForceWhot : kStockRead;
    const uint32_t sites[2] = {addr::ThermalPalettePolarityRead1, addr::ThermalPalettePolarityRead2};
    for (uint32_t site : sites) {
        const uint8_t* cur = &mem<uint8_t>(site);
        if (std::memcmp(cur, kStockRead, 5) != 0 && std::memcmp(cur, kForceWhot, 5) != 0) {
            LogPrintf("[GLIDE-GL] Thermal polarity routing SKIP: unexpected bytes at 0x%08X\n", site);
            applied = want;
            return;
        }
    }
    for (uint32_t site : sites) WriteBytes(site, bytes, 5);
    applied = want;
    LogPrintf("[GLIDE-GL] Thermal polarity routing: %s\n",
              want ? "WHOT palette + TIS display inversion for BHOT" : "stock palettes");
}

// Each model row (56 bytes: id, flag, four 12-byte levels of kind, limit in 1/256 m, data)
// swaps the full vehicle for a one-piece block at 100-200 m of unzoomed range,
// about 2.2 km through the 11x sight. All the T-series tanks share one block.
// Scale that first switch along with the terrain.
static void ApplyVehicleLod(int scale) {
    constexpr uint32_t table = 0x4EADE0;
    constexpr int rows = 128;
    static int32_t stock[rows] = {};
    static bool ready = false;
    if (!ready) {
        for (int id = 0; id < rows; ++id) {
            const uint32_t row = table + id * 56;
            const int32_t kind = mem<int32_t>(row + 8), limit = mem<int32_t>(row + 12);
            if (mem<int32_t>(row) == id && (kind == 1 || kind == 2 || kind == 4) &&
                limit >= 100 * 256 && limit <= 200 * 256 && mem<int32_t>(row + 20) == 1 &&
                mem<int32_t>(row + 24) == 8000 * 256)
                stock[id] = limit;
        }
        ready = true;
    }
    for (int id = 0; id < rows; ++id)
        if (stock[id]) mem<int32_t>(table + id * 56 + 12) = stock[id] * scale;
}

static void ApplyDrawDistanceAndLod() {
    int mode = std::clamp(g_cfg.drawDistMode, 0, 3);
    // 0x4447D6: mov eax, imm32 (added to 0x177000 for total terrain + vehicle render box half-extent)
    static const uint32_t kDrawBaseImm[4] = {
        0x0007D000u, // 0: Default 2.0 km (0x1F4000)
        0x00177000u, // 1: Extended 3.0 km (0x2EE000)
        0x00271000u, // 2: Long 4.0 km (0x3E8000)
        0x00465000u, // 3: Max 6.0 km (0x5DC000)
    };
    static const int32_t kLodStep[4] = {
        179200,      // 1x stock
        358400,      // 2x high-detail terrain distance
        537600,      // 3x ultra terrain distance
        716800,      // 4x max terrain distance
    };
    uint32_t imm = kDrawBaseImm[mode];
    WriteBytes(addr::PatchDrawRadiusImm, &imm, sizeof(imm));
    mem<int32_t>(addr::g_TerrainLodStep) = kLodStep[mode];
    static const int kVehicleLod[4] = {1, 2, 4, 6};
    ApplyVehicleLod(kVehicleLod[mode]);
}

static int32_t ComputeHorPlusFocalX() {
    if (!GlideIsHorPlusView()) {
        return 512;
    }
    int32_t clipW = mem<int32_t>(addr::g_ClipRight) - mem<int32_t>(addr::g_ClipLeft) + 1;
    if (clipW < 600) return 512; // Keep sub-viewports (interior monitors/CITV) untouched
    int winW = 0, winH = 0;
    VideoGetWindowSize(winW, winH);
    if (winW <= 0 || winH <= 0) return 512;
    double winAspect = static_cast<double>(winW) / static_cast<double>(winH);
    constexpr double kBaseAspect = 4.0 / 3.0;
    if (winAspect <= kBaseAspect + 0.01) {
        return 512;
    }
    return std::clamp(static_cast<int32_t>(std::lround(512.0 * (kBaseAspect / winAspect))), 180, 512);
}

static void __cdecl HookTreeWall(void* surface, void* a, void* b, int side, int arg5, int arg6) {
    if (g_pass == WorldPass::Outside || g_pass == WorldPass::TerrainOnly)
        reinterpret_cast<decltype(&HookTreeWall)>(addr::DrawTreeWall)(surface, a, b, side, arg5, arg6);
}

static void EnsurePostFbo(int needW, int needH) {
    int winW = 0, winH = 0;
    VideoGetWindowSize(winW, winH);
    int targetW = std::max({640, winW, needW});
    int targetH = std::max({480, winH, needH});
    if (g_postFbo && g_postTex && g_postW >= targetW && g_postH >= targetH) return;

    if (g_postFbo) { gl::DeleteFramebuffers(1, &g_postFbo); g_postFbo = 0; }
    if (g_postTex) { glDeleteTextures(1, &g_postTex); g_postTex = 0; }

    glGenTextures(1, &g_postTex);
    glBindTexture(GL_TEXTURE_2D, g_postTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetW, targetH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    gl::GenFramebuffers(1, &g_postFbo);
    gl::BindFramebuffer(GL_FRAMEBUFFER, g_postFbo);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_postTex, 0);
    if (gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        g_postW = targetW;
        g_postH = targetH;
    } else {
        gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl::DeleteFramebuffers(1, &g_postFbo); g_postFbo = 0;
        glDeleteTextures(1, &g_postTex); g_postTex = 0;
        g_postW = g_postH = 0;
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void ApplyThermalTisPost() {
    if (!g_cfg.realisticThermal || !lighting3d::scene.thermal || !g_tisProg) return;

    int vx = 0, vy = 0, vw = 0, vh = 0;
    VideoGetViewport(true, vx, vy, vw, vh);
    bool useMsaa = (g_msaaFbo && g_msaaCur >= 2);
    int baseX = useMsaa ? 0 : vx;
    int baseY = useMsaa ? 0 : vy;
    int baseW = useMsaa ? std::min(vw, g_msaaW) : vw;
    int baseH = useMsaa ? std::min(vh, g_msaaH) : vh;
    if (baseW <= 0 || baseH <= 0) return;

    int l = std::clamp(mem<int>(addr::g_ClipLeft), 0, 639);
    int r = std::clamp(mem<int>(addr::g_ClipRight), l, 639) + 1;
    int t = std::clamp(mem<int>(addr::g_ClipTop), 0, 479);
    int b = std::clamp(mem<int>(addr::g_ClipBottom), t, 479) + 1;

    int sx = baseX + l * baseW / 640;
    int sy = baseY + baseH - b * baseH / 480;
    int sw = r * baseW / 640 - l * baseW / 640;
    int sh = b * baseH / 480 - t * baseH / 480;
    if (sw <= 4 || sh <= 4) return;

    EnsurePostFbo(sw, sh);
    if (!g_postFbo || !g_postTex || g_postW <= 0 || g_postH <= 0) return;

    GLuint srcFbo = useMsaa ? g_msaaFbo : 0;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    // Resolve active thermal viewport region into single-sample RGBA8 texture
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    gl::BindFramebuffer(GL_DRAW_FRAMEBUFFER, g_postFbo);
    gl::BlitFramebuffer(sx, sy, sx + sw, sy + sh,
                        0, 0, sw, sh,
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);

    // Draw M1IP/M1A2 TIS post-process pass back into the exact thermal viewport rect
    gl::BindFramebuffer(GL_FRAMEBUFFER, srcFbo);
    glViewport(sx, sy, sw, sh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, sy, sw, sh);
    gl::UseProgram(g_tisProg);
    gl::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_postTex);
    gl::Uniform1i(g_uTisSceneTex, 0);
    gl::Uniform2f(g_uTisUvMin, 0.0f, 0.0f);
    gl::Uniform2f(g_uTisUvSize, float(sw) / float(g_postW), float(sh) / float(g_postH));
    gl::Uniform2f(g_uTisTexelSize, 1.0f / float(g_postW), 1.0f / float(g_postH));
    gl::Uniform2f(g_uTisViewPx, float(sw), float(sh));
    gl::Uniform1f(g_uTisTimeSec, static_cast<float>(mem<int32_t>(addr::g_GameTicks)) * 0.01f);

    float shotAgeSec = -1.0f;
    int32_t view = mem<int32_t>(addr::g_CurrentView);
    if (view <= 6) { // 1st-person tank turret/cockpit optics only (skip Chase/External views 7..8)
        int32_t dt = mem<int32_t>(addr::g_GameTicks) - g_lastPlayerShotTick;
        if (dt >= 0 && dt < 340) {
            shotAgeSec = static_cast<float>(dt) * 0.01f;
        }
    }
    gl::Uniform1f(g_uTisShotAgeSec, shotAgeSec);

    bool fullOptic = (sw >= (baseW * 3) / 4 && sh >= (baseH * 3) / 4);
    gl::Uniform1f(g_uTisOcular, RealisticSightActive() ? 0.0f : (fullOptic ? 1.0f : 0.28f)); // realistic eyepiece draws its own
    gl::Uniform1i(g_uTisBlackHot, mem<int32_t>(addr::g_ThermalPolarity) != 0 ? 1 : 0);

    // Wide FOV shows ~400 detector rows; the 10x narrow FOV magnifies the same detector (~200 rows).
    // Sight magnification lives in the player's tank data (+0x100 == 1 -> 10x, as the gunnery hook reads).
    float detectorRows = 400.0f;
    if (g_tisRowsOverride > 0.0f) {
        detectorRows = g_tisRowsOverride;
    } else if (view <= 6) {
        int32_t playerId = mem<int32_t>(addr::g_PlayerVehicleId);
        if (playerId != 0) {
            using FindObjFn = uint8_t*(__cdecl*)(int32_t);
            const uint8_t* pv = reinterpret_cast<FindObjFn>(addr::FindObjectById)(playerId);
            const uint8_t* td = pv ? *reinterpret_cast<const uint8_t* const*>(pv + 0x288) : nullptr;
            uintptr_t tdv = reinterpret_cast<uintptr_t>(td);
            if (tdv >= 0x10000u && tdv < 0x80000000u && *reinterpret_cast<const int32_t*>(td + 0x100) == 1)
                detectorRows = 200.0f;
        }
    }
    gl::Uniform1f(g_uTisRows, detectorRows);

    VideoDrawFullscreenQuad();

    glDisable(GL_SCISSOR_TEST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(baseX, baseY, baseW, baseH);
}

static int32_t __cdecl Hook_FireWeaponMuzzleSmoke(void* shooterVeh, int32_t x, int32_t y, int32_t z, int32_t effectKind) {
    using SpawnSmokeFn = int32_t(__cdecl*)(void*, int32_t, int32_t, int32_t, int32_t);
    int32_t ok = reinterpret_cast<SpawnSmokeFn>(addr::SpawnSmokeEffect)(shooterVeh, x, y, z, effectKind);
    if (g_cfg.realisticThermal && effectKind == 2) {
        // effectKind == 2 is main tank cannon muzzle blast (muzz00.pcx 8x8m)
        if (shooterVeh && *reinterpret_cast<const int32_t*>(shooterVeh) == mem<int32_t>(addr::g_PlayerVehicleId)) {
            GlideNotifyPlayerMainGunFired();
        }
        // Spawn a lingering billowing-then-fading 3D smoke cloud (kind=1 -> scrn03.pcx -> scrn08.pcx)
        // right at the gun muzzle so shot smoke hangs for ~2.6-3.0s and obscures thermal sightlines.
        // Protected against pool exhaustion by Hook_SpawnObject's shell reserve.
        int32_t sy = std::max(0, y - 256);
        int32_t nowTick = mem<int32_t>(addr::g_GameTicks);
        if (reinterpret_cast<SpawnSmokeFn>(addr::SpawnSmokeEffect)(nullptr, x, sy, z, 1)) {
            const uint32_t* slots = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(addr::g_ObjectSlots));
            for (int i = 0; i < 512; ++i) {
                if (!slots[i]) continue;
                uint8_t* o = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(slots[i]));
                if (*reinterpret_cast<const int32_t*>(o + 0x38) == 2 &&
                    *reinterpret_cast<const int32_t*>(o + 0x74) == 1 &&
                    *reinterpret_cast<const int32_t*>(o + 0x40) == x &&
                    *reinterpret_cast<const int32_t*>(o + 0x48) == z &&
                    *reinterpret_cast<const int32_t*>(o + 0x138) == nowTick) {
                    *reinterpret_cast<int32_t*>(o + 0x140) = 180; // 1.8s billowing + ~0.9s scrn08 fade
                    break;
                }
            }
        }
    }
    return ok;
}

// A burning wreck plays its opening burst once and then a steady column. The game changed over one
// tick after the burst had run out, so the burst wrapped to its first small puff and the column
// vanished for a frame. Changing over during the last picture hides the seam.
static int32_t __cdecl Hook_WreckBurstLength(int32_t animation) {
    const int32_t ticks = reinterpret_cast<int32_t(__cdecl*)(int32_t)>(0x44EF10)(animation);
    return ticks > 24 ? ticks - 10 : ticks;
}

static void SetWorldClip(int& x, int& y, int& w, int& h) {
    VideoGetViewport(true, x, y, w, h);
    if (g_msaaFbo) {
        x = y = 0;
        w = std::min(w, g_msaaW);
        h = std::min(h, g_msaaH);
    }
    int l = std::clamp(mem<int>(addr::g_ClipLeft), 0, 639);
    int r = std::clamp(mem<int>(addr::g_ClipRight), l, 639) + 1;
    int t = std::clamp(mem<int>(addr::g_ClipTop), 0, 479);
    int b = std::clamp(mem<int>(addr::g_ClipBottom), t, 479) + 1;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x + l*w/640, y + h - b*h/480, r*w/640 - l*w/640, b*h/480 - t*h/480);
}

// The game already projects the centre using the same transform as the stars.
// Its final indexed blit normally goes to the centred 4:3 cockpit overlay.
// The stock sky put each star on a whole pixel of a 640x480 screen, from directions in steps of a thousandth. On a large
// screen the stars moved by several pixels at a time, each at its own moment, whenever the view turned.
extern "C" __attribute__((used)) void __cdecl Impl_DrawStar(const uint32_t* star, void* surface, const M1Vertex3D* v, int colour) {
    const auto* m = reinterpret_cast<const int16_t*>(reinterpret_cast<const uint8_t*>(v) + 0x20); // the view, turned with the sky
    const double perUnit = 6.283185307179586 / 4294967296., yaw = star[0] * perUnit, up = star[1] * perUnit;
    const double d[] = {-std::cos(up) * std::sin(yaw), std::sin(up), -std::cos(up) * std::cos(yaw)};
    const auto axis = [&](int k) { return d[0] * m[k] + d[1] * m[3 + k] + d[2] * m[6 + k]; };
    const double z = axis(2);
    if (z > 1) {
        const double x = axis(0) * ComputeHorPlusFocalX() / z + mem<int>(addr::g_CenterX) - mem<int>(addr::g_ViewX);
        const double y = axis(1) * 512 / z + mem<int>(addr::g_CenterY) - mem<int>(addr::g_ViewY);
        if (std::fabs(x - v->screenX) < 3 && std::fabs(y - v->screenY) < 3) {
            g_starOffX = float(x - v->screenX);
            g_starOffY = float(y - v->screenY);
        }
    }
    reinterpret_cast<void(__cdecl*)(void*, const M1Vertex3D*, int)>(0x44D890)(surface, v, colour);
    g_starOffX = g_starOffY = 0;
}
// The entry of the star table is in ESI.
__attribute__((naked)) static void Thunk_DrawStar() {
    asm volatile(
        "pushl 12(%%esp)\n\t"
        "pushl 12(%%esp)\n\t"
        "pushl 12(%%esp)\n\t"
        "pushl %%esi\n\t"
        "call _Impl_DrawStar\n\t"
        "addl $16, %%esp\n\t"
        "ret\n\t"
        ::: "memory");
}

static int __cdecl HookMoon(SurfaceObj* dst, int x, int y, int w, int h, SurfaceObj* src, int sx, int sy, int key) {
    if (!g_glideOpen || !g_lfbProg || !dst || dst->kind != 4 || !src || !src->pixels ||
        (src->bytesPerPx != 1 && src->bytesPerPx != 8) || sx || sy || w <= 0 || h <= 0 ||
        w > LFB_W || h > LFB_H || unsigned(w) > src->pitch || unsigned(h) > src->height)
        return reinterpret_cast<decltype(&HookMoon)>(0x4503B0)(dst, x, y, w, h, src, sx, sy, key);

    FlushTriBatch();
    BindGlideTargetAndState(GlideBatchState());
    int vx, vy, vw, vh;
    SetWorldClip(vx, vy, vw, vh);
    int width = std::max(1, int(std::lround(w * (vw / 640.f) * (ComputeHorPlusFocalX() / 512.f))));
    int height = std::max(1, int(std::lround(h * (vh / 480.f))));
    int cx = vx + int(std::lround((x + w / 2) * (vw / 640.f)));
    int cy = vy + vh - int(std::lround((y + h / 2) * (vh / 480.f)));
    glViewport(cx - width / 2, cy - height / 2, width, height);
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col) {
            int index = src->pixels[row * src->pitch + col];
            g_lfbRGBA[row * w + col] = index == key ? 0 : Expand565(mem<uint16_t>(addr::g_GlideLut565 + 2 * index));
        }
    DrawLfbTexture(w, h);
    glViewport(vx, vy, vw, vh);
    glDisable(GL_SCISSOR_TEST);
    return 1;
}

static void __cdecl HookScenery(void* surface, const int* node) {
    if (g_pass != WorldPass::Outside && GlideReplacesForests() && (node[1] == 1 || node[1] == 2)) return;
    reinterpret_cast<decltype(&HookScenery)>(0x443100)(surface, node);
}

static int __cdecl HookCanopyHeight(int x, int z) {
    if (GlideReplacesForests()) return 0;
    return reinterpret_cast<decltype(&HookCanopyHeight)>(0x43F300)(x, z);
}

// Invert the stock view transform, including zoom and off-centre viewports.
// Perspective interpolation recovers the surface position per pixel, even
// on the original large terrain triangles.
static void BeginWorldLighting(float focalX) {
    auto& s = lighting3d::scene;
    float rays[9];
    for (int i = 0; i < 3; ++i) {
        auto row = s.camera + 3*i;
        rays[i] = row[0] * (320.f / focalX) / s.zoom;
        rays[3+i] = row[1] * (-240.f / 512.f) / s.zoom;
        rays[6+i] = (row[0]*(320.f-s.cx)/focalX + row[1]*(240.f-s.cy)/512.f) / s.zoom + row[2]*s.zoom;
    }
    gl::UseProgram(g_glideProg);
    gl::UniformMatrix3fv(g_uRayMatrix, 1, GL_FALSE, rays);
    gl::Uniform1i(g_uWorldLighting,
                  s.daylight || s.count || s.occlusion || s.sky.haze > 0 || s.sky.direct != 1 ||
                  (g_cfg.terrainDetail && !s.thermal));
    worldLighting.bind();
}

// Project the actual muzzle and shell in the same camera space as the 3D
// foliage. Keep a small optical bloom at range without widening the trajectory.
struct GunfireBatch {
    using Vec = plants::Vec;
    struct Point { float x, y, w, pixelsPerMetre; };
    std::vector<GLVert> smoke, tails, cores, frames;
    float aspect, pixel, range;
    bool blackHot;
    Vec hot;

    bool project(Vec p, Point& out) const {
        auto& s = lighting3d::scene;
        float x = p.x - s.eye.x, y = p.y - s.eye.y, z = p.z - s.eye.z;
        if (std::max(std::abs(x), std::abs(z)) > range) return false;
        auto axis = [&](int i) { return x*s.camera[i] + y*s.camera[i+3] + z*s.camera[i+6]; };
        float depth = axis(2);
        if (depth * s.zoom < 3.f) return false;
        float k = 512.f / depth;
        out = {s.cx + axis(0)*k*aspect, s.cy + axis(1)*k, depth*s.zoom*32.f, k};
        return true;
    }

    static void quad(std::vector<GLVert>& batch, Point a, Point b, float dx, float dy, Vec rgb, float alpha) {
        auto vertex = [&](Point p, float u, float v) -> GLVert {
            return {(p.x + dx*v)/320.f - 1.f, 1.f - (p.y + dy*v)/240.f,
                    rgb.x, rgb.y, rgb.z, alpha, u, v, p.w};
        };
        auto tl = vertex(a,-1,-1), bl = vertex(a,-1,1), tr = vertex(b,1,-1), br = vertex(b,1,1);
        batch.insert(batch.end(), {tl, bl, tr, tr, bl, br});
    }

    void puff(std::vector<GLVert>& batch, Point p, float radius, Vec color, float alpha) {
        float dx = radius * aspect;
        if (p.x < -dx || p.x > 640+dx || p.y < -radius || p.y > 480+radius) return;
        Point a = p, b = p;
        a.x -= dx;
        b.x += dx;
        quad(batch, a, b, 0, radius, color, alpha);
    }

    void muzzle(const gunfire::Shot& shot, uint32_t now) {
        auto& s = lighting3d::scene;
        Point p;
        float flash = shot.flash(now);
        if (flash > 0 && project(shot.muzzle, p)) {
            float size = (.8f + .4f*shot.variation) * shot.scale;
            float radius = std::max(5.f*pixel, 1.65f*p.pixelsPerMetre) * size;
            puff(cores, p, radius, s.thermal ? hot : Vec{1,.43f,.075f}, flash);
        }
        if (!shot.smoke) return;
        float t = float(now - shot.tick) / gunfire::lifetime;
        Vec gas = shot.muzzle;
        gas.y += 1.28f*t;
        gas.x += (shot.variation - .5f)*1.6f*t;
        if (!project(gas, p)) return;
        float opacity = .36f * (1-t) * std::min(1.f, t*12.f);
        float grey = s.thermal ? .8f - .34f*t : s.night ? .18f : .62f;
        if (blackHot) grey = 1.f - grey;
        float radius = (.52f + 1.65f*t)*shot.scale*p.pixelsPerMetre;
        puff(smoke, p, radius, {grey,grey,grey}, opacity);
    }

    // Airborne dirt under the current sky.
    Vec groundDust() const {
        auto& s = lighting3d::scene;
        const auto theater = WorldDynamicGetTheater();
        const bool desert = theater == WorldTheater::GulfOil || theater == WorldTheater::NorthAfrica;
        Vec base = desert ? Vec{.89f,.785f,.63f} : Vec{.66f,.58f,.465f};
        if (s.night) base = {.80f,.80f,1.15f}; // moonlit, like the ground around it
        // The stock palettes darken the ground along with the sky colour.
        const auto& air = s.sky.horizon;
        const float glow = (air.x+air.y+air.z)/3;
        const float light = s.night || mem<int>(addr::g_SkyPreset) == 11 ? .2f : std::clamp(.1f+1.45f*glow,.22f,1.f);
        base = {base.x*light*s.sky.tint.x, base.y*light*s.sky.tint.y, base.z*light*s.sky.tint.z};
        if (s.thermal) {
            float grey = blackHot ? .58f : .42f; // slightly warmer than the ground
            base = {grey,grey,grey};
        }
        return base;
    }

    // Burning fragments off a struck hull, each a short streak along its own path.
    void shower(const impacts::Impact& hit, float s) {
        auto& scene = lighting3d::scene;
        Vec at = hit.at;
        const float dx = scene.eye.x-at.x, dz = scene.eye.z-at.z, d = std::max(1.f,std::hypot(dx,dz));
        const float out = std::min(d*.5f,3.f);
        at.x += dx/d*out; at.z += dz/d*out; at.y += .4f;
        Point centre;
        if (!project(at, centre)) return;
        // At long range the spray opens wider than life, so it never shrinks to a dot.
        const float wide = std::max(1.f,36*pixel/(9*centre.pixelsPerMetre));
        const float width = std::max(1.3f*pixel,.07f*centre.pixelsPerMetre);
        for (int i = 0; i < impacts::Impact::sparks; ++i) {
            const float life = hit.sparkLife(i), age = s/life;
            if (age >= 1) continue;
            const Vec a = hit.spark(i,s), b = hit.spark(i,std::max(0.f,s-.055f));
            Point head, tail;
            if (!project({at.x+a.x*wide,at.y+a.y*wide,at.z+a.z*wide}, head) ||
                !project({at.x+b.x*wide,at.y+b.y*wide,at.z+b.z*wide}, tail)) continue;
            // White, then yellow, then orange as it cools.
            const Vec glow = scene.thermal ? hot : Vec{1,.93f-.55f*age,.72f*(1-age)*(1-age)};
            const float bright = std::min(1.f,1.5f*(1-age));
            const float hx = (head.x-tail.x)/aspect, hy = head.y-tail.y, span = std::hypot(hx,hy);
            if (span > pixel) quad(tails, tail, head, -hy/span*width*aspect, hx/span*width, glow, bright);
            puff(cores, head, width*1.35f, glow, bright);
        }
    }

    // One frame of a stock explosion, standing on the point of impact.
    void play(const impacts::Clip& clip, const impacts::Impact& hit, uint32_t now, Vec tint) {
        const int i = impacts::frameAt(clip, now-hit.tick);
        if (i < 0) return;
        auto& s = lighting3d::scene;
        Vec at = hit.at;
        const float dx = s.eye.x-at.x, dz = s.eye.z-at.z, d = std::max(1.f,std::hypot(dx,dz));
        const float out = hit.vehicle ? std::min(d*.5f,3.5f) : 0;
        at.x += dx/d*out; at.z += dz/d*out;
        if (hit.vehicle) at.y -= 1; else at.y -= .4f;
        Point p;
        if (!project(at, p)) return;
        const float size = std::max(clip.pixels*pixel,clip.width*p.pixelsPerMetre)*(.9f+.2f*hit.variation), half = size*.5f*aspect;
        if (p.x < -half || p.x > 640+half || p.y < 0 || p.y > 480+size) return;
        auto f = impacts::frame(clip.reel, i);
        if (hit.variation > .5f) std::swap(f.u0, f.u1);
        // The small hit is drawn around its middle, the others stand on the bottom edge.
        const float base = p.y+(clip.reel == impacts::Reel::Hit ? size*.5f : 0);
        auto v = [&](float x, float y, float u, float w) -> GLVert {
            return {x/320.f-1.f, 1.f-y/240.f, tint.x, tint.y, tint.z, 1, u, w, p.w};
        };
        const auto a = v(p.x-half,base-size,f.u0,f.v0), b = v(p.x-half,base,f.u0,f.v1);
        const auto c = v(p.x+half,base-size,f.u1,f.v0), e = v(p.x+half,base,f.u1,f.v1);
        frames.insert(frames.end(), {a,b,c,c,b,e});
    }

    // Where rounds land. Flash and plume keep a least size on screen, so a gunner
    // can still see the fall of shot at long range.
    void striking(uint32_t now, Vec ground) {
        auto& s = lighting3d::scene;
        auto& pool = impacts::pool;
        pool.expire(now);
        for (unsigned n = pool.count; n-- > 0;) {
            const auto& hit = pool.recent(n);
            const auto l = hit.shape();
            const float t = float(now-hit.tick)/l.life;
            Point p;
            if (const auto reel = impacts::clips(hit.kind,hit.vehicle); BlastTexture() && (reel.under.ticks || reel.over.ticks)) {
                const float light = std::clamp(.25f+.9f*(s.sky.horizon.x+s.sky.horizon.y+s.sky.horizon.z)/3,.25f,1.f);
                const Vec tint = s.thermal ? Vec{blackHot ? -2.f : -.5f,0,0} : s.night ? Vec{.26f,.27f,.34f} : Vec{light,light,light};
                play(reel.under,hit,now,tint);
                play(reel.over,hit,now,tint);
                continue;
            }
            const float flash = hit.flash(now);
            if (flash > 0) {
                // In front of the plate it struck, which would hide a flash at its centre.
                Vec at = hit.at;
                const float dx = s.eye.x-at.x, dz = s.eye.z-at.z, d = std::max(1.f,std::hypot(dx,dz));
                const float out = std::min(d*.5f,3.5f);
                at.x += dx/d*out; at.z += dz/d*out; at.y += .4f;
                if (project(at, p)) {
                    const float radius = std::max(l.flashPixels*pixel,l.flash*p.pixelsPerMetre)*(.8f+.4f*hit.variation);
                    puff(cores, p, radius, s.thermal ? hot : hit.dart() ? Vec{1,.72f,.36f} : Vec{1,.5f,.12f}, flash);
                    puff(cores, p, radius*.45f, s.thermal ? hot : hit.dart() ? Vec{1,.97f,.88f} : Vec{1,.85f,.5f}, flash);
                }
            }
            if (hit.dart() && now-hit.tick < impacts::Impact::sparkTicks) shower(hit, (now-hit.tick)*.01f);
            if (t >= 1) continue;
            // Fresh earth is darker than the dust that settles out of it. A struck hull gives off grey smoke.
            const float dark = .5f+.35f*t;
            Vec color{ground.x*dark,ground.y*dark,ground.z*dark};
            if (hit.vehicle || hit.kind == impacts::Size::Burst || hit.kind == impacts::Size::Shell) {
                const float grey = (s.night ? .06f : .2f)+(hit.vehicle ? .16f : .1f)*t, k = hit.vehicle ? .9f : .45f;
                color = {color.x+(grey-color.x)*k,color.y+(grey-color.y)*k,color.z+(grey-color.z)*k};
            }
            if (s.thermal) {
                const float warm = .8f-.35f*t, grey = blackHot ? 1-warm : warm;
                color = {grey,grey,grey};
            }
            for (int i = 0; i < l.puffs; ++i) {
                if (!project(hit.position(i,t), p)) continue;
                const float depth = 512.f/p.pixelsPerMetre;
                // Half the haze of the ground around it: a burst has to stand out at long range.
                const float fade = s.sky.haze > 0 ? .5f*(1-std::exp(-s.sky.haze*std::max(0.f,depth-120)*.001f)) : 0;
                const auto& sky = s.sky.horizon;
                const float radius = std::max(l.dustPixels*pixel*(.5f+.5f*std::sqrt(t)),hit.radius(t)*p.pixelsPerMetre);
                puff(smoke, p, radius, {color.x+(sky.x-color.x)*fade,color.y+(sky.y-color.y)*fade,
                                        color.z+(sky.z-color.z)*fade}, hit.opacity(t));
            }
        }
    }

    void dusting(uint32_t now) {
        auto& s = lighting3d::scene;
        auto& pool = dust::pool;
        pool.expire(now);
        const Vec base = groundDust();
        striking(now, base);
        if (!g_cfg.vehicleDust) return;
        const auto theater = WorldDynamicGetTheater();
        const bool desert = theater == WorldTheater::GulfOil || theater == WorldTheater::NorthAfrica;
        // Farmland is damper, and under low cloud it barely smokes at all.
        const int preset = mem<int>(addr::g_SkyPreset);
        const float dryness = desert ? 1.f : preset == 4 || preset == 5 ? .22f : .5f;
        int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < n; ++i) {
            uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + i*4);
            if (p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 1) continue;
            pool.move(now, mem<unsigned>(p),
                      {mem<int>(p+0x40)/256.f, mem<int>(p+0x44)/256.f, mem<int>(p+0x48)/256.f}, dryness);
        }
        for (unsigned i = pool.count; i-- > 0;) { // oldest and widest first
            const auto& d = pool.recent(i);
            const float t = d.age(now);
            Point p;
            if (!project(d.position(t), p)) continue;
            const float depth = 512.f/p.pixelsPerMetre;
            // Thin it near the camera, or the chase view loses the player's own tank.
            float alpha = d.opacity(t)*std::clamp((depth-4)/28,.0f,1.f)*(s.thermal ? .45f : 1.f);
            if (alpha < .008f) continue;
            const float fade = s.sky.haze > 0 ? 1-std::exp(-s.sky.haze*std::max(0.f,depth-120)*.001f) : 0;
            const float shade = .88f+.17f*d.variation;
            auto mix = [&](float a, float b) { return a*shade+(b-a*shade)*fade; };
            auto& sky = s.sky.horizon;
            puff(smoke, p, d.radius(t)*p.pixelsPerMetre, {mix(base.x,sky.x),mix(base.y,sky.y),mix(base.z,sky.z)}, alpha);
        }
    }

    // One tongue of the stock vehicle fire, a tall one with a smaller one on either side.
    void blaze(const damage::Flame& f, int i, float alpha) {
        static constexpr struct { float x, z, size; int start; } tongues[] = {{-.55f,.3f,.62f,5}, {.5f,-.35f,.7f,9}, {0,0,1,0}};
        const auto& tongue = tongues[i];
        Point p;
        if (!project({f.x+tongue.x*f.heat,f.y-.25f,f.z+tongue.z*f.heat}, p)) return;
        // The flame fills about 0.4 of the frame's width and 0.7 of its height.
        const float size = (2.2f+2.8f*f.heat)*tongue.size*p.pixelsPerMetre, half = size*.5f*aspect;
        if (p.x < -half || p.x > 640+half || p.y < 0 || p.y > 480+size) return;
        auto r = impacts::frame(impacts::Reel::Flame, (int(f.phase*12)+tongue.start)%impacts::frames(impacts::Reel::Flame));
        if (i == 1) std::swap(r.u0, r.u1);
        const Vec tint = lighting3d::scene.thermal ? Vec{blackHot ? -2.f : -.5f,0,0} : Vec{1,1,1};
        auto v = [&](float x, float y, float u, float w) -> GLVert {
            return {x/320.f-1.f, 1.f-y/240.f, tint.x, tint.y, tint.z, alpha, u, w, p.w};
        };
        const auto a = v(p.x-half,p.y-size,r.u0,r.v0), b = v(p.x-half,p.y,r.u0,r.v1);
        const auto c = v(p.x+half,p.y-size,r.u1,r.v0), e = v(p.x+half,p.y,r.u1,r.v1);
        frames.insert(frames.end(), {a,b,c,c,b,e});
    }

    void burning(const damage::Flame& f) {
        auto& scene=lighting3d::scene;
        Point p;
        float t=f.phase;
        Vec base{f.x,f.y,f.z};
        if (!project(base,p)) return;
        // Stagger the puffs. Carry the plume away from the hatch as it cools.
        for (int i=0;i<12;i++) {
            float age=std::fmod(.27f*t+i/12.f,1.f);
            Vec pos=base;
            pos.x+=age*(1.6f+.4f*std::sin(i+t));
            pos.z+=age*.55f*std::cos(i);
            pos.y+=age*(4.f+3.f*f.heat);
            if (!project(pos,p)) continue;
            float grey=scene.thermal ? .84f-.5f*age : scene.night ? .08f : .15f+.12f*age;
            if (blackHot) grey=1.f-grey;
            puff(smoke,p,(.64f+2.f*age)*p.pixelsPerMetre,{grey,grey,grey},.55f*f.heat*(1.f-age));
        }
        if (!project(base,p)) return;
        // Up close the soft puffs read as balls, so the stock flame loop takes over from them.
        const float close=BlastTexture() ? std::clamp((p.pixelsPerMetre-3)/4,0.f,1.f) : 0;
        if (close>0) {
            if (!scene.thermal && project({f.x,f.y+.5f+.6f*f.heat,f.z},p))
                puff(smoke,p,(1.6f+1.4f*f.heat)*p.pixelsPerMetre,{1,.36f,.05f},
                     close*f.heat*(.46f+.05f*std::sin(9.4f*t)+.03f*std::sin(23.2f*t)));
            for (int i=0;i<3;i++) blaze(f,i,close);
        }
        if (close<1) for (int i=0;i<8;i++) {
            float age=std::fmod(1.9f*t+i*.38197f,1.f);
            Vec pos=base;
            pos.y+=f.heat*age*1.7f;
            pos.x+=.46f*std::sin(3*t+2*i);
            pos.z+=.46f*std::cos(4*t+i);
            if (!project(pos,p)) continue;
            float radius=(.8f-.55f*age)*(.45f+f.heat)*p.pixelsPerMetre;
            puff(cores,p,radius,scene.thermal?hot:Vec{1,.35f-.27f*age,.015f},f.heat*(1.f-age)*(1.f-close));
        }
    }

    void tracer(uint32_t obj, int mm) {
        auto xyz = [&](int offset) -> Vec {
            return {mem<int>(obj+offset)/256.f, mem<int>(obj+offset+4)/256.f, mem<int>(obj+offset+8)/256.f};
        };
        Vec pos = xyz(0x40), vel = xyz(0x58), start = xyz(0x8c);
        Point head, tail;
        if (!project(pos, head)) return;
        float speed2 = vel.x*vel.x + vel.y*vel.y + vel.z*vel.z;
        if (speed2 < 1.f) return;
        float dx = pos.x-start.x, dy = pos.y-start.y, dz = pos.z-start.z;
        // About 12 ms of luminous path, clipped at the muzzle on the first frame.
        float length = std::min(12.f, std::sqrt(dx*dx + dy*dy + dz*dz));
        if (length < .5f) return;
        float k = length / std::sqrt(speed2);
        float radius = std::max(3.6f*pixel, .095f*head.pixelsPerMetre) * (mm/30.f);
        Vec glow = lighting3d::scene.thermal ? hot : Vec{1,.24f,.025f};
        puff(cores, head, radius, glow, 1.f);
        if (!project({pos.x-k*vel.x, pos.y-k*vel.y, pos.z-k*vel.z}, tail)) return;
        dx = (head.x-tail.x) / aspect;
        dy = head.y-tail.y;
        float span = std::sqrt(dx*dx + dy*dy);
        if (span < pixel) return; // almost head-on, only the incandescent point is visible
        if (std::max(head.x,tail.x) < -radius || std::min(head.x,tail.x) > 640+radius ||
            std::max(head.y,tail.y) < -radius || std::min(head.y,tail.y) > 480+radius) return;
        float width = radius * .62f / span;
        quad(tails, tail, head, -dy*width*aspect, dx*width, glow, .95f);
    }

    bool prepare(float focalX, uint32_t now) {
        smoke.clear();
        tails.clear();
        cores.clear();
        frames.clear();
        // Realistic TIS inverts its final display. The stock palette inverts earlier.
        blackHot = lighting3d::scene.thermal && !g_cfg.realisticThermal && mem<int>(addr::g_ThermalPolarity);
        hot = blackHot ? Vec{0,0,0} : Vec{1,1,1};
        aspect = focalX/512.f;
        int x,y,w,h;
        VideoGetViewport(true, x,y,w,h);
        pixel = std::max(.32f, 480.f / std::max(h, 1));
        constexpr float ranges[] = {2000,3000,4000,6000};
        range = ranges[std::clamp(g_cfg.drawDistMode, 0, 3)];
        dusting(now);
        auto& shots = gunfire::pool;
        for (unsigned i=0;i<damage::flameCount;i++) burning(damage::flames[i]);
        for (unsigned i = 0; i < shots.count; ++i) muzzle(shots.recent(i), now);
        int n = std::clamp(mem<int>(addr::g_ObjectCount), 0, 512);
        for (int i = 0; i < n; ++i) {
            uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + i*4);
            if (p < 0x10000 || p >= 0x80000000u || mem<int>(p + 0x38) != 5) continue;
            int ammo=mem<int>(p+0x74);
            int mm = gunfire::calibre(ammo);
            if (bunker::beltFed(ammo) && !bunker::sites.empty() && !(mem<unsigned>(p)%5)) mm=10;
            if (mm) tracer(p, mm);
        }
        return !smoke.empty() || !tails.empty() || !cores.empty() || !frames.empty();
    }

    void draw() {
        GlideBatchState st;
        st.blend = true;
        st.groundDecal = false;
        st.color = lighting3d::scene.thermal ? (blackHot ? 0xff000000u : 0xffffffffu) : 0xffffffe0u;
        auto submit = [&](int mode, const std::vector<GLVert>& batch) {
            st.mode = mode;
            DrawVerts(GL_TRIANGLES, batch.data(), int(batch.size()), st);
        };
        submit(6, smoke);
        submit(9, frames);
        submit(7, tails);
        submit(8, cores);
    }
};
static GunfireBatch gunfireBatch;

// Project while the real world clip, zoom, Hor+ focal length and hit jolt
// are still current. The sight pass restores the cockpit clip afterwards.
static bool RangeAnchor(float x, float y, float z, range::Anchor& out) {
    GunfireBatch::Point point;
    if (!gunfireBatch.project({x,y,z},point)) return false;
    auto& s = lighting3d::scene;
    float dist = std::hypot(x-s.eye.x,z-s.eye.z);
    if (dist > gunfireBatch.range) return false;
    int l = mem<int>(addr::g_ClipLeft), r = mem<int>(addr::g_ClipRight)+1;
    int t = mem<int>(addr::g_ClipTop), b = mem<int>(addr::g_ClipBottom)+1;
    auto& j = g_worldJolt;
    float px = point.x + (point.x-(l+r)*.5f)*(j.scale-1) + j.dx;
    float py = point.y + (point.y-(t+b)*.5f)*(j.scale-1) + j.dy;
    if (px < l || px >= r || py < t || py >= b) return false;
    out = {px,py,dist};
    return true;
}

static void DrawWorldPass(void* surface, void (__cdecl* draw)(void*)) {
    g_stats.foliageVisible = 0;
    g_stats.infraVisible = 0;
    bool plants = GlideReplacesForests();
    bool infra  = WorldInfraReady();
    if (!g_glideOpen || !g_glideProg) {
        draw(surface);
        return;
    }
    FlushTriBatch(); // sky
    float focalX = float(ComputeHorPlusFocalX());
    auto now = mem<uint32_t>(addr::g_GameTicks);
    gunfire::pool.expire(now);
    lighting3d::scene.collect(focalX);
    bool gunfireVisible = gunfireBatch.prepare(focalX, now);
    bool useDepth = plants || infra || gunfireVisible;
    BeginWorldJolt();
    range::collectLabels(RangeAnchor);
    coop::collectLabels(RangeAnchor);
    FoliagePrepare(plants, g_frameDrawCalls, g_frameTris);
    BindGlideTargetAndState(GlideBatchState());
    BeginWorldLighting(focalX);
    // Roads need opaque depth even with foliage and infrastructure disabled.
    {
        int x, y, w, h;
        SetWorldClip(x, y, w, h);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
        glDepthFunc(GL_ALWAYS);
        g_pass = useDepth ? WorldPass::Opaque : WorldPass::TerrainOnly;
    }
    draw(surface);
    FlushTriBatch();
    ReplayGroundDecals(); // still lit and clipped to this view, before plants and smoke

    gl::UseProgram(g_glideProg);
    gl::Uniform1i(g_uWorldLighting, 0); // leave sprite effects, sky and HUD unlit
    if (useDepth) {
        glDepthFunc(GL_LESS);
        auto frame = GlideBatchState().atmosphere;
        frame.focalX = focalX;
        if (plants) FoliageDraw(frame, g_frameDrawCalls, g_frameTris);
        if (infra)  WorldInfraDraw(frame, g_frameDrawCalls, g_frameTris);
    }
    if (lighting3d::scene.shadow || lighting3d::scene.occlusion) {
        gl::ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl::ActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl::ActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl::ActiveTexture(GL_TEXTURE0);
    }
    if (!useDepth) {
        g_worldJolt.on = false;
        g_pass = WorldPass::Outside;
        glDepthFunc(GL_LESS);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        ApplyThermalTisPost();
        return;
    }

    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    g_pass = WorldPass::Alpha;
    if (gunfireVisible) gunfireBatch.draw(); // allow the deferred smoke to obscure the flashes
    for (const auto& cmd : g_delayed)
        DrawVerts(cmd.prim, g_delayedVerts.data() + cmd.first, cmd.count, cmd.state);
    g_delayed.clear();
    g_delayedVerts.clear();
    g_pass = WorldPass::Outside;
    g_worldJolt.on = false;
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    ApplyThermalTisPost();
}

// Realistic GPS full-frame surface widen state: widened before DrawSky (0x435C00) so sky, horizon,
// sun/moon, terrain, 3D foliage, objects and thermals all render into the full 640x480 frame, then
// restored right after DrawWorld (0x435C19) so the stock 2D reticle & HUD still draw at their stock coords.
struct GpsWidenState {
    bool     active = false;
    uint8_t* surf = nullptr;
    int32_t  savedRect[4] = {};
    uint32_t savedVp[12] = {};
};
static GpsWidenState g_gpsWiden;

static void BeginGpsFullFrame(void* surface) {
    uint8_t* surf = static_cast<uint8_t*>(surface);
    if (g_gpsWiden.active || !RealisticSightActive() || !surf) return;
    using SetViewportFn = void(__cdecl*)(void*);
    std::memcpy(g_gpsWiden.savedRect, surf + 0x14, sizeof g_gpsWiden.savedRect);
    std::memcpy(g_gpsWiden.savedVp, &mem<uint32_t>(0x4F7EE0), sizeof g_gpsWiden.savedVp);
    SightGeometry g;
    g.stockCx = static_cast<float>(mem<int>(addr::g_CenterX));
    g.stockCy = static_cast<float>(mem<int>(addr::g_CenterY));
    int32_t fullW = std::min(640, *reinterpret_cast<int32_t*>(surf + 0x08));
    int32_t fullH = std::min(480, *reinterpret_cast<int32_t*>(surf + 0x0C));
    bool widened = false;
    if (fullW >= 600 && fullH >= 440) {
        int32_t rect[4] = { 0, 0, fullW, fullH };
        std::memcpy(surf + 0x14, rect, sizeof rect);
        reinterpret_cast<SetViewportFn>(0x459617)(surface);
        g.cx = static_cast<float>(mem<int>(addr::g_CenterX));
        g.cy = static_cast<float>(mem<int>(addr::g_CenterY));
        g_gpsWiden.active = true;
        g_gpsWiden.surf = surf;
        widened = true;
    } else {
        g.cx = g.stockCx;
        g.cy = g.stockCy;
    }
    RealisticSightSetGeometry(g);
    static bool logged = false;
    if (!logged) {
        logged = true;
        LogPrintf("[SIGHT] GPS surface %d,%d %dx%d (buffer %dx%d) -> %s; aim point %.0f,%.0f -> %.0f,%.0f\n",
                  g_gpsWiden.savedRect[0], g_gpsWiden.savedRect[1], g_gpsWiden.savedRect[2], g_gpsWiden.savedRect[3],
                  fullW, fullH, widened ? "full frame" : "kept", g.stockCx, g.stockCy, g.cx, g.cy);
    }
}

static void EndGpsFullFrame() {
    if (!g_gpsWiden.active) return;
    if (g_gpsWiden.surf) std::memcpy(g_gpsWiden.surf + 0x14, g_gpsWiden.savedRect, sizeof g_gpsWiden.savedRect);
    std::memcpy(&mem<uint32_t>(0x4F7EE0), g_gpsWiden.savedVp, sizeof g_gpsWiden.savedVp);
    g_gpsWiden.active = false;
    g_gpsWiden.surf = nullptr;
}

static void __cdecl HookGpsDrawSky(void* surface, int32_t a1, int32_t a2, int32_t a3, int32_t a4) {
    BeginGpsFullFrame(surface);
    using DrawSkyFn = void(__cdecl*)(void*, int32_t, int32_t, int32_t, int32_t);
    reinterpret_cast<DrawSkyFn>(0x446EC0)(surface, a1, a2, a3, a4);
}

static void __cdecl HookDrawWorld(void* surface) {
    // Fallback widen if DrawWorld is entered without HookGpsDrawSky (e.g. unit test).
    if (!g_gpsWiden.active) BeginGpsFullFrame(surface);
    DrawWorldPass(surface, reinterpret_cast<decltype(&HookDrawWorld)>(addr::DrawWorld));
    EndGpsFullFrame();
}

// Replaces 0x44DF1D..0x44DF96 (the bounding-sphere frustum cull tail of 0x44DEC0).
// Stock 1998 code did `shl eax, 9` in 32-bit signed math on unshifted 1.15 fixed-point camX/camY,
// overflowing whenever |camX| >= 0x400000 (happening frequently near the left/right edges of 21:9
// Hor+ views and causing 3D tank models to flicker in and out). Also uses true sphere-plane
// margin `radius * sqrt(1 + slope^2)` so wide models & gun barrels never pop early at screen edges.
extern "C" int32_t __cdecl Impl_Cull3dzSphere() {
    const uint8_t* ctx = mem<const uint8_t*>(addr::g_3dzCullCtxPtr);
    if (!ctx) return 0;
    const uint16_t* hdr = *reinterpret_cast<const uint16_t* const*>(ctx + 0x00);
    if (!hdr) return 0;

    int32_t shift  = static_cast<int32_t>(mem<uint8_t>(addr::g_3dzPosShift));
    int32_t rShift = std::clamp(15 - shift, 0, 30);
    int64_t radius = static_cast<int64_t>(hdr[0]) << rShift;

    int64_t camX = static_cast<int64_t>(*reinterpret_cast<const int32_t*>(ctx + 0x18));
    int64_t camY = static_cast<int64_t>(*reinterpret_cast<const int32_t*>(ctx + 0x1C));
    int64_t camZ = static_cast<int64_t>(*reinterpret_cast<const int32_t*>(ctx + 0x20));

    if (camZ + radius < 0) return 1;

    int32_t focalX = ComputeHorPlusFocalX();
    double slopeX = 320.0 / static_cast<double>(std::max(180, focalX)); // 0.625 in 4:3, ~1.12 in 21:9
    double slopeY = 320.0 / 512.0;                                      // generous 320 vs 240 half-height

    double radX = static_cast<double>(radius) * std::sqrt(1.0 + slopeX * slopeX) * 1.15;
    double radY = static_cast<double>(radius) * std::sqrt(1.0 + slopeY * slopeY) * 1.15;

    double zD = std::max(0.0, static_cast<double>(camZ));
    if (std::fabs(static_cast<double>(camX)) > zD * slopeX + radX) return 1;
    if (std::fabs(static_cast<double>(camY)) > zD * slopeY + radY) return 1;
    return 0;
}

__attribute__((naked)) static void Thunk_Cull3dzTail() {
    asm volatile(
        "call _Impl_Cull3dzSphere\n\t"
        "popl %%ebp\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

extern "C" void __cdecl Impl_ClassifyFrustumVertex(M1Vertex3D* v) {
    if (!v) return;
    int32_t clipL = mem<int32_t>(addr::g_ClipLeft);
    int32_t clipR = mem<int32_t>(addr::g_ClipRight);
    int32_t nearZ = mem<int32_t>(addr::g_NearZ);

    int64_t width = static_cast<int64_t>(clipR - clipL + 1);
    int64_t prod  = static_cast<int64_t>(v->z) * (width << 8);
    int64_t limY  = prod >> 15;

    int32_t focalX = ComputeHorPlusFocalX();
    int64_t limX = limY;
    if (focalX < 512) {
        limX = (limY * 512) / static_cast<int64_t>(focalX);
        if (limX > 0) {
            limX += (limX >> 4); // +6.25% safety margin prevents edge-tile pop-in on wide screens
        }
    }

    // 64-bit shifts prevent 32-bit signed overflow when close-by 3DZ vertices have |x| >= 0x10000000
    // (which otherwise flips left/right outcodes and drops close-range tank polygons!).
    uint16_t flags = 0;
    int64_t x8 = static_cast<int64_t>(v->x) << 3;
    if (x8 >  limX) flags |= 0x02u;
    if (-x8 > limX) flags |= 0x01u;

    int64_t y8 = static_cast<int64_t>(v->y) << 3;
    if (y8 >  limY) flags |= 0x08u;
    if (-y8 > limY) flags |= 0x04u;

    if (v->z < nearZ) flags |= 0x10u;
    flags |= 0x40u;
    v->flags = flags;
}

extern "C" void __cdecl Impl_Project3DVertex(M1Vertex3D* v) {
    if (!v) return;
    uint32_t flags = v->flags & 0xFFu;
    int32_t z = v->z;
    int32_t nearZ = mem<int32_t>(addr::g_NearZ);

    if (z >= nearZ && z != 0) {
        int32_t focalX = ComputeHorPlusFocalX();

        int64_t sx64 = (static_cast<int64_t>(v->x) * focalX) / z
                       + static_cast<int64_t>(mem<int32_t>(addr::g_CenterX));
        int32_t sx = static_cast<int32_t>(std::clamp<int64_t>(sx64, -100000000LL, 100000000LL));
        if (sx < mem<int32_t>(addr::g_ClipLeft))  flags |= 0x100u;
        if (sx > mem<int32_t>(addr::g_ClipRight)) flags |= 0x200u;
        v->screenX = sx - mem<int32_t>(addr::g_ViewX);

        int64_t sy64 = (static_cast<int64_t>(v->y) * 512) / z
                       + static_cast<int64_t>(mem<int32_t>(addr::g_CenterY));
        int32_t sy = static_cast<int32_t>(std::clamp<int64_t>(sy64, -100000000LL, 100000000LL));
        if (sy < mem<int32_t>(addr::g_ClipTop))    flags |= 0x400u;
        if (sy > mem<int32_t>(addr::g_ClipBottom)) flags |= 0x800u;
        v->screenY = sy - mem<int32_t>(addr::g_ViewY);

        flags |= 0x1000u;
    }
    v->flags = static_cast<uint16_t>(flags);
}

// Roads, tracks and craters are flagged as "behind the camera" first and only then scaled up four
// times and clipped at 0x200. The game used 0x200 for both, so a corner 0.75 to 3 m in front of the
// camera was clipped as if it were behind, which threw a one-frame sliver of road across the view.
constexpr int32_t kDecalClipNear = 0x200;
constexpr int32_t kDecalScale = 4;

extern "C" void __cdecl Impl_ClassifyDecalVertex(M1Vertex3D* v) {
    int32_t& nearZ = mem<int32_t>(addr::g_NearZ);
    const int32_t saved = nearZ;
    nearZ = kDecalClipNear / kDecalScale;
    Impl_ClassifyFrustumVertex(v);
    nearZ = saved;
}

// Hand-written MicroProse 3D assembly callers expect ECX and EDX preserved across 0x4599ED / 0x459A5D!
__attribute__((naked)) static void Thunk_ClassifyFrustumVertex() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl 12(%%esp)\n\t"
        "call _Impl_ClassifyFrustumVertex\n\t"
        "addl $4, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) static void Thunk_ClassifyDecalVertex() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl 12(%%esp)\n\t"
        "call _Impl_ClassifyDecalVertex\n\t"
        "addl $4, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

__attribute__((naked)) static void Thunk_Project3DVertex() {
    asm volatile(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl 12(%%esp)\n\t"
        "call _Impl_Project3DVertex\n\t"
        "addl $4, %%esp\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// Replaces integer 640x480 screen-coordinate truncation (`fild` at 0x42413C / 0x424151) inside
// Glide 3D polygon submission (0x424123..0x42415C) with true IEEE-754 sub-pixel float projection
// from camera-space (x, y, z). Eliminates narrow 14m road ribbons vanishing/blinking to 0px and
// 3px 1440p staircase jitter on distant roads, tanks, gun barrels, and terrain!
extern "C" void __cdecl Impl_ProjectGlideXY(const M1Vertex3D* v, float* outXY) {
    double intX = static_cast<double>(v->screenX + mem<int32_t>(addr::g_ViewX));
    double intY = static_cast<double>(v->screenY + mem<int32_t>(addr::g_ViewY));
    if (v->z > 0 && (v->flags & 0x1000u)) {
        double invZ   = 1.0 / static_cast<double>(v->z);
        double focalX = static_cast<double>(ComputeHorPlusFocalX());
        double fx     = static_cast<double>(v->x) * focalX * invZ + static_cast<double>(mem<int32_t>(addr::g_CenterX));
        double fy     = static_cast<double>(v->y) * 512.0  * invZ + static_cast<double>(mem<int32_t>(addr::g_CenterY));
        // Only apply float sub-pixel coordinates when they agree with the projected integer screen coords
        // (protects any non-3D/pre-projected vertex whose camera-space x/y/z wasn't populated).
        if (std::isfinite(fx) && std::isfinite(fy) &&
            std::fabs(fx - intX) <= 1.5 && std::fabs(fy - intY) <= 1.5) {
            outXY[0] = static_cast<float>(fx);
            outXY[1] = static_cast<float>(fy);
            return;
        }
    }
    outXY[0] = static_cast<float>(intX);
    outXY[1] = static_cast<float>(intY);
}

// Called from 0x424123 inside 0x423EC0's Glide vertex conversion loop:
//   ebx = M1Vertex3D*, esi - 0x24 = &GrVertex.x (followed immediately by GrVertex.y at esi - 0x20).
__attribute__((naked)) static void Thunk_ProjectGlideXY() {
    asm volatile(
        "leal -0x24(%%esi), %%eax\n\t"
        "pushl %%eax\n\t"
        "pushl %%ebx\n\t"
        "call _Impl_ProjectGlideXY\n\t"
        "addl $8, %%esp\n\t"
        "ret\n\t"
        ::: "memory"
    );
}

// The ends of the model line that is being drawn, in the game's camera space.
static const M1Vertex3D* g_lineEnds[2] = {};

// Draw code 1 of a model: antennas. The game gives them no depth, so they showed through smoke and hills, and one
// pixel at any distance, so on a far tank they looked thicker than its gun. Here they are a few centimetres thick.
static bool DrawModelLine(const GrVertex& v1, const GrVertex& v2) {
    constexpr float thick = .03f, faintest = .04f;
    if (!g_lineEnds[0] || !g_lineEnds[1]) return false;
    GLVert vs[2] = { ConvertVertex(v1), ConvertVertex(v2) };
    float across = 0; // in pixels of the window
    for (int i = 0; i < 2; ++i) {
        const auto& end = *g_lineEnds[i];
        if (end.z <= 0) return false;
        float xy[2];
        Impl_ProjectGlideXY(&end, xy);
        // The same depth as the game's polygons get at 0x424160, 32 to the metre.
        double w = end.z;
        if (mem<int32_t>(addr::g_NearZ) > 0x1000) w /= 0x1000;
        w = std::ldexp(w, std::max(mem<int32_t>(0x4D9BBC), 1) - 1) * mem<int32_t>(addr::g_CameraZoom) / 512. / 32;
        vs[i].x = xy[0] / 320.f - 1.f;
        vs[i].y = 1.f - xy[1] / 240.f;
        vs[i].w = std::max(float(w), 1.f);
        across = std::max(across, thick * 512.f * 32.f * lighting3d::scene.zoom / vs[i].w * g_stats.renderH / 480.f);
    }
    const float cover = std::min(across, 1.f); // thinner than a pixel: as much weaker instead
    if (cover < faintest) return true;
    vs[0].a = vs[1].a = cover;
    FlushTriBatch();
    GlideBatchState state;
    state.blend = state.wire = true;
    state.lineWidth = std::max(across, 1.f);
    DrawVerts(GL_LINES, vs, 2, state);
    return true;
}

// The call at 0x44D870. Behind its own six arguments lie the caller's locals, with the two ends (after near clipping).
static void __cdecl HookModelLine(int32_t surface, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color,
                                  uint32_t, uint32_t, uint32_t, const M1Vertex3D* a, const M1Vertex3D* b) {
    g_lineEnds[0] = a;
    g_lineEnds[1] = b;
    reinterpret_cast<void(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t)>(0x4129B0)(surface, x0, y0, x1, y1, color);
    g_lineEnds[0] = g_lineEnds[1] = nullptr;
}

} // namespace

bool GlideReplacesForests() {
    return g_hooksReady && g_glideOpen && FoliageReady();
}

void GlideBeginGroundDecals() {
    FlushTriBatch();
    g_inGroundDecal = true;
}

void GlideSetGroundLayer(GroundLayer layer) {
    if (layer == g_groundLayer) return;
    FlushTriBatch();
    g_groundLayer = layer;
}

void GlideEndGroundDecals() {
    FlushTriBatch();
    g_groundLayer = GroundLayer::Ordinary;
    g_inGroundDecal = false;
}

bool GlideSkipForestDecal(int type) {
    return g_pass != WorldPass::Outside && GlideReplacesForests() && (type == 6 || type == 10);
}

bool GlideIsHorPlusView() {
    if (!g_stats.inGlide3D) return false;
    if (g_cfg.aspectMode != ASPECT3D_SMART_HORPLUS && g_cfg.aspectMode != ASPECT3D_ALL_HORPLUS) {
        return false;
    }
    int winW = 0, winH = 0;
    VideoGetWindowSize(winW, winH);
    if (winW <= 0 || winH <= 0 || (winW * 3 <= winH * 4)) return false;

    int32_t view = mem<int32_t>(addr::g_CurrentView);
    // Wide views with open 3D vistas: 6=TC Outhatch (.50 cal), 7=its binoculars, 8=Chase/External/Missile
    if (view == 6 || view == 7 || view == 8) return true;
    // Optional "ALL 3D HOR+" also widens 3=GPS Primary Sight & 5=TC Vision Blocks
    // Interior cockpits (0, 1), IVIS Map (2), and Circular GAS Tube (4) ALWAYS stay crisp 4:3!
    if (g_cfg.aspectMode == ASPECT3D_ALL_HORPLUS && (view == 3 || view == 5)) return true;
    return false;
}

const char* GlideGetViewName(int viewId) {
    switch (viewId) {
        case 0: return "TC COCKPIT";
        case 1: return "GUNNER PIT";
        case 2: return "IVIS MAP";
        case 3: return "GPS SIGHT";
        case 4: return "GAS SIGHT";
        case 5: return "VISION BLKS";
        case 6: return "TC HATCH";
        case 7: return "CHASE VIEW";
        case 8: return "EXTERNAL";
        default: return "3D VIEW";
    }
}

void GlideRepaintPaused() { RepaintPausedImpl(); }

void GlideApplySettings() {
    g_fboDirty = true;
    ApplyDrawDistanceAndLod();
    ApplyThermalPolarityRouting();
}

void GlideNotifyPlayerMainGunFired() {
    g_lastPlayerShotTick = mem<int32_t>(addr::g_GameTicks);
}

void GlideGLInstallHooks() {
    int views = 0, walls = 0;
    for (uint32_t site : {0x43539F, 0x435C19, 0x4367DF, 0x436F5A, 0x4373EA, 0x437937})
        views += InstallCallVerified(site, addr::DrawWorld, reinterpret_cast<void*>(&HookDrawWorld));
    InstallCallVerified(0x435C00, 0x446EC0, reinterpret_cast<void*>(&HookGpsDrawSky));
    for (uint32_t site : {0x443E6E, 0x443F79, 0x443FA5, 0x4440A7, 0x4440DF, 0x4441EA, 0x444216, 0x444314})
        walls += InstallCallVerified(site, addr::DrawTreeWall, reinterpret_cast<void*>(&HookTreeWall));
    walls += InstallCallVerified(0x443B35, 0x443100, reinterpret_cast<void*>(&HookScenery));
    g_hooksReady = views == 6 && walls == 9;
    InstallCallVerified(0x43F70A, 0x43F300, reinterpret_cast<void*>(&HookCanopyHeight));
    InstallCallVerified(0x439809, 0x4503B0, reinterpret_cast<void*>(&HookMoon));
    InstallCallVerified(0x43967B, 0x44D890, reinterpret_cast<void*>(&Thunk_DrawStar));
    if (!InstallCallVerified(0x44D870, 0x4129B0, reinterpret_cast<void*>(&HookModelLine)))
        LogPrintf("[GLIDE-GL] Antennas: hook skipped\n");
    bool muzzleHookOk = InstallCallVerified(addr::CallFireWeaponMuzzle, addr::SpawnSmokeEffect,
                                            reinterpret_cast<void*>(&Hook_FireWeaponMuzzleSmoke));
    InstallCallVerified(0x42DBEC, 0x44EF10, reinterpret_cast<void*>(&Hook_WreckBurstLength));
    LogPrintf("[FOLIAGE] World hooks %d/6, wall hooks %d/9, muzzleSmoke=%s, %s\n",
              views, walls, muzzleHookOk ? "OK" : "SKIP", g_hooksReady ? "OK" : "stock fallback");
    InstallJump(addr::LoadGlide2x,           reinterpret_cast<void*>(&Hook_LoadGlide2x));
    InstallCall(addr::D3DInitCallSite,       reinterpret_cast<void*>(&Hook_D3DInitRedirect));
    InstallJump(addr::ClassifyFrustumVertex, reinterpret_cast<void*>(&Thunk_ClassifyFrustumVertex));
    InstallJump(addr::Project3DVertex,       reinterpret_cast<void*>(&Thunk_Project3DVertex));
    int decals = 0;
    for (uint32_t site : {0x442480, 0x443065, 0x44331F, 0x4435AF, 0x4435BC, 0x4435C9, 0x4435D9, 0x44474A})
        decals += InstallCallVerified(site, 0x4423F0, reinterpret_cast<void*>(&Thunk_ClassifyDecalVertex));
    // The triangle path clips at 0x400 instead of 0x200 like the others (operand of the mov at 0x442709).
    if (mem<int32_t>(0x44270F) == 0x400) WriteBytes(0x44270F, &kDecalClipNear, sizeof(kDecalClipNear));
    LogPrintf("[GLIDE-GL] Road near clip hooks %d/8\n", decals);
    InstallJump(addr::Patch3dzCullTail,      reinterpret_cast<void*>(&Thunk_Cull3dzTail));
    // In 0x432FF0 (Glide polygon submit), after the near-Z clip pass at 0x433143, skip the 4
    // hardcoded +-45 deg (|x|<=z, |y|<=z) 3D clip loops that slice/drop close-by tanks in the
    // outer ~11% of 21:9 Hor+ views. OpenGL hardware clips projected float vertices cleanly.
    // 0x433143: mov ebp, ebx (89 DD); jmp 0x43361C (E9 D2 04 00 00); nop (90)
    static const uint8_t kSkipSideClipPatch[8] = {
        0x89, 0xDD, 0xE9, 0xD2, 0x04, 0x00, 0x00, 0x90
    };
    WriteBytes(addr::PatchGlidePolySideClip, kSkipSideClipPatch, sizeof(kSkipSideClipPatch));
    // Replace integer 640x480 vertex truncation at 0x424123..0x42415C (58 bytes) with true sub-pixel float XY!
    // Verify expected prologue `8B 0D FC 7E 4F 00` (`mov ecx, [g_ViewX]`) before patching.
    bool subpixelOk = false;
    static const uint8_t kExpectedSubpixel[6] = { 0x8B, 0x0D, 0xFC, 0x7E, 0x4F, 0x00 };
    if (std::memcmp(reinterpret_cast<const void*>(addr::PatchGlideSubpixelXY),
                    kExpectedSubpixel, sizeof(kExpectedSubpixel)) == 0) {
        uint8_t patch[58];
        std::memset(patch, 0x90, sizeof(patch));
        int32_t rel = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&Thunk_ProjectGlideXY) - (addr::PatchGlideSubpixelXY + 5));
        patch[0] = 0xE8; // call Thunk_ProjectGlideXY
        std::memcpy(&patch[1], &rel, 4);
        // Restore ecx = [esp+0x18] (stored to [esi-8] at 0x42415D) and flags from `cmp [g_NearZ], 0x1000` (used at 0x424163)
        static const uint8_t kTail[] = {
            0x8B, 0x4C, 0x24, 0x18,       // mov ecx, dword ptr [esp+0x18]
            0xA1, 0x88, 0x7E, 0x47, 0x00, // mov eax, dword ptr [0x477e88]
            0x3D, 0x00, 0x10, 0x00, 0x00  // cmp eax, 0x1000
        };
        std::memcpy(&patch[5], kTail, sizeof(kTail));
        subpixelOk = WriteBytes(addr::PatchGlideSubpixelXY, patch, sizeof(patch));
    }
    ExtendGlideDepth();
    ApplyDrawDistanceAndLod();
    ApplyThermalPolarityRouting();
    LogPrintf("[GLIDE-GL] LoadGlide2x, True Hor+ 3D, 64-bit frustum/3DZ cull, sub-pixel XY=%s, ultrawide poly clip & Extended Draw Distance/LOD hooks installed\n",
              subpixelOk ? "OK" : "SKIP");
}

void GlideGLShutdown() {
    WorldInfraShutdown();
    FoliageShutdown();
    if (g_msaaDepth) { gl::DeleteRenderbuffers(1, &g_msaaDepth); g_msaaDepth = 0; }
    for (auto& kv : g_texCache) {
        if (kv.second.glTex) glDeleteTextures(1, &kv.second.glTex);
    }
    g_texCache.clear();
    if (g_postFbo)   { gl::DeleteFramebuffers(1, &g_postFbo); g_postFbo = 0; }
    if (g_postTex)   { glDeleteTextures(1, &g_postTex); g_postTex = 0; }
    g_postW = g_postH = 0;
    if (g_tisProg)   { gl::DeleteProgram(g_tisProg); g_tisProg = 0; }
    if (g_gogglesProg) { gl::DeleteProgram(g_gogglesProg); g_gogglesProg = 0; }
    if (g_msaaFbo)   { gl::DeleteFramebuffers(1, &g_msaaFbo); g_msaaFbo = 0; }
    if (g_msaaRbo)   { gl::DeleteRenderbuffers(1, &g_msaaRbo); g_msaaRbo = 0; }
    if (g_lfbTex)    { glDeleteTextures(1, &g_lfbTex); g_lfbTex = 0; }
    if (g_glideProg) { gl::DeleteProgram(g_glideProg); g_glideProg = 0; }
    if (g_lfbProg)   { gl::DeleteProgram(g_lfbProg); g_lfbProg = 0; }
    if (g_sightProg) { gl::DeleteProgram(g_sightProg); g_sightProg = 0; }
    if (g_glideVbo)  { gl::DeleteBuffers(1, &g_glideVbo); g_glideVbo = 0; }
    if (g_glideVao)  { gl::DeleteVertexArrays(1, &g_glideVao); g_glideVao = 0; }
    g_glInited = false;
}

} // namespace m1
