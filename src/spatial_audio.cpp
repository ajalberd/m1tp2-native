#include "spatial_audio.h"
#include "audio_mixer.h"
#include "common.h"
#include "patch.h"
#include <SDL3/SDL.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace m1 {
namespace {

constexpr int   kSampleRate   = 48000;
constexpr int   kSoundCount   = 32; // the 30 stock sounds and two single rounds
constexpr int   kMaxOneShots  = 40;
constexpr int   kItdRingSize  = 64;   // >= 30 samples max ITD + margin (power of 2)
constexpr int   kItdRingMask  = kItdRingSize - 1;
constexpr float kUnitsPerM    = 256.0f;
constexpr float kTwoPi        = 6.283185307f;

// Stock 3D audio entry points in M1TP2.exe (kept intact so runtime toggle OFF calls stock directly).
constexpr uint32_t kFnUpdateSound3D = 0x42B2E0; // (soundIdx, x, y, z, volPct, pitchPct)
constexpr uint32_t kFnPlayOneShot3D = 0x42B430; // (soundIdx, x, y, z)
constexpr uint32_t kFnStartLoop3D   = 0x42B4F0; // (soundIdx, x, y, z)
constexpr uint32_t kFnStopSound3D   = 0x42B590; // (soundIdx)
constexpr uint32_t kSoundTableAddr  = 0x487740; // 30 rows x 100 bytes; +0x14 = const char* filename, +0x1C = default vol%

constexpr uint32_t kPlayOneShotSites[] = {
    0x406803, 0x408DC9, 0x408F8F, 0x4165A6, 0x4168DD,
    0x418F84, 0x41C365, 0x41C501, 0x42DD06, 0x457F04
};
constexpr uint32_t kStartLoopSites[] = {
    0x446640, 0x446659, 0x4467B3, 0x44681C, 0x446913
};
constexpr uint32_t kUpdateLoopSites[] = {
    0x4466D9, 0x44677F, 0x4467E0, 0x4468CC, 0x44692D, 0x44698E
};
constexpr uint32_t kStopSoundSites[] = {
    0x4465E6, 0x4465FC, 0x4469A9, 0x4469CE, 0x4469F3, 0x446A05
};

using PlayOneShotFn = void(__cdecl*)(int32_t idx, int32_t x, int32_t y, int32_t z);
using StartLoopFn   = void(__cdecl*)(int32_t idx, int32_t x, int32_t y, int32_t z);
using UpdateSndFn   = void(__cdecl*)(int32_t idx, int32_t x, int32_t y, int32_t z, int32_t volPct, int32_t pitchPct);
using StopSndFn     = void(__cdecl*)(int32_t idx);

struct SoundClip {
    std::vector<float> pcm; // mono 48 kHz float [-1, 1]
    float defaultVol = 1.0f;
    bool loaded = false;
    bool tried  = false;
};

struct Voice {
    bool    active   = false;
    bool    looping  = false;
    int32_t soundIdx = -1;
    float   srcX = 0.f, srcY = 0.f, srcZ = 0.f; // meters
    float   volScale = 1.f;
    double  playPos  = 0.0;
    double  pitchStep = 1.0;
    int     delaySamples = 0; // speed-of-sound waiting counter
    uint64_t birthSeq = 0;

    // Per-voice DSP state
    float   airLpState    = 0.f;
    float   farLpState    = 0.f;
    float   smoothGainL   = 0.f;
    float   smoothGainR   = 0.f;
    float   itdRing[kItdRingSize] = {};
    int     itdWrite      = 0;

    void ResetDsp() {
        airLpState = farLpState = 0.f;
        smoothGainL = smoothGainR = 0.f;
        std::memset(itdRing, 0, sizeof(itdRing));
        itdWrite = 0;
    }
};

// Lightweight stereo feedback delay for interior metallic hull resonance and outdoor terrain slap-back.
struct StereoDelayBus {
    std::vector<float> bufL, bufR;
    size_t pos = 0;
    float lpL = 0.f, lpR = 0.f;
    int tap1 = 1, tap2 = 1;
    float fb = 0.f, damp = 0.25f;

    void Init(int maxSamples, int t1, int t2, float feedback, float lpAlpha) {
        bufL.assign(static_cast<size_t>(maxSamples), 0.f);
        bufR.assign(static_cast<size_t>(maxSamples), 0.f);
        pos = 0;
        lpL = lpR = 0.f;
        tap1 = std::clamp(t1, 1, maxSamples - 1);
        tap2 = std::clamp(t2, 1, maxSamples - 1);
        fb = feedback;
        damp = lpAlpha;
    }

    void Clear() {
        std::fill(bufL.begin(), bufL.end(), 0.f);
        std::fill(bufR.begin(), bufR.end(), 0.f);
        lpL = lpR = 0.f;
        pos = 0;
    }

