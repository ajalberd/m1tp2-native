#pragma once

namespace m1 {
namespace tis {

// Authentic late-Cold-War / 1990s M1IP & M1A2 TIS (Thermal Imaging System) post-process shader.
// Models the 180/200-row scanned HgCdTe linear detector array feeding a green-phosphor LED display:
//  - Consistent detector pixelation at both 3x and 10x zoom (no crisp 1440p thermal cheat)
//  - Horizontal LED scanlines + subtle horizontal analog scanout & phosphor bloom on hot targets
//  - Classic M1IP/GHPC green-phosphor tone ramp (deep dark-green ambient -> vivid emerald -> mint-white hot)
//  - Post-shot hot propellant-gas muzzle-blast flash & billowing thermal cloud blinding the optic
inline const char* kTisVS = R"GLSL(
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

inline const char* kTisFS = R"GLSL(
#version 330 core
in vec2 vUV;

uniform sampler2D uSceneTex;
uniform vec2  uUvMin;          // resolved sub-rect origin in uSceneTex (0..1)
uniform vec2  uUvSize;         // resolved sub-rect size in uSceneTex (0..1)
uniform vec2  uTexelSize;      // 1.0 / textureSize(uSceneTex)
uniform vec2  uViewPx;         // thermal viewport pixel dimensions (sw, sh)
uniform float uTimeSec;        // wall-clock seconds for subtle dynamic sensor noise
uniform float uShotAgeSec;     // >= 0.0 seconds since player main gun fired; < 0.0 when idle
uniform float uOcularStrength; // 1.0 full GPS/GAS eyepiece vignette, 0.30 small cockpit MFD
uniform float uDetectorRows;   // visible detector rows: 400 wide FOV (3x), 200 narrow FOV (10x)
uniform int   uBlackHot;       // 1 = BHOT: scene was rendered with the WHOT palette, invert only the display

out vec4 FragColor;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + vec2(1.0, 0.0));
    float c = hash12(i + vec2(0.0, 1.0));
    float d = hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbmSmoke(vec2 p) {
    float v = 0.0;
    float amp = 0.52;
    mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += amp * vnoise(p);
        p = rot * p * 2.07 + vec2(13.7, 7.3);
        amp *= 0.50;
    }
    return v;
}

float sampleHeat(vec2 localUV) {
    vec2 lo = uUvMin + uTexelSize * 0.5;
    vec2 hi = max(lo, uUvMin + uUvSize - uTexelSize * 0.5);
    vec2 uv = clamp(uUvMin + clamp(localUV, vec2(0.0), vec2(1.0)) * uUvSize, lo, hi);
    vec3 c = texture(uSceneTex, uv).rgb;
    return max(c.g, dot(c, vec3(0.299, 0.587, 0.114)));
}

vec3 phosphorRamp(float t) {
    t = clamp(t, 0.0, 1.35);
    vec3 c0 = vec3(0.003, 0.022, 0.006); // deep dark-green ambient floor
    vec3 c1 = vec3(0.012, 0.175, 0.042); // dark olive-emerald terrain/foliage
    vec3 c2 = vec3(0.045, 0.475, 0.125); // classic Abrams TIS mid-green
    vec3 c3 = vec3(0.180, 0.865, 0.320); // vivid glowing emerald warm target
    vec3 c4 = vec3(0.760, 1.000, 0.800); // hot mint-white engine / muzzle peak
    vec3 c5 = vec3(0.950, 1.000, 0.950); // saturated white-green bloom flash

    vec3 col = mix(c0, c1, smoothstep(0.00, 0.28, t));
    col      = mix(col, c2, smoothstep(0.28, 0.58, t));
    col      = mix(col, c3, smoothstep(0.58, 0.82, t));
    col      = mix(col, c4, smoothstep(0.82, 1.02, t));
    col      = mix(col, c5, smoothstep(1.02, 1.32, t));
    return col;
}

