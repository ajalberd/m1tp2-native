#include "ricochet_sfx.h"
#include "common.h"
#include "spatial_audio.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace m1 {
namespace {

constexpr int kRate = 48000;
constexpr int kVoices = 3;
constexpr float kTwoPi = 6.2831853f;

SDL_AudioDeviceID g_dev = 0;
SDL_AudioStream* g_voices[kVoices] = {};
SDL_AudioStream* g_strikes[6] = {}; // bullets have their own voices, so a burst never cuts off a ricochet
bool g_triedInit = false;
uint32_t g_seed = 0x9E3779B9u;

float Rand01() {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return static_cast<float>(g_seed & 0xFFFFFFu) / 16777216.0f;
}
float RandRange(float a, float b) { return a + (b - a) * Rand01(); }

bool EnsureAudio() {
    if (g_dev) return true;
    if (g_triedInit) return false;
    g_triedInit = true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LogPrintf("[HITFX] ricochet audio unavailable: %s\n", SDL_GetError());
        return false;
    }
    SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, kRate };
    g_dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!g_dev) {
        LogPrintf("[HITFX] ricochet audio device failed: %s\n", SDL_GetError());
        return false;
    }
    int bound = 0;
    for (auto& v : g_voices) {
        v = SDL_CreateAudioStream(&spec, &spec);
        if (v && SDL_BindAudioStream(g_dev, v)) ++bound;
    }
    for (auto& v : g_strikes) {
        v = SDL_CreateAudioStream(&spec, &spec);
        if (v) SDL_BindAudioStream(g_dev, v);
    }
    SDL_ResumeAudioDevice(g_dev);
    g_seed ^= static_cast<uint32_t>(SDL_GetTicks());
    LogPrintf("[HITFX] ricochet audio ready (%d voices)\n", bound);
    return bound > 0;
}

// Equal-power stereo pan.
void PanGains(float p, float& l, float& r) {
    float a = (std::clamp(p, -1.f, 1.f) + 1.f) * (kTwoPi / 8.f);
    l = std::cos(a);
    r = std::sin(a);
}

// Schroeder-style reverb: parallel feedback combs (damped) into series allpasses, one set per channel
// with different delays so the tail is wide and decorrelated.
struct Comb {
    std::vector<float> buf; size_t pos = 0; float fb = 0, damp = 0, lp = 0;
    Comb(float ms, float feedback, float damping) : buf(std::max<size_t>(1, size_t(ms * kRate / 1000.f))), fb(feedback), damp(damping) {}
    float run(float x) {
        float y = buf[pos];
        lp = y + damp * (lp - y);
        buf[pos] = x + lp * fb;
        if (++pos == buf.size()) pos = 0;
        return y;
    }
};
struct Allpass {
    std::vector<float> buf; size_t pos = 0; float g = .5f;
    explicit Allpass(float ms) : buf(std::max<size_t>(1, size_t(ms * kRate / 1000.f))) {}
    float run(float x) {
        float b = buf[pos];
        float y = b - g * x;
        buf[pos] = x + g * b;
        if (++pos == buf.size()) pos = 0;
        return y;
    }
};
struct Reverb {
    std::vector<Comb> combs; std::vector<Allpass> aps;
    Reverb(const float* combMs, int nComb, float fb, float damp, const float* apMs, int nAp) {
        for (int i = 0; i < nComb; ++i) combs.emplace_back(combMs[i], fb, damp);
        for (int i = 0; i < nAp; ++i) aps.emplace_back(apMs[i]);
    }
    float run(float x) {
        float y = 0.f;
        for (auto& c : combs) y += c.run(x);
        y /= static_cast<float>(combs.size());
        for (auto& a : aps) y = a.run(y);
        return y;
    }
};