    void Process(float inL, float inR, float& outL, float& outR) {
        const size_t n = bufL.size();
        if (n == 0) { outL = outR = 0.f; return; }
        size_t i1 = (pos + n - static_cast<size_t>(tap1)) % n;
        size_t i2 = (pos + n - static_cast<size_t>(tap2)) % n;
        // Cross-fed taps give wide stereo reflections
        float rawL = 0.65f * bufL[i1] + 0.35f * bufR[i2];
        float rawR = 0.65f * bufR[i1] + 0.35f * bufL[i2];
        lpL += damp * (rawL - lpL);
        lpR += damp * (rawR - lpR);
        bufL[pos] = inL + lpL * fb;
        bufR[pos] = inR + lpR * fb;
        if (++pos == n) pos = 0;
        outL = lpL;
        outR = lpR;
    }
};

std::mutex      g_mtx;
SDL_AudioStream* g_stream = nullptr;
bool            g_audioInitTried = false;
bool            g_audioReady = false;
bool            g_paused = false;
bool            g_wasEnabled = false;
uint64_t        g_seq = 1;
uint32_t        g_rng = 0x51A7A0D1u;

SoundClip       g_clips[kSoundCount];
Voice           g_oneShots[kMaxOneShots];
Voice           g_loops[kSoundCount]; // indexed by soundIdx for O(1) Update/Stop
SpatialListener g_listener;

// Aircraft heard as they pass. The game itself only plays the engine of the vehicle the camera follows.
constexpr int kMaxFlyers = 4;
struct Flyer {
    uint32_t id = 0;
    float    dist = 0.f, closing = 0.f; // meters, m/s
    uint32_t tick = 0;
    Voice    voice;
};
Flyer g_flyers[kMaxFlyers];
StereoDelayBus  g_interiorBus;
StereoDelayBus  g_exteriorBus;
// Cached drop-in crew intercom voice lines (Sound\tc_spotter\<name>).
struct VoiceClip {
    std::string name;
    SoundClip   clip;
};
std::vector<VoiceClip> g_voiceClips;
int    g_voiceIdx = -1;
size_t g_voicePos = 0;

std::atomic<int> g_statLoaded{0};
std::atomic<int> g_statOneShots{0};
std::atomic<int> g_statLoops{0};
std::atomic<int> g_statDelayed{0};

inline float RandUnit() {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return static_cast<float>(g_rng & 0xFFFFu) / 65536.0f;
}

inline float OnePoleAlpha(float cutoffHz) {
    float c = std::clamp(cutoffHz, 100.f, 22000.f);
    return 1.f - std::exp(-kTwoPi * c / static_cast<float>(kSampleRate));
}

static bool FileExistsA(const char* p) {
    DWORD a = GetFileAttributesA(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// Case-insensitive search for a WAV in Game\ or SOUND\ directories.
static bool ResolveWavPath(const char* filename, std::string& outPath) {
    if (!filename || !filename[0]) return false;
    const char* dirs[] = { "Game\\", "SOUND\\", "Dsg\\", "" };
    for (const char* d : dirs) {
        std::string cand = std::string(d) + filename;
        if (FileExistsA(cand.c_str())) {
            outPath = cand;
            return true;
        }
    }
    return false;
}

static bool LoadWavTo48kMono(const char* path, std::vector<float>& outPcm) {
    SDL_AudioSpec spec{};
    Uint8* buf = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV(path, &spec, &buf, &len) || !buf || len == 0) {
        return false;
    }

    // Convert arbitrary WAV format (8-bit U8, 16-bit S16, etc., mono/stereo) to 48 kHz mono float via SDL3!
    SDL_AudioSpec dstSpec{ SDL_AUDIO_F32, 1, kSampleRate };
    Uint8* dstBuf = nullptr;
    int dstLen = 0;
    bool ok = SDL_ConvertAudioSamples(&spec, buf, static_cast<int>(len), &dstSpec, &dstBuf, &dstLen);
    SDL_free(buf);
    if (!ok || !dstBuf || dstLen <= 0) {
        if (dstBuf) SDL_free(dstBuf);
        return false;
    }

    size_t count = static_cast<size_t>(dstLen) / sizeof(float);
    outPcm.resize(count);
    std::memcpy(outPcm.data(), dstBuf, count * sizeof(float));
    SDL_free(dstBuf);
    return !outPcm.empty();
}

static bool EnsureClipLoadedLocked(int32_t soundIdx) {
    if (soundIdx < 0 || soundIdx >= kSoundCount) return false;
    SoundClip& clip = g_clips[soundIdx];
    if (clip.tried) return clip.loaded;
    clip.tried = true;

    uint32_t row = kSoundTableAddr + static_cast<uint32_t>(SpatialStockSound(soundIdx)) * 100u;
    uint32_t strPtr = mem<uint32_t>(row + 0x14u);
    int32_t  defVol = mem<int32_t>(row + 0x1Cu);
    clip.defaultVol = (defVol > 0) ? SpatialVolPctToGain(defVol) : 1.0f;

    if (strPtr < 0x400000u || strPtr >= 0x600000u) return false;
    const char* fn = reinterpret_cast<const char*>(static_cast<uintptr_t>(strPtr));
    std::string path;
    if (!ResolveWavPath(fn, path)) {
        LogPrintf("[AUDIO3D] Missing WAV for sound %d (%s), will fall back to stock\n", soundIdx, fn);
        return false;
    }
    if (!LoadWavTo48kMono(path.c_str(), clip.pcm)) {
        LogPrintf("[AUDIO3D] Failed to decode WAV %s: %s\n", path.c_str(), SDL_GetError());
        return false;
    }
    if (soundIdx >= kSoundHeavyRound) {
        const size_t one = soundIdx == kSoundHeavyRound ? kSampleRate / 5 : kSampleRate * 12 / 100; // the time between rounds in the recording
        const size_t fade = one / 4;
        clip.pcm.resize(std::min(clip.pcm.size(), one));
        for (size_t i = 0; i < std::min(fade, clip.pcm.size()); ++i) clip.pcm[clip.pcm.size() - 1 - i] *= float(i) / fade;
    }
    // Gently normalize under-mastered weapon/blast WAVs (e.g. Tankfire.wav has only 0.469 peak vs boom1's 1.00)
    // and quiet allied diesel/tread loops (dieselidle=0.336, Tredlop2=0.523, truckLoop=0.500 vs M1 turbine=0.867)
    // so main guns and allied Bradleys have balanced presence without clipping.
    const SpatialCategory cat = SpatialClassifySound(soundIdx);
    if (cat == SpatialCategory::HeavyBlast || cat == SpatialCategory::Autocannon ||
        cat == SpatialCategory::SmallArms || cat == SpatialCategory::Missile) {
        float peak = 0.f;
        for (float s : clip.pcm) peak = std::max(peak, std::fabs(s));
        if (peak > 0.05f && peak < 0.78f) {
            float boost = std::min(0.88f / peak, 1.90f);
            for (float& s : clip.pcm) s *= boost;
        }
    } else if (soundIdx == 19 || soundIdx == 20 || soundIdx == 26) {
        float peak = 0.f;
        for (float s : clip.pcm) peak = std::max(peak, std::fabs(s));
        if (peak > 0.05f && peak < 0.72f) {
            float boost = std::min(0.78f / peak, 2.20f);
            for (float& s : clip.pcm) s *= boost;
        }
    }
    clip.loaded = true;
    g_statLoaded.fetch_add(1, std::memory_order_relaxed);
    return true;
}

static void MixVoiceBlock(Voice& v, const SoundClip& clip, const SpatialListener& L,
                          float* outLR, float* intBusLR, float* extBusLR, int frames) {
    if (!v.active || !clip.loaded || clip.pcm.empty()) return;

    // Speed-of-sound propagation delay countdown (listener still updates in real time!).
    if (v.delaySamples > 0) {
        if (v.delaySamples >= frames) {
            v.delaySamples -= frames;
            return;
        }
        int skip = v.delaySamples;
        v.delaySamples = 0;
        outLR    += skip * 2;
        intBusLR += skip * 2;
        extBusLR += skip * 2;
        frames   -= skip;
    }

    SpatialParams sp = SpatialComputeParams(L, v.srcX, v.srcY, v.srcZ,
                                            v.soundIdx, v.volScale, v.looping);

    // Smooth per-block gain changes to eliminate zipper noise while slewing the turret rapidly.
    const float gStepL = (sp.gainL - v.smoothGainL) / static_cast<float>(std::max(1, frames));
    const float gStepR = (sp.gainR - v.smoothGainR) / static_cast<float>(std::max(1, frames));
    float curGainL = v.smoothGainL;
    float curGainR = v.smoothGainR;
    v.smoothGainL = sp.gainL;
    v.smoothGainR = sp.gainR;

    const float airAlpha = OnePoleAlpha(sp.airCutoffHz);
    const float farAlpha = OnePoleAlpha(sp.farEarCutoffHz);
    const float* pcm = clip.pcm.data();
    const size_t pcmLen = clip.pcm.size();

    // If completely silent and not looping, still advance playPos so the voice finishes naturally.
    const bool audible = (sp.gainL > 1e-4f || sp.gainR > 1e-4f || curGainL > 1e-4f || curGainR > 1e-4f);
    if (!audible) {
        v.playPos += v.pitchStep * static_cast<double>(frames);
        if (v.looping) {
            if (pcmLen > 0) v.playPos = std::fmod(v.playPos, static_cast<double>(pcmLen));
        } else if (v.playPos >= static_cast<double>(pcmLen)) {
            v.active = false;
        }
        return;
    }

    for (int i = 0; i < frames; ++i) {
        size_t idx0 = static_cast<size_t>(v.playPos);
        if (idx0 >= pcmLen) {
            if (v.looping) {
                v.playPos = std::fmod(v.playPos, static_cast<double>(pcmLen));
                idx0 = static_cast<size_t>(v.playPos);
            } else {
                v.active = false;
                break;
            }
        }
        size_t idx1 = idx0 + 1;
        if (idx1 >= pcmLen) idx1 = v.looping ? 0 : (pcmLen - 1);
        float frac = static_cast<float>(v.playPos - static_cast<double>(idx0));
        float sample = pcm[idx0] + (pcm[idx1] - pcm[idx0]) * frac;
        v.playPos += v.pitchStep;

        // 1. Air absorption + rear pinna + interior armor low-pass.
        v.airLpState += airAlpha * (sample - v.airLpState);
        float mono = v.airLpState;

        // 2. Write into tiny ITD fractional delay ring buffer.
        v.itdRing[v.itdWrite] = mono;

        auto readDelay = [&](float dSamp) -> float {
            if (dSamp <= 0.01f) return mono;
            float rPos = static_cast<float>(v.itdWrite) - dSamp;
            while (rPos < 0.f) rPos += static_cast<float>(kItdRingSize);
            int r0 = static_cast<int>(rPos) & kItdRingMask;
            int r1 = (r0 + 1) & kItdRingMask;
            float rf = rPos - std::floor(rPos);
            return v.itdRing[r0] + (v.itdRing[r1] - v.itdRing[r0]) * rf;
        };

        float sL = readDelay(sp.itdSamplesL);
        float sR = readDelay(sp.itdSamplesR);

        // 3. Far-ear head-shadow low-pass filter.
        if (sp.farIsLeft) {
            v.farLpState += farAlpha * (sL - v.farLpState);
            sL = v.farLpState;
        } else {
            v.farLpState += farAlpha * (sR - v.farLpState);
            sR = v.farLpState;
        }

        v.itdWrite = (v.itdWrite + 1) & kItdRingMask;

        curGainL += gStepL;
        curGainR += gStepR;
        float outL = sL * curGainL;
        float outR = sR * curGainR;

        outLR[i * 2]     += outL;
        outLR[i * 2 + 1] += outR;

        if (sp.interiorSend > 0.f) {
            intBusLR[i * 2]     += outL * sp.interiorSend;
            intBusLR[i * 2 + 1] += outR * sp.interiorSend;
        }
        if (sp.exteriorEchoSend > 0.f) {
            extBusLR[i * 2]     += outL * sp.exteriorEchoSend;
            extBusLR[i * 2 + 1] += outR * sp.exteriorEchoSend;
        }
    }
}

static void SDLCALL AudioStreamCallback(void* /*userdata*/, SDL_AudioStream* stream,
                                        int additionalAmount, int /*totalAmount*/) {
    if (additionalAmount <= 0) return;
    int totalFrames = additionalAmount / static_cast<int>(2 * sizeof(float));
    if (totalFrames <= 0) return;

    constexpr int kChunk = 256;
    float mixBuf[kChunk * 2];
    float intBuf[kChunk * 2];
    float extBuf[kChunk * 2];

    while (totalFrames > 0) {
        int n = std::min(totalFrames, kChunk);
        std::memset(mixBuf, 0, static_cast<size_t>(n) * 2 * sizeof(float));
        std::memset(intBuf, 0, static_cast<size_t>(n) * 2 * sizeof(float));
        std::memset(extBuf, 0, static_cast<size_t>(n) * 2 * sizeof(float));

        int nOneShots = 0, nLoops = 0, nDelayed = 0;
        {
            std::lock_guard<std::mutex> lock(g_mtx);
            const SpatialListener L = g_listener;
            if (!g_paused && g_cfg.spatialAudio3D && !g_cfg.audioMute) {
                for (int i = 0; i < kMaxOneShots; ++i) {
                    Voice& v = g_oneShots[i];
                    if (!v.active) continue;
                    if (v.delaySamples > 0) ++nDelayed;
                    else ++nOneShots;
                    if (v.soundIdx >= 0 && v.soundIdx < kSoundCount)
                        MixVoiceBlock(v, g_clips[v.soundIdx], L, mixBuf, intBuf, extBuf, n);
                }
                for (int i = 0; i < kSoundCount; ++i) {
                    Voice& v = g_loops[i];
                    if (!v.active) continue;
                    ++nLoops;
                    MixVoiceBlock(v, g_clips[i], L, mixBuf, intBuf, extBuf, n);
                }
                for (Flyer& f : g_flyers) {
                    if (!f.voice.active) continue;
                    ++nLoops;
                    MixVoiceBlock(f.voice, g_clips[f.voice.soundIdx], L, mixBuf, intBuf, extBuf, n);
                    if (f.voice.volScale == 0.f && f.voice.smoothGainL == 0.f) f.voice.active = false; // faded out
                }
                // Process global interior metallic resonance & outdoor terrain slap-back echo.
                for (int i = 0; i < n; ++i) {
                    float iL = 0.f, iR = 0.f, eL = 0.f, eR = 0.f;
                    g_interiorBus.Process(intBuf[i * 2], intBuf[i * 2 + 1], iL, iR);
                    g_exteriorBus.Process(extBuf[i * 2], extBuf[i * 2 + 1], eL, eR);
                    float sL = mixBuf[i * 2]     + iL + eL;
                    float sR = mixBuf[i * 2 + 1] + iR + eR;
                    if (g_voiceIdx >= 0 && g_voiceIdx < static_cast<int>(g_voiceClips.size())) {
                        const auto& pcm = g_voiceClips[g_voiceIdx].clip.pcm;
                        if (g_voicePos < pcm.size()) {
                            float vg = std::clamp(g_cfg.audioMasterVol, 0.f, 1.f) *
                                       (AudioCrewMuted() ? 0.f : std::clamp(g_cfg.audioVoiceVol, 0.f, 1.f));
                            float vs = pcm[g_voicePos++] * vg;
                            sL += vs;
                            sR += vs;
                        } else {
                            g_voiceIdx = -1;
                            g_voicePos = 0;
                        }
                    }
                    // Gentle soft-clipping limiter so dense barrages stay punchy with zero harsh digital clipping.
                    mixBuf[i * 2]     = std::tanh(sL);
                    mixBuf[i * 2 + 1] = std::tanh(sR);
                }
            }
        }
        g_statOneShots.store(nOneShots, std::memory_order_relaxed);
        g_statLoops.store(nLoops, std::memory_order_relaxed);
        g_statDelayed.store(nDelayed, std::memory_order_relaxed);

        SDL_PutAudioStreamData(stream, mixBuf, n * 2 * static_cast<int>(sizeof(float)));
        totalFrames -= n;
    }
}

static bool EnsureAudioDeviceLocked() {
    if (g_audioReady) return true;
    if (g_audioInitTried) return false;
    g_audioInitTried = true;

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LogPrintf("[AUDIO3D] SDL_INIT_AUDIO failed: %s\n", SDL_GetError());
        return false;
    }

    // Interior: short metallic steel-box taps (~8.7 ms / 13.1 ms), bright-damped.
    g_interiorBus.Init(2048, static_cast<int>(0.0087f * kSampleRate),
                       static_cast<int>(0.0131f * kSampleRate), 0.52f, 0.35f);
    // Exterior: terrain/treeline slap-back echoes (~175 ms / 315 ms), low-passed.
    g_exteriorBus.Init(24000, static_cast<int>(0.175f * kSampleRate),
                       static_cast<int>(0.315f * kSampleRate), 0.32f, 0.16f);

    SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, kSampleRate };
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, AudioStreamCallback, nullptr);
    if (!g_stream) {
        LogPrintf("[AUDIO3D] SDL_OpenAudioDeviceStream failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(g_stream);
    g_audioReady = true;
    LogPrintf("[AUDIO3D] 48 kHz binaural 3D spatial audio engine online (40 one-shot + 30 loop slots)\n");
    return true;
}

static void StopAllMpsLoops() {
    auto stopFn = reinterpret_cast<StopSndFn>(kFnStopSound3D);
    static const int32_t kLoopIds[] = { 16, 17, 18, 19, 20, 21, 22, 26 };
    for (int32_t id : kLoopIds) stopFn(id);
}

static void ClearSpatialVoicesLocked() {
    for (auto& v : g_oneShots) v.active = false;
    for (auto& v : g_loops) v.active = false;
    for (auto& f : g_flyers) f = Flyer{};
    g_interiorBus.Clear();
    g_exteriorBus.Clear();
}

static float FlyerVolume(int32_t sound) {
    return g_clips[sound].defaultVol * (sound == 21 ? 1.8f : 1.f); // jets have to cut through gunfire
}

// Gives the nearest aircraft an engine voice each.
static void UpdateFlyersLocked(const SpatialListener& L) {
    constexpr uint32_t kFollowing = 0x4C9514, kFollowedId = 0x4C9518; // the vehicle whose engine the game plays
    constexpr uint32_t kUnitLoop = 0x480650;                          // 12 bytes a unit: its loop sound
    struct Heard { uint32_t id; int32_t sound; float x, y, z, dist; };
    Heard near4[kMaxFlyers + 1];
    int count = 0;
    const uint32_t followed = mem<int32_t>(kFollowing) ? mem<uint32_t>(kFollowedId) : 0;
    const int n = std::clamp(mem<int32_t>(addr::g_ObjectCount), 0, 512);
    for (int i = 0; i < n; ++i) {
        const uint32_t p = mem<uint32_t>(addr::g_ObjectSlots + 4 * i);
        if (p < 0x10000 || p >= 0x80000000) continue;
        const int32_t type = mem<int32_t>(p + 0x38);
        if (type != 9 && type != 14) continue;
        const uint32_t td = mem<uint32_t>(p + 0x288);
        const int32_t unit = mem<int32_t>(p + 0x74);
        if (td < 0x10000 || td >= 0x80000000 || !mem<uint8_t>(td + 0x30) || unit < 55 || unit > 71) continue;
        Heard h{ mem<uint32_t>(p), mem<int32_t>(kUnitLoop + 12 * unit), mem<int32_t>(p + 0x40) / kUnitsPerM,
                 mem<int32_t>(p + 0x44) / kUnitsPerM, mem<int32_t>(p + 0x48) / kUnitsPerM, 0.f };
        if (h.id == followed || (h.sound != 21 && h.sound != 22)) continue;
        h.dist = std::sqrt((h.x - L.x) * (h.x - L.x) + (h.y - L.y) * (h.y - L.y) + (h.z - L.z) * (h.z - L.z));
        if (h.dist >= 2600.f) continue;
        int at = count;
        while (at > 0 && near4[at - 1].dist > h.dist) { near4[at] = near4[at - 1]; --at; }
        near4[at] = h;
        count = std::min(count + 1, kMaxFlyers);
    }

    const uint32_t tick = mem<uint32_t>(addr::g_GameTicks);
    bool placed[kMaxFlyers] = {};
    for (Flyer& f : g_flyers) {
        int k = 0;
        while (k < count && (placed[k] || near4[k].id != f.id)) ++k;
        if (!f.voice.active || k == count) { f.voice.volScale = 0.f; continue; }
        const Heard& h = near4[k];
        placed[k] = true;
        const uint32_t dt = tick - f.tick;
        if (dt) {
            // A jump means the camera cut to another place, not a fast aircraft.
            const float speed = (f.dist - h.dist) * 100.f / dt;
            if (dt < 100 && std::fabs(speed) < 400.f) f.closing += (speed - f.closing) * std::min(1.f, dt / 15.f);
            f.dist = h.dist;
            f.tick = tick;
        }
        f.voice.srcX = h.x; f.voice.srcY = h.y; f.voice.srcZ = h.z;
        f.voice.volScale = FlyerVolume(h.sound);
        f.voice.pitchStep = SpatialDoppler(f.closing);
    }
    for (int k = 0; k < count; ++k) {
        if (placed[k] || !EnsureClipLoadedLocked(near4[k].sound)) continue;
        for (Flyer& f : g_flyers) {
            if (f.voice.active) continue;
            const Heard& h = near4[k];
            f = Flyer{ h.id, h.dist, 0.f, tick, Voice{} };
            f.voice.active = f.voice.looping = true;
            f.voice.soundIdx = h.sound;
            f.voice.srcX = h.x; f.voice.srcY = h.y; f.voice.srcZ = h.z;
            f.voice.volScale = FlyerVolume(h.sound);
            f.voice.playPos = g_clips[h.sound].pcm.size() * RandUnit(); // a pair must not play in step
            LogPrintf("[AUDIO3D] Aircraft %u heard at %.0f m\n", h.id, h.dist);
            break;
        }
    }
}

static void TriggerOneShotInternal(int32_t soundIdx, int32_t x, int32_t y, int32_t z,
                                   int32_t volPct, int32_t pitchPct) {
    if (!g_cfg.spatialAudio3D) {
        soundIdx = SpatialStockSound(soundIdx);
        reinterpret_cast<PlayOneShotFn>(kFnPlayOneShot3D)(soundIdx, x, y, z);
        if (volPct != 100 || pitchPct != 0)
            reinterpret_cast<UpdateSndFn>(kFnUpdateSound3D)(soundIdx, x, y, z, volPct, pitchPct);
        return;
    }

    bool fallbackStock = false;
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        if (!EnsureAudioDeviceLocked() || !EnsureClipLoadedLocked(soundIdx)) {
            fallbackStock = true;
        } else {
            const float sx = x / kUnitsPerM, sy = y / kUnitsPerM, sz = z / kUnitsPerM;
            const float dx = sx - g_listener.x, dy = sy - g_listener.y, dz = sz - g_listener.z;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const SpatialCategory cat = SpatialClassifySound(soundIdx);
            float refD = 30.f, maxD = 2000.f;
            SpatialCategoryRange(cat, refD, maxD);
            if (dist >= maxD) return; // beyond audible range

            // Find free slot or steal the oldest non-hull-impact voice.
            int pick = -1;
            uint64_t oldestSeq = ~0ull;
            for (int i = 0; i < kMaxOneShots; ++i) {
                if (!g_oneShots[i].active) { pick = i; break; }
                bool isProt = (g_oneShots[i].soundIdx == 13 || g_oneShots[i].soundIdx == 14) &&
                              g_oneShots[i].delaySamples == 0;
                uint64_t score = g_oneShots[i].birthSeq + (isProt ? 1000000ull : 0ull);
                if (score < oldestSeq) { oldestSeq = score; pick = i; }
            }
            if (pick < 0) pick = 0;

            Voice& v = g_oneShots[pick];
            v.ResetDsp();
            v.active   = true;
            v.looping  = false;
            v.soundIdx = soundIdx;
            v.srcX     = sx;
            v.srcY     = sy;
            v.srcZ     = sz;
            v.volScale = SpatialVolPctToGain(volPct) * g_clips[soundIdx].defaultVol;
            v.playPos  = 0.0;
            // Subtle natural pitch jitter (+-2.5%) when pitchPct == 0 to avoid comb-filtering on salvos.
            float basePitch = (pitchPct > 0) ? (pitchPct / 100.f) : (0.975f + 0.05f * RandUnit());
            v.pitchStep = std::clamp(static_cast<double>(basePitch), 0.35, 2.5);
            float delaySec = SpatialPropagationDelaySec(soundIdx, dist, false);
            v.delaySamples = static_cast<int>(delaySec * kSampleRate);
            v.birthSeq = ++g_seq;

            // Initialize smoothed gains immediately so attacks have zero ramp-up dulling.
            SpatialParams initSp = SpatialComputeParams(g_listener, sx, sy, sz, soundIdx, v.volScale, false);
            v.smoothGainL = initSp.gainL;
            v.smoothGainR = initSp.gainR;
        }
    }

    if (fallbackStock) {
        soundIdx = SpatialStockSound(soundIdx);
        reinterpret_cast<PlayOneShotFn>(kFnPlayOneShot3D)(soundIdx, x, y, z);
        if (volPct != 100 || pitchPct != 0)
            reinterpret_cast<UpdateSndFn>(kFnUpdateSound3D)(soundIdx, x, y, z, volPct, pitchPct);
    }
}

