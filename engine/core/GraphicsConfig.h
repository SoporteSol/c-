#pragma once

#include <cstdint>
#include <string>

namespace eng {

enum class GraphicsPreset : int {
    Low    = 0,
    Medium = 1,
    High   = 2,
    Ultra  = 3,
    Custom = 4
};

// RenderFlags bitmask shared with FrameCB.renderFlags.x
constexpr uint32_t RF_NORMAL_MAPS = 1u << 0;
constexpr uint32_t RF_IBL         = 1u << 1;
constexpr uint32_t RF_BLOOM       = 1u << 2;
constexpr uint32_t RF_FXAA        = 1u << 3;
constexpr uint32_t RF_VOLUMETRIC  = 1u << 4;

struct GraphicsConfig {
    GraphicsPreset preset       = GraphicsPreset::Medium;
    float renderScale           = 0.85f;  // 0.50 .. 1.25
    int   shadowMapRes          = 1024;   // 512 / 1024 / 2048 / 4096
    int   shadowCascades        = 2;      // 0 .. 3
    int   shadowPcfQuality      = 1;      // 0=1-tap, 1=4-tap, 2=9-tap
    int   ssaoQuality           = 1;      // 0=off, 1=half-res 8-tap, 2=full-res 16-tap
    bool  enableNormalMaps      = true;
    bool  enableIBL             = true;
    bool  enableBloom           = true;
    float bloomIntensity        = 0.62f;  // 0.0 .. 1.5
    bool  enableFXAA            = true;
    bool  enableVolumetric      = true;
    int   anisotropy            = 8;      // 1, 4, 8, 16
    float drawDistance          = 750.0f; // 250 .. 1400
    float roadWetness           = 0.65f;  // 0.0 .. 1.0
    float timeOfDay             = 17.2f;  // 0.0 .. 24.0 (17.2 = Miami golden sunset)
    bool  autoTimeCycle         = false;
    bool  vsync                 = false;
    int   fpsLimit              = 0;      // 0 (off), 30, 60, 120, 144
    float fovDegrees            = 66.0f;  // 55 .. 95
    float masterVolume          = 0.70f;  // 0.0 .. 1.0

    void Clamp();
    void ApplyPreset(GraphicsPreset p);
    void AutoSelectForAdapter(const std::string& gpuName);
    uint32_t BuildFeatureFlags() const;

    bool LoadFromFile(const std::string& path = "graphics_settings.ini");
    bool SaveToFile(const std::string& path = "graphics_settings.ini") const;
};

const char* PresetName(GraphicsPreset p);

} // namespace eng
