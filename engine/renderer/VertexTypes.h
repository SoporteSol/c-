#pragma once

#include "engine/core/Math.h"

#include <d3d11.h>
#include <cstdint>

namespace eng {

// Material flags matching shaders/common.hlsli
constexpr uint32_t MAT_HAS_ALBEDO_TEX    = 1u << 0;
constexpr uint32_t MAT_HAS_NORMAL_TEX    = 1u << 1;
constexpr uint32_t MAT_HAS_ORM_TEX       = 1u << 2;
constexpr uint32_t MAT_HAS_EMISSIVE_TEX  = 1u << 3;
constexpr uint32_t MAT_CAR_PAINT         = 1u << 4;
constexpr uint32_t MAT_GLASS             = 1u << 5;
constexpr uint32_t MAT_WET_ASPHALT       = 1u << 6;
constexpr uint32_t MAT_BUILDING_EMISSIVE = 1u << 7;
constexpr uint32_t MAT_SKINNED           = 1u << 8;
constexpr uint32_t MAT_GLASS_FACADE      = 1u << 9;
constexpr uint32_t MAT_NEON_EMISSIVE     = 1u << 10;

struct PbrVertex {
    Vec3     pos;
    Vec3     normal;
    Vec4     tangent{1.0f, 0.0f, 0.0f, 1.0f};
    Vec2     uv;
    Vec4     color{1.0f, 1.0f, 1.0f, 1.0f};
    uint32_t joints[4]{};
    float    weights[4]{};
};

struct PbrMaterial {
    ID3D11ShaderResourceView* albedo   = nullptr;
    ID3D11ShaderResourceView* normal   = nullptr;
    ID3D11ShaderResourceView* orm      = nullptr; // R=AO, G=Roughness, B=Metallic
    ID3D11ShaderResourceView* emissive = nullptr;

    Vec4     baseColor     = {1.0f, 1.0f, 1.0f, 1.0f};
    Vec3     emissiveColor = {0.0f, 0.0f, 0.0f};
    float    emissiveBoost = 1.0f;
    float    metallic      = 0.0f;
    float    roughness     = 0.55f;
    float    clearcoat     = 0.0f;
    float    aoStrength    = 1.0f;
    uint32_t flags         = 0;
    bool     doubleSided   = false;
    bool     paintable     = false;
};

struct MeshBuffer {
    ID3D11Buffer* vb         = nullptr;
    ID3D11Buffer* ib         = nullptr;
    UINT          indexCount = 0;

    void Release() {
        if (vb) { vb->Release(); vb = nullptr; }
        if (ib) { ib->Release(); ib = nullptr; }
        indexCount = 0;
    }
};

} // namespace eng