void __cdecl Hook_PlayOneShot3D(int32_t soundIdx, int32_t x, int32_t y, int32_t z) {
    TriggerOneShotInternal(soundIdx, x, y, z, 100, 0);
}

void __cdecl Hook_StartLoop3D(int32_t soundIdx, int32_t x, int32_t y, int32_t z) {
    if (!g_cfg.spatialAudio3D) {
        reinterpret_cast<StartLoopFn>(kFnStartLoop3D)(soundIdx, x, y, z);
        return;
    }
    bool fallbackStock = false;
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        if (!EnsureAudioDeviceLocked() || !EnsureClipLoadedLocked(soundIdx)) {
            fallbackStock = true;
        } else {
            Voice& v = g_loops[soundIdx];
            v.ResetDsp();
            v.active       = true;
            v.looping      = true;
            v.soundIdx     = soundIdx;
            v.srcX         = x / kUnitsPerM;
            v.srcY         = y / kUnitsPerM;
            v.srcZ         = z / kUnitsPerM;
            v.volScale     = g_clips[soundIdx].defaultVol;
            v.playPos      = 0.0;
            v.pitchStep    = 1.0;
            v.delaySamples = 0;
            v.birthSeq     = ++g_seq;
        }
    }
    if (fallbackStock) {
        reinterpret_cast<StartLoopFn>(kFnStartLoop3D)(soundIdx, x, y, z);
    }
}