void main() {
    // M1IP / M1A2 TIS detector array: ~400 visible rows in wide FOV; the 10x narrow FOV magnifies the
    // same detector, so it shows ~200 coarser rows. Proportional horizontal cells.
    float aspect = max(0.5, uViewPx.x / max(1.0, uViewPx.y));
    float rows   = max(uDetectorRows, 72.0);
    float gridY  = clamp(min(rows, uViewPx.y * 0.55), 72.0, rows);
    float gridX  = floor(gridY * aspect * 1.15 + 0.5);
    vec2  grid   = vec2(gridX, gridY);

    vec2 cellIdx = floor(vUV * grid);
    vec2 cellUV  = (cellIdx + 0.5) / grid;
    vec2 cellStep = 1.0 / grid;

    // Gentle 3-tap horizontal analog scanout filter within the detector cell (reduces hard aliasing shimmer)
    float hC = sampleHeat(cellUV);
    float hL = sampleHeat(cellUV - vec2(cellStep.x * 0.42, 0.0));
    float hR = sampleHeat(cellUV + vec2(cellStep.x * 0.42, 0.0));
    float heat = 0.56 * hC + 0.22 * (hL + hR);

    // Subtle TIS contrast shaping so ambient foliage/hills stay readable while hot armor pops
    heat = clamp(pow(max(heat, 0.0), 1.06) * 1.06, 0.0, 1.0);

    // 8-tap phosphor halation / bloom on hot signatures (engines, wrecks, impacts, hot smoke)
    float bloom = 0.0;
    const vec2 kOffsets[8] = vec2[8](
        vec2( 1.4,  0.0), vec2(-1.4,  0.0),
        vec2( 0.0,  1.2), vec2( 0.0, -1.2),
        vec2( 2.8,  0.8), vec2(-2.8,  0.8),
        vec2( 2.8, -0.8), vec2(-2.8, -0.8)
    );
    const float kWeights[8] = float[8](
        0.18, 0.18, 0.14, 0.14, 0.09, 0.09, 0.09, 0.09
    );
    // Halo keeps the same on-screen size whatever the detector row count (tuned at 200 rows).
    vec2 bloomStep = cellStep * (gridY / 200.0);
    for (int i = 0; i < 8; ++i) {
        float sh = sampleHeat(cellUV + kOffsets[i] * bloomStep);
        bloom += max(0.0, sh - 0.48) * kWeights[i];
    }

    // Post-shot muzzle-blast thermal blinding: intense propellant flash + lingering billowing hot gas
    float shotFlash = 0.0;
    if (uShotAgeSec >= 0.0 && uShotAgeSec < 3.4) {
        float age = uShotAgeSec;
        // Phase 1 (0.00..0.24s): brief propellant flash & AGC surge from lower-center barrel line
        float flashEnv = exp(-age * 14.0) * smoothstep(-0.01, 0.02, age);
        float flashRadial = smoothstep(0.95, 0.05, length((cellUV - vec2(0.50, 0.36)) * vec2(0.85, 1.05)));
        shotFlash = flashEnv * (0.22 + 0.48 * flashRadial);

        // Phase 2 (0.04..3.10s): dense hot billowing emerald-mint smoke plume obscuring center sightline
        float smokeIn  = smoothstep(0.01, 0.16, age);
        float smokeOut = 1.0 - smoothstep(1.25, 3.10, age);
        float smokeEnv = smokeIn * smokeOut;

        // Quantized to cellUV so the blinding smoke itself renders through the pixelated TIS array
        vec2 windDrift = vec2(age * 0.20, -age * 0.26);
        vec2 p1 = cellUV * vec2(4.4 * aspect, 4.4) + windDrift * 2.2;
        vec2 p2 = cellUV * vec2(8.2 * aspect, 8.2) + windDrift * 3.8 + vec2(3.1, 5.4);
        float n1 = fbmSmoke(p1);
        float n2 = fbmSmoke(p2);
        float cloudTex = clamp(0.60 * n1 + 0.40 * n2, 0.0, 1.0);

        // Plume rises slightly and breaks into billowing hot lobes (keeps dark corners, never flat white)
        vec2 plumeCenter = vec2(0.50 + age * 0.03, 0.42 + age * 0.05);
        float plumeDist = length((cellUV - plumeCenter) * vec2(0.82, 1.02));
        float plumeShape = smoothstep(0.82 + age * 0.10, 0.12, plumeDist);

        float smokeDens = clamp(plumeShape * (0.45 + 0.90 * cloudTex) * smokeEnv * 1.18, 0.0, 0.94);
        // Hot emerald-lime billowing cloud with luminous bright cores (avoids harsh full-screen white flashbang)
        float smokeTemp = mix(0.80, 0.50, smoothstep(0.15, 2.40, age)) + (cloudTex - 0.42) * 0.34;
        smokeTemp = clamp(smokeTemp, 0.28, 0.96);

        // Obscure targets behind dense cloud (mix toward smokeTemp instead of letting hot targets punch cleanly through)
        heat  = mix(heat, smokeTemp, smokeDens);
        bloom += smokeDens * mix(0.16, 0.06, smoothstep(0.15, 2.20, age));
    }

    // Subtle M1IP detector electronics noise: slight fixed-pattern row variation + gentle live thermal grain
    float rowGain = (hash12(vec2(cellIdx.y, 17.3)) - 0.5) * 0.018;
    float frameTick = floor(uTimeSec * 24.0);
    float dynNoise = (hash12(cellIdx + vec2(frameTick * 7.13, frameTick * 3.71)) - 0.5) * 0.032;

    float totalHeat = heat + bloom * 0.95 + shotFlash * 0.85 + rowGain + dynNoise;
    // BHOT mirrors the WHOT image: cold sky reads bright emerald, soft-kneed below mint-white so
    // nothing glares, terrain mid-green, hot hulls/fires/blast gas and their bloom halos go dark.
    float display = totalHeat;
    if (uBlackHot != 0) {
        float x = 1.033 - 0.776 * totalHeat;
        const float kKnee = 0.74, kCap = 0.86;
        if (x > kKnee) x = kKnee + (kCap - kKnee) * (1.0 - exp(-(x - kKnee) / (kCap - kKnee)));
        display = max(x, 0.0);
    }
    vec3 col = phosphorRamp(display);

    // Crisp horizontal LED scanlines (~200 rows, ~20% dark inter-line gap matching GHPC M1IP)
    float scanWave = 0.5 + 0.5 * cos(vUV.y * grid.y * 6.2831853);
    float scanMod  = mix(0.79, 1.03, pow(scanWave, 0.65));
    col *= scanMod;

    // Soft circular ocular hood vignette near the outer perimeter
    vec2 centered = (vUV - 0.5) * vec2(1.04, 1.00);
    float rad = length(centered);
    float vig = 1.0 - smoothstep(0.56, 1.02, rad) * (0.86 * clamp(uOcularStrength, 0.0, 1.0));
    col *= vig;

    FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";

} // namespace tis
} // namespace m1
