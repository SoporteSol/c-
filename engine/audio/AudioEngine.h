#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace eng {

struct AudioFrameState {
    float masterVolume   = 0.70f;
    bool  inVehicle      = false;
    float engineRpmNorm  = 0.12f; // 0..1
    float throttle       = 0.0f;
    bool  nitroActive    = false;
    float tireSlip       = 0.0f;  // 0..1
    float speedNorm      = 0.0f;  // 0..1
    float sirenIntensity = 0.0f;  // 0..1
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool Init();
    void Shutdown();

    void Update(const AudioFrameState& state);
    void TriggerImpact(float strength01);
    void TriggerFootstep(float strength01 = 0.5f);
    void TriggerGearShift();

    bool IsActive() const { return m_active; }

    // Invoked internally from miniaudio audio thread
    void RenderPCM(float* outStereo, uint32_t frameCount);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    bool                  m_active = false;

    std::atomic<float>    m_masterVol{0.70f};
    std::atomic<int>      m_inVehicle{0};
    std::atomic<float>    m_rpmNorm{0.12f};
    std::atomic<float>    m_throttle{0.0f};
    std::atomic<int>      m_nitro{0};
    std::atomic<float>    m_tireSlip{0.0f};
    std::atomic<float>    m_speedNorm{0.0f};
    std::atomic<float>    m_siren{0.0f};

    std::atomic<uint32_t> m_impactSeq{0};
    std::atomic<float>    m_impactStrength{0.0f};
    std::atomic<uint32_t> m_stepSeq{0};
    std::atomic<float>    m_stepStrength{0.5f};
    std::atomic<uint32_t> m_gearSeq{0};
};

} // namespace eng