void __cdecl Hook_UpdateSound3D(int32_t soundIdx, int32_t x, int32_t y, int32_t z,
                                int32_t volPct, int32_t pitchPct) {
    if (!g_cfg.spatialAudio3D) {
        reinterpret_cast<UpdateSndFn>(kFnUpdateSound3D)(soundIdx, x, y, z, volPct, pitchPct);
        return;
    }
    bool fallbackStock = false;
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        if (soundIdx < 0 || soundIdx >= kSoundCount || !g_audioReady || !g_clips[soundIdx].loaded) {
            fallbackStock = true;
        } else {
            Voice& v = g_loops[soundIdx];
            if (!v.active) {
                // If user toggled 3D Audio ON mid-mission while a loop was already running, start it seamlessly!
                v.ResetDsp();
                v.active   = true;
                v.looping  = true;
                v.soundIdx = soundIdx;
                v.playPos  = 0.0;
            }
            v.srcX = x / kUnitsPerM;
            v.srcY = y / kUnitsPerM;
            v.srcZ = z / kUnitsPerM;
            v.volScale = SpatialVolPctToGain(volPct);
            float p = (pitchPct > 0) ? (pitchPct / 100.f) : 1.0f;
            v.pitchStep = std::clamp(static_cast<double>(p), 0.35, 2.5);
        }
    }
    if (fallbackStock) {
        reinterpret_cast<UpdateSndFn>(kFnUpdateSound3D)(soundIdx, x, y, z, volPct, pitchPct);
    }
}