// internal: heard from the gunner's seat, through the armour: a deep ringing "klang" of the struck
// hull with the crew compartment's metallic reverb, and only a muffled, low whine as the round leaves.
// external: outside the vehicle: a brighter clang, an audible (still low) whine and a terrain slap-back.
void Synthesize(std::vector<float>& out, float pan, float gain, bool internal) {
    const float dur = internal ? RandRange(1.5f, 1.8f) : RandRange(1.3f, 1.6f);
    const int n = static_cast<int>(dur * kRate);
    out.assign(static_cast<size_t>(n) * 2, 0.f);

    // Hull ring: thick steel plate modes (inharmonic), low modes ring longest; detuned pairs beat.
    const float base = internal ? RandRange(118.f, 150.f) : RandRange(160.f, 210.f);
    const float ratio[6] = { 1.00f, 1.59f, 2.63f, 3.71f, 4.95f, 6.80f };
    const float amp[6]   = { .55f, .42f, .30f, .20f, .13f, .08f };
    float mf[6], mt[6], md[6];
    for (int k = 0; k < 6; ++k) {
        mf[k] = base * ratio[k] * RandRange(.96f, 1.04f);
        mt[k] = (internal ? .85f : .45f) / (1.f + .55f * k) * RandRange(.85f, 1.15f);
        md[k] = RandRange(.6f, 2.2f); // beat partner detune, Hz
    }
    const float thumpF = internal ? RandRange(55.f, 72.f) : RandRange(70.f, 90.f);

    // Whine: lower and duller than a textbook "pee-yow"; inside it is mostly felt through the hull.
    const float f0 = internal ? RandRange(1300.f, 1650.f) : RandRange(1800.f, 2300.f);
    const float f1 = internal ? RandRange(300.f, 420.f) : RandRange(420.f, 600.f);
    const float fallTau = RandRange(.20f, .32f);
    const float tumble = RandRange(18.f, 34.f);
    const float whineStart = RandRange(.025f, .045f);
    const float whineTau = RandRange(.26f, .38f);
    const float whineLevel = internal ? .22f : .38f;
    const float whineLp = internal ? .10f : .28f; // one-pole coefficient (~0.8 kHz inside, ~2.4 kHz outside)
    const float side = pan >= 0.f ? 1.f : -1.f;

    std::vector<float> dryL(n), dryR(n), wetIn(n);
    float phase = 0.f, wl1 = 0.f, wl2 = 0.f, nLp = 0.f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / kRate;
        float ring = 0.f;
        for (int k = 0; k < 6; ++k) {
            float e = std::exp(-t / mt[k]);
            ring += amp[k] * e * (std::sin(kTwoPi * mf[k] * t) + .6f * std::sin(kTwoPi * (mf[k] + md[k]) * t));
        }
        ring *= std::min(1.f, t / .0015f);
        float thump = std::exp(-t / .07f) * std::sin(kTwoPi * thumpF * t) * 1.1f;
        float w = Rand01() * 2.f - 1.f;
        nLp += (internal ? .12f : .3f) * (w - nLp);
        float crack = nLp * std::exp(-t / .012f) * 1.4f; // impact noise, darker inside

        float whine = 0.f;
        if (t >= whineStart) {
            float tw = t - whineStart;
            float f = f1 + (f0 - f1) * std::exp(-tw / fallTau);
            phase += kTwoPi * f / kRate;
            if (phase > kTwoPi) phase -= kTwoPi;
            float env = std::min(1.f, tw / .02f) * std::exp(-tw / whineTau);
            float am = .6f + .4f * std::sin(kTwoPi * tumble * tw);
            float raw = std::sin(phase) + .35f * std::sin(2.f * phase + .5f) + .25f * (Rand01() * 2.f - 1.f);
            wl1 += whineLp * (raw - wl1);
            wl2 += whineLp * (wl1 - wl2);
            whine = whineLevel * env * am * wl2 * 2.f;
        }

        float pl, pr, wlg, wrg;
        PanGains(pan * (internal ? .45f : .8f), pl, pr); // inside, the whole hull rings: less localised
        float drift = std::min(1.f, t / .8f);
        PanGains(pan + (side - pan) * .7f * drift, wlg, wrg);
        float body = .5f * ring + thump + crack;
        dryL[i] = body * pl + whine * wlg;
        dryR[i] = body * pr + whine * wrg;
        wetIn[i] = .5f * ring + .4f * crack + .6f * whine;
    }

    if (internal) {
        // Small steel room: short dense combs, long-ish ring (crew compartment ~2 m).
        const float cL[4] = { 7.3f, 9.1f, 11.7f, 13.9f }, cR[4] = { 7.9f, 9.7f, 12.3f, 14.6f };
        const float apL[2] = { 3.1f, 1.3f }, apR[2] = { 3.4f, 1.1f };
        Reverb rl(cL, 4, .86f, .35f, apL, 2), rr(cR, 4, .86f, .35f, apR, 2);
        for (int i = 0; i < n; ++i) {
            float wL = rl.run(wetIn[i]), wR = rr.run(wetIn[i]);
            out[2 * i]     = .55f * dryL[i] + .9f * wL;
            out[2 * i + 1] = .55f * dryR[i] + .9f * wR;
        }
    } else {
        // Outdoors: light diffuse tail plus two low-passed slap-backs off terrain/treelines.
        const float cL[4] = { 23.f, 29.f, 37.f, 43.f }, cR[4] = { 25.f, 31.f, 39.f, 46.f };
        const float apL[2] = { 5.f, 1.7f }, apR[2] = { 5.6f, 1.9f };
        Reverb rl(cL, 4, .62f, .55f, apL, 2), rr(cR, 4, .62f, .55f, apR, 2);
        const int e1 = int(RandRange(.11f, .16f) * kRate), e2 = int(RandRange(.24f, .34f) * kRate);
        float lpL = 0.f, lpR = 0.f;
        for (int i = 0; i < n; ++i) {
            float echoSrcL = (i >= e1 ? .38f * dryR[i - e1] : 0.f) + (i >= e2 ? .2f * dryL[i - e2] : 0.f);
            float echoSrcR = (i >= e1 ? .38f * dryL[i - e1] : 0.f) + (i >= e2 ? .2f * dryR[i - e2] : 0.f);
            lpL += .18f * (echoSrcL - lpL);
            lpR += .18f * (echoSrcR - lpR);
            float wL = rl.run(wetIn[i]), wR = rr.run(wetIn[i]);
            out[2 * i]     = .8f * dryL[i] + .35f * wL + lpL;
            out[2 * i + 1] = .8f * dryR[i] + .35f * wR + lpR;
        }
    }

    // Fade the tail and normalise so loudness is set by gain alone.
    float peak = 1e-6f;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    const int fadeN = kRate / 5;
    float scale = .72f * std::clamp(gain, 0.f, 1.f) / peak;
    for (int i = 0; i < n; ++i) {
        float f = i > n - fadeN ? static_cast<float>(n - i) / fadeN : 1.f;
        out[2 * i] *= scale * f;
        out[2 * i + 1] *= scale * f;
    }
}

