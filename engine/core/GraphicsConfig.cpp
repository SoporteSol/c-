#include "engine/core/GraphicsConfig.h"
#include "engine/core/Math.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace eng {

const char* PresetName(GraphicsPreset p) {
    switch (p) {
        case GraphicsPreset::Low:    return "Bajo (Rendimiento)";
        case GraphicsPreset::Medium: return "Medio (Equilibrado UHD)";
        case GraphicsPreset::High:   return "Alto (GPU Dedicada)";
        case GraphicsPreset::Ultra:  return "Ultra (Fotorrealista)";
        case GraphicsPreset::Custom: return "Personalizado";
    }
    return "Personalizado";
}

void GraphicsConfig::Clamp() {
    renderScale    = eng::Clamp(renderScale, 0.50f, 1.25f);
    if (shadowMapRes <= 640) shadowMapRes = 512;
    else if (shadowMapRes <= 1536) shadowMapRes = 1024;
    else if (shadowMapRes <= 3072) shadowMapRes = 2048;
    else shadowMapRes = 4096;
    shadowCascades   = ClampInt(shadowCascades, 0, 3);
    shadowPcfQuality = ClampInt(shadowPcfQuality, 0, 2);
    ssaoQuality      = ClampInt(ssaoQuality, 0, 2);
    bloomIntensity   = eng::Clamp(bloomIntensity, 0.0f, 1.5f);
    if (anisotropy <= 2) anisotropy = 1;
    else if (anisotropy <= 6) anisotropy = 4;
    else if (anisotropy <= 12) anisotropy = 8;
    else anisotropy = 16;
    drawDistance = eng::Clamp(drawDistance, 250.0f, 1400.0f);
    roadWetness  = eng::Clamp(roadWetness, 0.0f, 1.0f);
    while (timeOfDay < 0.0f) timeOfDay += 24.0f;
    while (timeOfDay >= 24.0f) timeOfDay -= 24.0f;
    fovDegrees   = eng::Clamp(fovDegrees, 55.0f, 95.0f);
    masterVolume = eng::Clamp(masterVolume, 0.0f, 1.0f);
}

void GraphicsConfig::ApplyPreset(GraphicsPreset p) {
    if (p == GraphicsPreset::Custom) {
        preset = p;
        return;
    }
    preset = p;
    switch (p) {
        case GraphicsPreset::Low:
            renderScale      = 0.75f;
            shadowMapRes     = 512;
            shadowCascades   = 1;
            shadowPcfQuality = 0;
            ssaoQuality      = 0;
            enableNormalMaps = true;
            enableIBL        = false;
            enableBloom      = false;
            bloomIntensity   = 0.35f;
            enableFXAA       = true;
            enableVolumetric = false;
            anisotropy       = 4;
            drawDistance     = 450.0f;
            break;
        case GraphicsPreset::Medium:
            renderScale      = 0.85f;
            shadowMapRes     = 1024;
            shadowCascades   = 2;
            shadowPcfQuality = 1;
            ssaoQuality      = 1;
            enableNormalMaps = true;
            enableIBL        = true;
            enableBloom      = true;
            bloomIntensity   = 0.62f;
            enableFXAA       = true;
            enableVolumetric = true;
            anisotropy       = 8;
            drawDistance     = 750.0f;
            break;
        case GraphicsPreset::High:
            renderScale      = 1.00f;
            shadowMapRes     = 2048;
            shadowCascades   = 3;
            shadowPcfQuality = 2;
            ssaoQuality      = 1;
            enableNormalMaps = true;
            enableIBL        = true;
            enableBloom      = true;
            bloomIntensity   = 0.65f;
            enableFXAA       = true;
            enableVolumetric = true;
            anisotropy       = 16;
            drawDistance     = 1050.0f;
            break;
        case GraphicsPreset::Ultra:
            renderScale      = 1.00f;
            shadowMapRes     = 4096;
            shadowCascades   = 3;
            shadowPcfQuality = 2;
            ssaoQuality      = 2;
            enableNormalMaps = true;
            enableIBL        = true;
            enableBloom      = true;
            bloomIntensity   = 0.72f;
            enableFXAA       = true;
            enableVolumetric = true;
            anisotropy       = 16;
            drawDistance     = 1350.0f;
            break;
        case GraphicsPreset::Custom:
            break;
    }
    Clamp();
}