void __cdecl Hook_StopSound3D(int32_t soundIdx) {
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        if (soundIdx >= 0 && soundIdx < kSoundCount) {
            g_loops[soundIdx].active = false;
        }
    }
    // Always forward Stop to stock too so no stale MPSSNDR loop ever survives a toggle.
    reinterpret_cast<StopSndFn>(kFnStopSound3D)(soundIdx);
}

} // namespace

void SpatialAudioInstallHooks() {
    int nPlay = 0, nStart = 0, nUpd = 0, nStop = 0;
    for (uint32_t s : kPlayOneShotSites)
        if (InstallCallVerified(s, kFnPlayOneShot3D, reinterpret_cast<void*>(&Hook_PlayOneShot3D))) ++nPlay;
    for (uint32_t s : kStartLoopSites)
        if (InstallCallVerified(s, kFnStartLoop3D, reinterpret_cast<void*>(&Hook_StartLoop3D))) ++nStart;
    for (uint32_t s : kUpdateLoopSites)
        if (InstallCallVerified(s, kFnUpdateSound3D, reinterpret_cast<void*>(&Hook_UpdateSound3D))) ++nUpd;
    for (uint32_t s : kStopSoundSites)
        if (InstallCallVerified(s, kFnStopSound3D, reinterpret_cast<void*>(&Hook_StopSound3D))) ++nStop;

    g_wasEnabled = g_cfg.spatialAudio3D;
    LogPrintf("[AUDIO3D] Spatial 3D audio hooks installed (enabled=%d, play=%d/10 start=%d/5 upd=%d/6 stop=%d/6)\n",
              g_cfg.spatialAudio3D ? 1 : 0, nPlay, nStart, nUpd, nStop);
}