// Recorded blows on steel (assets/armor_hits), one set of takes for each side of the armor.
constexpr int kTakes = 12;
std::vector<float> g_takes[2][kTakes];

bool LoadArmorHits() {
    static int state = 0;
    if (!state) {
        state = 1;
        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < kTakes; ++i) {
                char name[40];
                std::snprintf(name, sizeof name, "armor_hits\\%s_%02d.wav", side ? "in" : "out", i + 1);
                if (!SpatialLoadRecording(name, g_takes[side][i]) || g_takes[side][i].size() < 2) {
                    if (state == 1) LogPrintf("[HITFX] cannot load SOUND\\%s, using the game's own hit sound\n", name);
                    state = 2;
                }
            }
        if (state == 1) LogPrintf("[HITFX] armor hits loaded\n");
    }
    return state == 1;
}

void ArmorHit(std::vector<float>& out, float pan, float gain, bool internal) {
    static int last = -1;
    int k = int(Rand01() * (last < 0 ? kTakes : kTakes - 1)); // never the same take twice running
    if (last >= 0 && k >= last) ++k;
    last = k;
    const auto& p = g_takes[internal][k];
    const float speed = RandRange(.88f, 1.14f), level = std::clamp(gain, 0.f, 1.f) * RandRange(.35f, 1.f);
    const size_t wait = size_t(RandRange(0.f, .045f) * kRate), n = size_t((p.size() - 1) / speed);
    float pl, pr;
    PanGains(pan * (internal ? .6f : .85f), pl, pr);
    out.assign((wait + n) * 2, 0.f);
    for (size_t i = 0; i < n; ++i) {
        const float pos = i * speed;
        const size_t j = std::min(size_t(pos), p.size() - 2);
        const float s = (p[j] + (p[j + 1] - p[j]) * (pos - j)) * level;
        out[2 * (wait + i)] = s * pl;
        out[2 * (wait + i) + 1] = s * pr;
    }
}

template <size_t N, class Make> void Play(SDL_AudioStream* (&voices)[N], float pan, float gain, bool internal, Make make) {
    if (g_cfg.audioMute) return;
    gain *= std::clamp(g_cfg.audioMasterVol, 0.f, 1.f) * std::clamp(g_cfg.audioSfxVol, 0.f, 1.f);
    if (gain <= 0.005f || !EnsureAudio()) return;
    SDL_AudioStream* voice = nullptr;
    int leastQueued = 0x7FFFFFFF;
    for (auto* v : voices) {
        if (!v) continue;
        int q = SDL_GetAudioStreamQueued(v);
        if (q < leastQueued) { leastQueued = q; voice = v; }
    }
    if (!voice) return;
    if (leastQueued > 0) SDL_ClearAudioStream(voice); // all voices busy: steal the one nearest its end
    std::vector<float> buf;
    make(buf, pan, gain, internal);
    SDL_PutAudioStreamData(voice, buf.data(), static_cast<int>(buf.size() * sizeof(float)));
}

} // namespace

void RicochetPlay(float pan, float gain, bool internal) { Play(g_voices, pan, gain, internal, Synthesize); }
bool BulletStrikePlay(float pan, float gain, bool internal) {
    if (!LoadArmorHits()) return false;
    Play(g_strikes, pan, gain, internal, ArmorHit);
    return true;
}

void RicochetSetPaused(bool paused) {
    if (!g_dev) return;
    if (paused) SDL_PauseAudioDevice(g_dev); else SDL_ResumeAudioDevice(g_dev);
}

void RicochetShutdown() {
    for (auto& v : g_voices) {
        if (v) SDL_DestroyAudioStream(v);
        v = nullptr;
    }
    for (auto& v : g_strikes) {
        if (v) SDL_DestroyAudioStream(v);
        v = nullptr;
    }
    if (g_dev) SDL_CloseAudioDevice(g_dev);
    g_dev = 0;
}

} // namespace m1