void GraphicsConfig::AutoSelectForAdapter(const std::string& gpuName) {
    std::string low = gpuName;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (low.find("nvidia") != std::string::npos ||
        low.find("rtx") != std::string::npos ||
        low.find("gtx") != std::string::npos ||
        low.find("radeon rx") != std::string::npos ||
        low.find("arc") != std::string::npos) {
        ApplyPreset(GraphicsPreset::High);
    } else if (low.find("uhd") != std::string::npos ||
               low.find("hd graphics") != std::string::npos ||
               low.find("intel") != std::string::npos) {
        ApplyPreset(GraphicsPreset::Medium);
    } else {
        ApplyPreset(GraphicsPreset::Medium);
    }
}

uint32_t GraphicsConfig::BuildFeatureFlags() const {
    uint32_t f = 0;
    if (enableNormalMaps) f |= RF_NORMAL_MAPS;
    if (enableIBL)        f |= RF_IBL;
    if (enableBloom)      f |= RF_BLOOM;
    if (enableFXAA)       f |= RF_FXAA;
    if (enableVolumetric) f |= RF_VOLUMETRIC;
    return f;
}

bool GraphicsConfig::LoadFromFile(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) return false;

    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
            size_t i = 0;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
            s = s.substr(i);
        };
        trim(k);
        trim(v);
        try {
            if (k == "preset") preset = static_cast<GraphicsPreset>(std::stoi(v));
            else if (k == "renderScale") renderScale = std::stof(v);
            else if (k == "shadowMapRes") shadowMapRes = std::stoi(v);
            else if (k == "shadowCascades") shadowCascades = std::stoi(v);
            else if (k == "shadowPcfQuality") shadowPcfQuality = std::stoi(v);
            else if (k == "ssaoQuality") ssaoQuality = std::stoi(v);
            else if (k == "enableNormalMaps") enableNormalMaps = (std::stoi(v) != 0);
            else if (k == "enableIBL") enableIBL = (std::stoi(v) != 0);
            else if (k == "enableBloom") enableBloom = (std::stoi(v) != 0);
            else if (k == "bloomIntensity") bloomIntensity = std::stof(v);
            else if (k == "enableFXAA") enableFXAA = (std::stoi(v) != 0);
            else if (k == "enableVolumetric") enableVolumetric = (std::stoi(v) != 0);
            else if (k == "anisotropy") anisotropy = std::stoi(v);
            else if (k == "drawDistance") drawDistance = std::stof(v);
            else if (k == "roadWetness") roadWetness = std::stof(v);
            else if (k == "timeOfDay") timeOfDay = std::stof(v);
            else if (k == "autoTimeCycle") autoTimeCycle = (std::stoi(v) != 0);
            else if (k == "vsync") vsync = (std::stoi(v) != 0);
            else if (k == "fpsLimit") fpsLimit = std::stoi(v);
            else if (k == "fovDegrees") fovDegrees = std::stof(v);
            else if (k == "masterVolume") masterVolume = std::stof(v);
        } catch (...) {
        }
    }
    Clamp();
    return true;
}

bool GraphicsConfig::SaveToFile(const std::string& path) const {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << "preset=" << static_cast<int>(preset) << "\n";
    out << "renderScale=" << renderScale << "\n";
    out << "shadowMapRes=" << shadowMapRes << "\n";
    out << "shadowCascades=" << shadowCascades << "\n";
    out << "shadowPcfQuality=" << shadowPcfQuality << "\n";
    out << "ssaoQuality=" << ssaoQuality << "\n";
    out << "enableNormalMaps=" << (enableNormalMaps ? 1 : 0) << "\n";
    out << "enableIBL=" << (enableIBL ? 1 : 0) << "\n";
    out << "enableBloom=" << (enableBloom ? 1 : 0) << "\n";
    out << "bloomIntensity=" << bloomIntensity << "\n";
    out << "enableFXAA=" << (enableFXAA ? 1 : 0) << "\n";
    out << "enableVolumetric=" << (enableVolumetric ? 1 : 0) << "\n";
    out << "anisotropy=" << anisotropy << "\n";
    out << "drawDistance=" << drawDistance << "\n";
    out << "roadWetness=" << roadWetness << "\n";
    out << "timeOfDay=" << timeOfDay << "\n";
    out << "autoTimeCycle=" << (autoTimeCycle ? 1 : 0) << "\n";
    out << "vsync=" << (vsync ? 1 : 0) << "\n";
    out << "fpsLimit=" << fpsLimit << "\n";
    out << "fovDegrees=" << fovDegrees << "\n";
    out << "masterVolume=" << masterVolume << "\n";
    return true;
}

} // namespace eng