void SpatialAudioOnMissionStart() {
    std::lock_guard<std::mutex> lock(g_mtx);
    ClearSpatialVoicesLocked();
    if (g_cfg.spatialAudio3D) {
        EnsureAudioDeviceLocked();
        // Preload the most common combat SFX so the very first shell/shot has zero disk hitch.
        static const int32_t kPreload[] = { 0, 1, 2, 3, 4, 5, 7, 8, 13, 14, 16, 17, 18, 22, 25, 27 };
        for (int32_t id : kPreload) EnsureClipLoadedLocked(id);
    }
}

void SpatialAudioOnMissionEnd() {
    AudioFollowView(false);
    std::lock_guard<std::mutex> lock(g_mtx);
    ClearSpatialVoicesLocked();
}

bool SpatialLoadRecording(const char* name, std::vector<float>& pcm) {
    std::string path;
    char exe[MAX_PATH] = {}; // battles run with Game as the current directory
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    path = exe;
    path = path.substr(0, path.find_last_of('\\') + 1) + "SOUND\\" + name;
    return (FileExistsA(path.c_str()) || ResolveWavPath(name, path)) && LoadWavTo48kMono(path.c_str(), pcm);
}

void SpatialAudioUpdateListener() {
    AudioFollowView(true);
    SpatialListener L;
    L.x = mem<int32_t>(addr::g_CameraPosition + 0u) / kUnitsPerM;
    L.y = mem<int32_t>(addr::g_CameraPosition + 4u) / kUnitsPerM;
    L.z = mem<int32_t>(addr::g_CameraPosition + 8u) / kUnitsPerM;

    // Extract normalized right/up/forward from column-major Q14 camera matrix (zoom-scaled).
    const int16_t* c = reinterpret_cast<const int16_t*>(static_cast<uintptr_t>(addr::g_CameraMatrix));
    auto norm3 = [](float& x, float& y, float& z) -> bool {
        float l = std::sqrt(x * x + y * y + z * z);
        if (l < 1e-2f) return false;
        x /= l; y /= l; z /= l;
        return true;
    };
    float rx = c[0], ry = c[3], rz = c[6];
    float ux = c[1], uy = c[4], uz = c[7];
    float fx = c[2], fy = c[5], fz = c[8];
    if (norm3(rx, ry, rz) && norm3(fx, fy, fz)) {
        if (!norm3(ux, uy, uz)) { ux = 0.f; uy = 1.f; uz = 0.f; }
        L.rx = rx; L.ry = ry; L.rz = rz;
        L.ux = ux; L.uy = uy; L.uz = uz;
        L.fx = fx; L.fy = fy; L.fz = fz;
    } else {
        // Fallback to camera yaw at 0x4B0164 (32-bit BAM angle).
        double yaw = static_cast<double>(mem<int32_t>(0x4B0164u)) * (6.283185307179586 / 4294967296.0);
        float sy = static_cast<float>(std::sin(yaw));
        float cy = static_cast<float>(std::cos(yaw));
        L.fx = sy;  L.fy = 0.f; L.fz = cy;
        L.rx = cy;  L.ry = 0.f; L.rz = -sy;
        L.ux = 0.f; L.uy = 1.f; L.uz = 0.f;
    }

    int32_t view = mem<int32_t>(addr::g_CurrentView);
    L.buttonedUp = (view <= 5); // 0=TC,1=Gnr,2=Map,3=GPS,4=GAS,5=VisBlk; 6=Hatch,7=Binoculars,8=Chase/Ext
    L.mapView    = (view == 2); // F3 tactical map

    float master = g_cfg.audioMute ? 0.f : std::clamp(g_cfg.audioMasterVol, 0.f, 1.f);
    L.sfxGain    = master * std::clamp(g_cfg.audioSfxVol, 0.f, 1.f);
    L.engineGain = master * std::clamp(g_cfg.audioEngineVol, 0.f, 1.f);

    std::lock_guard<std::mutex> lock(g_mtx);
    g_listener = L;
    if (g_cfg.spatialAudio3D && g_audioReady && !g_paused) UpdateFlyersLocked(L);
}

