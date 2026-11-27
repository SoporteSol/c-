#include "engine/audio/AudioEngine.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_FLAC
#define MA_NO_MP3
#define MA_NO_ENCODING
#define MA_NO_RESOURCE_MANAGER
#include "miniaudio.h"

#include <cmath>
#include <cstdint>

namespace eng {

struct AudioEngine::Impl {
    ma_device device{};
    bool      deviceInitialized = false;

    float     sampleRate    = 48000.0f;
    float     enginePhase   = 0.0f;
    float     subPhase      = 0.0f;
    float     sirenPhase    = 0.0f;
    float     noiseLp       = 0.0f;
    float     windLp        = 0.0f;
    uint32_t  rng           = 0x12345678u;

    uint32_t  seenImpactSeq = 0;
    float     impactEnv     = 0.0f;
    float     impactPhase   = 0.0f;

    uint32_t  seenStepSeq   = 0;
    float     stepEnv       = 0.0f;
    float     stepPhase     = 0.0f;

    uint32_t  seenGearSeq   = 0;
    float     gearEnv       = 0.0f;
};

namespace {

void OnAudioCallback(ma_device* pDevice, void* pOutput, const void*, ma_uint32 frameCount) {
    auto* engine = static_cast<AudioEngine*>(pDevice->pUserData);
    auto* out = static_cast<float*>(pOutput);
    if (engine && out) {
        engine->RenderPCM(out, static_cast<uint32_t>(frameCount));
    }
}

inline float NextWhiteNoise(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    uint32_t bits = (state >> 16) & 0xFFFFu;
    return (static_cast<float>(bits) / 32767.5f) - 1.0f;
}

} // namespace

AudioEngine::AudioEngine() = default;
AudioEngine::~AudioEngine() { Shutdown(); }

bool AudioEngine::Init() {
    m_impl = std::make_unique<Impl>();

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format   = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate        = 48000;
    cfg.dataCallback      = OnAudioCallback;
    cfg.pUserData         = this;

    if (ma_device_init(nullptr, &cfg, &m_impl->device) != MA_SUCCESS) {
        Log::Warn("miniaudio: no playback device initialized (running muted).");
        return false;
    }
    m_impl->deviceInitialized = true;
    m_impl->sampleRate = static_cast<float>(m_impl->device.sampleRate > 0 ? m_impl->device.sampleRate : 48000);

    if (ma_device_start(&m_impl->device) != MA_SUCCESS) {
        ma_device_uninit(&m_impl->device);
        m_impl->deviceInitialized = false;
        Log::Warn("miniaudio: failed to start audio device (running muted).");
        return false;
    }

    m_active = true;
    Log::Info("miniaudio v0.11.26 started (%d Hz stereo).", static_cast<int>(m_impl->sampleRate));
    return true;
}

void AudioEngine::Shutdown() {
    m_active = false;
    if (m_impl) {
        if (m_impl->deviceInitialized) {
            ma_device_uninit(&m_impl->device);
            m_impl->deviceInitialized = false;
        }
        m_impl.reset();
    }
}

void AudioEngine::Update(const AudioFrameState& s) {
    m_masterVol.store(Clamp(s.masterVolume, 0.0f, 1.0f), std::memory_order_relaxed);
    m_inVehicle.store(s.inVehicle ? 1 : 0, std::memory_order_relaxed);
    m_rpmNorm.store(Clamp(s.engineRpmNorm, 0.0f, 1.0f), std::memory_order_relaxed);
    m_throttle.store(Clamp(s.throttle, 0.0f, 1.0f), std::memory_order_relaxed);
    m_nitro.store(s.nitroActive ? 1 : 0, std::memory_order_relaxed);
    m_tireSlip.store(Clamp(s.tireSlip, 0.0f, 1.0f), std::memory_order_relaxed);
    m_speedNorm.store(Clamp(s.speedNorm, 0.0f, 1.0f), std::memory_order_relaxed);
    m_siren.store(Clamp(s.sirenIntensity, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioEngine::TriggerImpact(float strength01) {
    m_impactStrength.store(Clamp(strength01, 0.1f, 1.0f), std::memory_order_relaxed);
    m_impactSeq.fetch_add(1, std::memory_order_release);
}

void AudioEngine::TriggerFootstep(float strength01) {
    m_stepStrength.store(Clamp(strength01, 0.1f, 1.0f), std::memory_order_relaxed);
    m_stepSeq.fetch_add(1, std::memory_order_release);
}

void AudioEngine::TriggerGearShift() {
    m_gearSeq.fetch_add(1, std::memory_order_release);
}

void AudioEngine::RenderPCM(float* outStereo, uint32_t frameCount) {
    if (!m_impl) return;
    Impl& st = *m_impl;
    float sr = st.sampleRate;
    float invSr = 1.0f / sr;

    float vol      = m_masterVol.load(std::memory_order_relaxed);
    bool  inVeh    = (m_inVehicle.load(std::memory_order_relaxed) != 0);
    float rpm      = m_rpmNorm.load(std::memory_order_relaxed);
    float thr      = m_throttle.load(std::memory_order_relaxed);
    bool  nitro    = (m_nitro.load(std::memory_order_relaxed) != 0);
    float slip     = m_tireSlip.load(std::memory_order_relaxed);
    float spd      = m_speedNorm.load(std::memory_order_relaxed);
    float siren    = m_siren.load(std::memory_order_relaxed);

    uint32_t iSeq = m_impactSeq.load(std::memory_order_acquire);
    if (iSeq != st.seenImpactSeq) {
        st.seenImpactSeq = iSeq;
        st.impactEnv = m_impactStrength.load(std::memory_order_relaxed);
        st.impactPhase = 0.0f;
    }
    uint32_t sSeq = m_stepSeq.load(std::memory_order_acquire);
    if (sSeq != st.seenStepSeq) {
        st.seenStepSeq = sSeq;
        st.stepEnv = m_stepStrength.load(std::memory_order_relaxed);
        st.stepPhase = 0.0f;
    }
    uint32_t gSeq = m_gearSeq.load(std::memory_order_acquire);
    if (gSeq != st.seenGearSeq) {
        st.seenGearSeq = gSeq;
        st.gearEnv = 1.0f;
    }

    for (uint32_t i = 0; i < frameCount; ++i) {
        float white = NextWhiteNoise(st.rng);
        st.windLp = st.windLp * 0.985f + white * 0.015f;
        st.noiseLp = st.noiseLp * 0.84f + white * 0.16f;

        float mix = st.windLp * (0.045f + spd * 0.14f);

        // Vehicle engine + turbo + tire squeal
        if (inVeh) {
            float baseFreq = 26.0f + rpm * 155.0f;
            st.enginePhase += baseFreq * invSr;
            if (st.enginePhase >= 1.0f) st.enginePhase -= 1.0f;
            st.subPhase += (baseFreq * 0.5f) * invSr;
            if (st.subPhase >= 1.0f) st.subPhase -= 1.0f;

            float saw = st.enginePhase * 2.0f - 1.0f;
            float harm = sinf(st.enginePhase * kTwoPi) * 0.45f
                       + sinf(st.enginePhase * 2.0f * kTwoPi) * 0.30f
                       + sinf(st.subPhase * kTwoPi) * 0.40f
                       + saw * (0.14f + thr * 0.18f);
            float engGain = 0.09f + thr * 0.09f + rpm * 0.06f;
            mix += harm * engGain;

            if (nitro) {
                float whine = sinf(st.enginePhase * 9.5f * kTwoPi) * 0.06f + st.noiseLp * 0.10f;
                mix += whine;
            }
            if (st.gearEnv > 0.002f) {
                mix += st.noiseLp * st.gearEnv * 0.16f;
                st.gearEnv *= 0.996f;
            }
            if (slip > 0.08f) {
                float sq = sinf(st.sirenPhase * 1120.0f * kTwoPi * 0.02f + st.noiseLp * 2.0f) * 0.35f + white * 0.30f;
                mix += sq * Clamp((slip - 0.08f) * 1.15f, 0.0f, 0.45f) * 0.25f;
            }
        }

        // Police siren wail
        if (siren > 0.02f) {
            float lfo = 0.5f + 0.5f * sinf(st.sirenPhase * kTwoPi);
            float sirenFreq = Lerp(640.0f, 1180.0f, lfo);
            st.sirenPhase += 1.65f * invSr;
            if (st.sirenPhase >= 1.0f) st.sirenPhase -= 1.0f;
            float sirenTone = sinf(st.subPhase * (sirenFreq / 25.0f) * kTwoPi);
            mix += sirenTone * siren * 0.075f;
        } else {
            st.sirenPhase += invSr;
            if (st.sirenPhase >= 1.0f) st.sirenPhase -= 1.0f;
        }

        // Collision impact burst
        if (st.impactEnv > 0.002f) {
            float f = Lerp(45.0f, 130.0f, st.impactEnv);
            st.impactPhase += f * invSr;
            float thud = sinf(st.impactPhase * kTwoPi) * 0.65f + st.noiseLp * 0.75f;
            mix += thud * st.impactEnv * 0.42f;
            st.impactEnv *= 0.99925f;
        }

        // Footstep thud
        if (st.stepEnv > 0.002f) {
            st.stepPhase += 92.0f * invSr;
            float thump = sinf(st.stepPhase * kTwoPi) * 0.55f + st.noiseLp * 0.30f;
            mix += thump * st.stepEnv * 0.22f;
            st.stepEnv *= 0.9982f;
        }

        float sample = tanhf(mix * vol * 1.15f);
        outStereo[i * 2 + 0] = sample;
        outStereo[i * 2 + 1] = sample;
    }
}

} // namespace eng