void SpatialAudioSetPaused(bool paused) {
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        g_paused = paused;
    }
    if (g_stream) {
        if (paused) SDL_PauseAudioStreamDevice(g_stream);
        else        SDL_ResumeAudioStreamDevice(g_stream);
    }
}

void SpatialAudioOnSettingsChanged() {
    bool enabled = g_cfg.spatialAudio3D;
    if (enabled != g_wasEnabled) {
        g_wasEnabled = enabled;
        if (enabled) {
            StopAllMpsLoops();
            std::lock_guard<std::mutex> lock(g_mtx);
            EnsureAudioDeviceLocked();
        } else {
            std::lock_guard<std::mutex> lock(g_mtx);
            ClearSpatialVoicesLocked();
        }
        LogPrintf("[AUDIO3D] Spatial 3D audio switched %s\n", enabled ? "ON" : "OFF (stock MPSSNDR)");
    }
    SpatialAudioUpdateListener();
}

void SpatialAudioPlayOneShot(int32_t soundIdx, int32_t x, int32_t y, int32_t z,
                             int32_t volPct, int32_t pitchPct) {
    TriggerOneShotInternal(soundIdx, x, y, z, volPct, pitchPct);
}

// Cut the dead air stock clips carry at both ends so spliced words run together like speech.
static void TrimSilence(std::vector<float>& pcm) {
    float peak = 0.f;
    for (float s : pcm) peak = std::max(peak, std::fabs(s));
    const float floor = peak * 0.05f;
    size_t first = 0, last = pcm.size();
    while (first < last && std::fabs(pcm[first]) < floor) ++first;
    while (last > first && std::fabs(pcm[last - 1]) < floor) --last;
    const size_t pad = kSampleRate / 50; // 20 ms
    first = first > pad ? first - pad : 0;
    last  = std::min(last + pad, pcm.size());
    pcm   = std::vector<float>(pcm.begin() + first, pcm.begin() + last);
    const size_t fade = std::min<size_t>(kSampleRate / 200, pcm.size() / 2); // 5 ms, no splice clicks
    for (size_t i = 0; i < fade; ++i) {
        float g = static_cast<float>(i) / static_cast<float>(fade);
        pcm[i] *= g;
        pcm[pcm.size() - 1 - i] *= g;
    }
}

// Stock 8-bit clips and generated ones are mastered differently: bring both to one speech level.
static void LevelSpeech(std::vector<float>& pcm) {
    float peak = 0.f;
    double sum = 0.;
    for (float s : pcm) { peak = std::max(peak, std::fabs(s)); sum += double(s) * s; }
    if (pcm.empty() || peak < 0.01f) return;
    float rms  = static_cast<float>(std::sqrt(sum / static_cast<double>(pcm.size())));
    float gain = std::min(0.20f / rms, 0.95f / peak);
    for (float& s : pcm) s *= gain;
}

static bool LoadVoiceLine(const std::string& spec, std::vector<float>& out) {
    // Resolve relative to executable directory (battle CWD may be Game\).
    char exePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    while (len && exePath[len - 1] != '\\' && exePath[len - 1] != '/') --len;
    const std::string root(exePath, len);
    out.clear();
    if (spec.find('.') != std::string::npos) {
        for (const std::string& c : { root + "Sound\\tc_spotter\\" + spec, root + "tc_spotter\\" + spec })
            if (FileExistsA(c.c_str()) && LoadWavTo48kMono(c.c_str(), out)) break;
    } else {
        for (size_t at = 0; at < spec.size();) {
            size_t end = std::min(spec.find('+', at), spec.size());
            std::string path = root + "Game\\speech\\" + spec.substr(at, end - at) + ".wav";
            std::vector<float> word;
            if (!FileExistsA(path.c_str()) || !LoadWavTo48kMono(path.c_str(), word)) return false;
            TrimSilence(word);
            out.insert(out.end(), word.begin(), word.end());
            at = end + 1;
        }
    }
    LevelSpeech(out);
    return !out.empty();
}

bool SpatialAudioPlayVoiceFile(const char* spec) {
    if (!spec || !spec[0] || g_cfg.audioMute) return false;
    std::lock_guard<std::mutex> lock(g_mtx);
    if (!EnsureAudioDeviceLocked()) return false;
    int idx = -1;
    for (size_t i = 0; i < g_voiceClips.size(); ++i) {
        if (g_voiceClips[i].name == spec) { idx = static_cast<int>(i); break; }
    }
    if (idx < 0) {
        VoiceClip vc;
        vc.name = spec;
        vc.clip.tried  = true;
        vc.clip.loaded = LoadVoiceLine(vc.name, vc.clip.pcm);
        LogPrintf("[SPOTTER] Voice line %s: %s\n", spec, vc.clip.loaded ? "loaded" : "missing, stays silent");
        idx = static_cast<int>(g_voiceClips.size());
        g_voiceClips.push_back(std::move(vc));
    }
    if (!g_voiceClips[idx].clip.loaded) return false;
    g_voiceIdx = idx;
    g_voicePos = 0;
    return true;
}

int32_t SpatialAudioVoiceTicksLeft() {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (g_voiceIdx < 0 || g_voiceIdx >= static_cast<int>(g_voiceClips.size())) return 0;
    size_t size = g_voiceClips[g_voiceIdx].clip.pcm.size();
    if (g_voicePos >= size) return 0;
    return static_cast<int32_t>((size - g_voicePos) * 100 / kSampleRate) + 1;
}

SpatialAudioStats SpatialAudioGetStats() {
    SpatialAudioStats s;
    s.active         = g_cfg.spatialAudio3D && g_audioReady;
    s.loadedWavs     = g_statLoaded.load(std::memory_order_relaxed);
    s.activeOneShots = g_statOneShots.load(std::memory_order_relaxed);
    s.activeLoops    = g_statLoops.load(std::memory_order_relaxed);
    s.queuedDelayed  = g_statDelayed.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(g_mtx);
    s.buttonedUp     = g_listener.buttonedUp;
    return s;
}

void SpatialAudioShutdown() {
    SDL_AudioStream* s = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        ClearSpatialVoicesLocked();
        s = g_stream;
        g_stream = nullptr;
        g_audioReady = false;
    }
    if (s) SDL_DestroyAudioStream(s);
}

} // namespace m1
