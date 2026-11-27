#define NOMINMAX
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "gltf_loader.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <tchar.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// ============================================================
// DirectX 11 Resources
// ============================================================
ID3D11Device*             g_pd3dDevice           = nullptr;
ID3D11DeviceContext*      g_pd3dDeviceContext    = nullptr;
IDXGISwapChain*           g_pSwapChain           = nullptr;
ID3D11RenderTargetView*   g_mainRenderTargetView = nullptr;

// Escena principal HDR
ID3D11Texture2D*          g_sceneTex             = nullptr;
ID3D11RenderTargetView*   g_sceneRTV             = nullptr;
ID3D11ShaderResourceView* g_sceneSRV             = nullptr;
ID3D11Texture2D*          g_depthStencilBuffer   = nullptr;
ID3D11DepthStencilView*   g_depthStencilView     = nullptr;

// Reflejo planar del océano (W/2 x H/2)
ID3D11Texture2D*          g_reflectTex           = nullptr;
ID3D11RenderTargetView*   g_reflectRTV           = nullptr;
ID3D11ShaderResourceView* g_reflectSRV           = nullptr;
ID3D11Texture2D*          g_reflectDepthBuf      = nullptr;
ID3D11DepthStencilView*   g_reflectDepthDSV      = nullptr;

// Reflejo planar de charcos / asfalto mojado (W/2 x H/2)
ID3D11Texture2D*          g_roadReflTex          = nullptr;
ID3D11RenderTargetView*   g_roadReflRTV          = nullptr;
ID3D11ShaderResourceView* g_roadReflSRV          = nullptr;
ID3D11Texture2D*          g_roadReflDepthBuf     = nullptr;
ID3D11DepthStencilView*   g_roadReflDepthDSV     = nullptr;

// Bloom HDR separable (W/4 x H/4)
ID3D11Texture2D*          g_bloomTexA            = nullptr;
ID3D11RenderTargetView*   g_bloomRTVA            = nullptr;
ID3D11ShaderResourceView* g_bloomSRVA            = nullptr;
ID3D11Texture2D*          g_bloomTexB            = nullptr;
ID3D11RenderTargetView*   g_bloomRTVB            = nullptr;
ID3D11ShaderResourceView* g_bloomSRVB            = nullptr;

ID3D11ShaderResourceView* g_whiteTexSRV          = nullptr;
ID3D11DepthStencilState*  g_depthDefaultState    = nullptr;
ID3D11DepthStencilState*  g_depthReadOnlyState   = nullptr;
ID3D11DepthStencilState*  g_depthDisabledState   = nullptr;
ID3D11RasterizerState*    g_rasterSolid          = nullptr;
ID3D11RasterizerState*    g_rasterNoCull         = nullptr;
ID3D11BlendState*         g_blendAlpha           = nullptr;
ID3D11SamplerState*       g_samplerLinear        = nullptr;
ID3D11SamplerState*       g_samplerWrap          = nullptr;

ID3D11VertexShader*       g_vsCity               = nullptr;
ID3D11PixelShader*        g_psCity               = nullptr;
ID3D11PixelShader*        g_psWater              = nullptr;
ID3D11VertexShader*       g_vsScreen             = nullptr;
ID3D11PixelShader*        g_psSky                = nullptr;
ID3D11PixelShader*        g_psBloomH             = nullptr;
ID3D11PixelShader*        g_psBloomV             = nullptr;
ID3D11PixelShader*        g_psPost               = nullptr;
ID3D11InputLayout*        g_inputLayout          = nullptr;
ID3D11Buffer*             g_cityCB               = nullptr;
ID3D11Buffer*             g_skinCB               = nullptr;
ID3D11Buffer*             g_postCB               = nullptr;

ID3D11Buffer*             g_cityVB               = nullptr;
ID3D11Buffer*             g_cityIB               = nullptr;
UINT                      g_cityIndexCount       = 0;

ID3D11Buffer*             g_waterVB              = nullptr;
ID3D11Buffer*             g_waterIB              = nullptr;
UINT                      g_waterIndexCount      = 0;

ID3D11Buffer*             g_dynVB                = nullptr;
ID3D11Buffer*             g_dynIB                = nullptr;
constexpr UINT            g_dynMaxVerts          = 24000;
constexpr UINT            g_dynMaxIndices        = 36000;

bool  g_SwapChainOccluded = false;
UINT  g_ResizeWidth       = 0;
UINT  g_ResizeHeight      = 0;
UINT  g_ScreenWidth       = 1280;
UINT  g_ScreenHeight      = 720;

struct alignas(16) CityCB {
    Mat4  world;
    Mat4  viewProj;
    Mat4  reflViewProj;
    Mat4  roadReflViewProj;
    Vec4  sunDir;
    Vec4  sunColor;
    Vec4  skyHorizon;
    Vec4  skyZenith;
    Vec4  camPos;
    float waterY;
    float clipPlaneY;
    float clipMode;
    float timeSec;
    float nightFactor;
    float wetness;
    float pad0;
    float pad1;
    Vec4  tintColor;   // rgb = tinte/pintura, a > 0.5 = override pintura clearcoat
    Vec4  emissiveCol; // rgb = emisivo HDR aditivo
};

struct alignas(16) SkinCB {
    Mat4  bones[96];
    Vec4  skinParams; // x > 0.5 = skinning GPU activo
};

struct alignas(16) PostCB {
    Vec4  sunScreenUV; // xy = uv, z = visible, w = godRayStrength
    Vec4  camForward;
    Vec4  camRight;
    Vec4  camUp;
    Vec4  sunDir;
    Vec4  sunColor;
    Vec4  skyHorizon;
    Vec4  skyZenith;
    float aspect;
    float tanHalfFov;
    float timeSec;
    float nitroFactor;
    Vec4  texelSize;   // x = 1/W, y = 1/H, z = bloomIntensity, w = rainFactor
};

// ============================================================
// HLSL SHADERS (NaturalVision / Real PBR Models + Skinning GPU)
// ============================================================
const char* kCityShaders = R"(
cbuffer CB : register(b0) {
    matrix World;
    matrix ViewProj;
    matrix ReflViewProj;
    matrix RoadReflViewProj;
    float4 SunDir;
    float4 SunColor;
    float4 SkyHorizon;
    float4 SkyZenith;
    float4 CamPos;
    float  WaterY;
    float  ClipPlaneY;
    float  ClipMode;
    float  TimeSec;
    float  NightFactor;
    float  Wetness;
    float  Pad0;
    float  Pad1;
    float4 TintColor;
    float4 EmissiveCol;
};

cbuffer SkinCB : register(b1) {
    matrix Bones[96];
    float4 SkinParams;
};

Texture2D RoadReflectTex  : register(t0);
Texture2D OceanReflectTex : register(t1);
Texture2D AlbedoTex       : register(t2);
SamplerState LinearSamp   : register(s0);
SamplerState WrapSamp     : register(s1);

struct VS_IN {
    float3 pos     : POSITION;
    float3 norm    : NORMAL;
    float4 col     : COLOR;
    float2 uv      : TEXCOORD0;
    float  matId   : TEXCOORD1;
    uint4  joints  : BLENDINDICES;
    float4 weights : BLENDWEIGHT;
};

struct PS_IN {
    float4 pos       : SV_POSITION;
    float3 worldNorm : TEXCOORD0;
    float3 worldPos  : TEXCOORD1;
    float4 col       : COLOR;
    float2 uv        : TEXCOORD2;
    float  matId     : TEXCOORD3;
};

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float noise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = hash12(i);
    float b = hash12(i + float2(1.0f, 0.0f));
    float c = hash12(i + float2(0.0f, 1.0f));
    float d = hash12(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float puddleFbm(float2 p) {
    float v = 0.0f;
    v += noise2(p) * 0.65f;
    v += noise2(p * 2.3f + float2(11.7f, 5.1f)) * 0.35f;
    return v;
}

PS_IN VS(VS_IN input) {
    PS_IN o;
    float3 localPos  = input.pos;
    float3 localNorm = input.norm;
    if (SkinParams.x > 0.5f) {
        float wSum = input.weights.x + input.weights.y + input.weights.z + input.weights.w;
        if (wSum > 0.001f) {
            float4x4 sm = Bones[input.joints.x] * input.weights.x
                        + Bones[input.joints.y] * input.weights.y
                        + Bones[input.joints.z] * input.weights.z
                        + Bones[input.joints.w] * input.weights.w;
            localPos  = mul(float4(input.pos, 1.0f), sm).xyz;
            localNorm = mul(input.norm, (float3x3)sm);
        }
    }
    float4 wp = mul(float4(localPos, 1.0f), World);
    o.worldPos = wp.xyz;
    o.pos = mul(wp, ViewProj);
    o.worldNorm = normalize(mul(localNorm, (float3x3)World));
    o.col = input.col;
    o.uv = input.uv;
    o.matId = input.matId;
    return o;
}

float4 PS_City(PS_IN input) : SV_TARGET {
    if (ClipMode > 0.5f && input.worldPos.y < ClipPlaneY - 0.06f) discard;

    float3 N = normalize(input.worldNorm);
    float3 L = normalize(SunDir.xyz);
    float3 V = normalize(CamPos.xyz - input.worldPos);
    int m = (int)(input.matId + 0.5f);

    float4 tex = AlbedoTex.Sample(WrapSamp, input.uv);
    if (m >= 10 && (tex.a * input.col.a) < 0.35f) discard;

    float3 albedo = input.col.rgb * tex.rgb;
    float ao = (m >= 10) ? 1.0f : input.col.a;

    if (TintColor.a > 0.5f) {
        float lum = dot(tex.rgb, float3(0.299f, 0.587f, 0.114f));
        albedo = TintColor.rgb * (0.35f + 0.65f * lum);
    } else if (m >= 8) {
        albedo *= TintColor.rgb;
    }

    // 7 = Emisivo HDR (neón, faros LED, luces traseras, sirenas, semáforos, farolas)
    if (m == 7) {
        return float4((albedo + EmissiveCol.rgb * 0.85f) * (2.2f + NightFactor * 1.15f), 1.0f);
    }

    float specPower = 24.0f;
    float specStrength = 0.14f;
    float puddle = 0.0f;
    bool isBuildingGlass = false;

    if (m == 0) {
        // Asfalto húmedo fotorrealista con charcos espejo y líneas viales
        float gFine = hash12(floor(input.worldPos.xz * 10.0f));
        float gCoarse = noise2(input.worldPos.xz * 0.85f);
        albedo *= (0.80f + gFine * 0.16f + gCoarse * 0.14f);

        float rx = fmod(abs(input.worldPos.x) + 21.0f, 42.0f) - 21.0f;
        float rz = fmod(abs(input.worldPos.z) + 21.0f, 42.0f) - 21.0f;
        float ax = abs(rx);
        float az = abs(rz);

        bool inRoadX = (ax < 6.0f);
        bool inRoadZ = (az < 6.0f);
        if (inRoadX && !inRoadZ) {
            if (ax > 0.14f && ax < 0.34f) albedo = float3(0.95f, 0.78f, 0.16f);
            else if (abs(ax - 3.0f) < 0.10f && frac(abs(input.worldPos.z) * 0.14f) < 0.45f) albedo = float3(0.88f, 0.90f, 0.94f);
            else if (ax > 5.45f) albedo = float3(0.86f, 0.88f, 0.92f);
        } else if (inRoadZ && !inRoadX) {
            if (az > 0.14f && az < 0.34f) albedo = float3(0.95f, 0.78f, 0.16f);
            else if (abs(az - 3.0f) < 0.10f && frac(abs(input.worldPos.x) * 0.14f) < 0.45f) albedo = float3(0.88f, 0.90f, 0.94f);
            else if (az > 5.45f) albedo = float3(0.86f, 0.88f, 0.92f);
        } else if (inRoadX && inRoadZ) {
            if ((ax > 5.0f && frac(az * 0.9f) < 0.48f) || (az > 5.0f && frac(ax * 0.9f) < 0.48f)) {
                albedo = float3(0.84f, 0.86f, 0.90f);
            }
        }

        float pn = puddleFbm(input.worldPos.xz * 0.055f);
        puddle = smoothstep(0.68f - Wetness * 0.22f, 0.84f - Wetness * 0.16f, pn) * Wetness;

        float bx = (noise2(input.worldPos.xz * 7.5f) - 0.5f) * (1.0f - puddle * 0.92f);
        float bz = (noise2(input.worldPos.xz * 7.5f + float2(5.2f, 9.4f)) - 0.5f) * (1.0f - puddle * 0.92f);
        float rRipple = sin(input.worldPos.x * 8.0f + TimeSec * 5.0f) * cos(input.worldPos.z * 8.0f - TimeSec * 4.5f) * 0.012f * puddle * Wetness;
        N = normalize(float3(bx * 0.14f + rRipple, 1.0f, bz * 0.14f - rRipple));

        albedo *= lerp(1.0f, 0.42f, puddle);
        specPower = lerp(28.0f, 180.0f, puddle);
        specStrength = lerp(0.18f, 1.10f, puddle);
    } else if (m == 1) {
        float2 tile = frac(input.worldPos.xz * 0.5f);
        float seam = (tile.x < 0.04f || tile.y < 0.04f) ? 0.84f : 1.0f;
        albedo *= seam * (0.94f + hash12(floor(input.worldPos.xz * 2.0f)) * 0.10f);
        specPower = 40.0f;
        specStrength = 0.18f * Wetness;
    } else if (m == 3 || m == 4) {
        albedo *= (0.90f + hash12(floor(input.worldPos.xz * 3.0f)) * 0.18f);
    } else if (m == 8) {
        // Pintura metálica / cromo Clearcoat de autos reales
        specPower = 165.0f;
        specStrength = 1.50f;
    } else if (m == 9) {
        if (abs(N.y) < 0.45f && input.worldPos.y > 3.2f) {
            isBuildingGlass = true;
            float r = hash12(floor(float2(input.worldPos.x + input.worldPos.z, input.worldPos.y * 0.65f)));
            float litWin = step(lerp(0.86f, 0.35f, NightFactor), r);
            float3 warmRoom = (r > 0.85f) ? float3(0.45f, 0.88f, 1.00f) : float3(1.00f, 0.82f, 0.45f);
            albedo = lerp(albedo * 0.7f, warmRoom * (1.15f + NightFactor * 0.85f), litWin);
            if (litWin > 0.5f) return float4(albedo, 1.0f);
            specPower = 115.0f;
            specStrength = 0.80f;
        } else if (abs(N.y) > 0.25f && input.worldPos.y > 0.75f) {
            specPower = 135.0f;
            specStrength = 0.95f;
        }
    } else if (m == 10) {
        // Modelos glTF PBR con texturas reales
        specPower = 38.0f;
        specStrength = 0.24f;
    }

    float ndotl = max(dot(N, L), 0.0f);
    float3 amb = lerp(SkyHorizon.rgb * 0.38f, SkyZenith.rgb * 0.54f, N.y * 0.5f + 0.5f);
    amb += float3(0.06f, 0.08f, 0.13f) * (1.0f - NightFactor * 0.30f);

    float3 H = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0f), specPower) * specStrength;
    float3 lit = albedo * (amb + SunColor.rgb * ndotl * 1.15f) * ao + SunColor.rgb * spec;
    lit += EmissiveCol.rgb * (1.7f + NightFactor);

    // Reflejo espejo planar REAL en los charcos de la carretera (solo en pasada principal)
    if (m == 0 && ClipMode < 0.5f && puddle > 0.04f) {
        float4 rp = mul(float4(input.worldPos, 1.0f), RoadReflViewProj);
        float2 ruv = float2(rp.x / rp.w * 0.5f + 0.5f, 0.5f - rp.y / rp.w * 0.5f);
        float2 distUV = saturate(ruv + float2(N.x, N.z) * 0.045f);
        float3 roadRefl = RoadReflectTex.Sample(LinearSamp, distUV).rgb;
        float ndotv = max(dot(N, V), 0.0f);
        float fresnel = saturate(0.08f + 0.92f * pow(1.0f - ndotv, 3.2f));
        lit = lerp(lit, roadRefl, saturate(puddle * fresnel * 0.78f));
    }

    // Reflejos de entorno analíticos en carrocería real Clearcoat y cristales
    if (m == 8 || isBuildingGlass || (m == 9 && abs(N.y) > 0.25f && input.worldPos.y > 0.75f)) {
        float3 R = reflect(-V, N);
        float3 envSky = lerp(SkyHorizon.rgb, SkyZenith.rgb, pow(saturate(R.y), 0.65f));
        float bldgPattern = step(0.45f, noise2(float2(atan2(R.z, R.x) * 9.0f, 3.0f)));
        float3 envGround = lerp(float3(0.06f, 0.07f, 0.10f), SkyHorizon.rgb * 0.38f + float3(0.28f, 0.20f, 0.32f) * NightFactor, bldgPattern * smoothstep(-0.25f, 0.18f, R.y));
        float3 envCol = lerp(envGround, envSky, smoothstep(-0.04f, 0.14f, R.y));
        float neonBand = pow(saturate(1.0f - abs(R.y - 0.06f) * 14.0f), 2.0f) * bldgPattern;
        envCol += float3(1.0f, 0.45f, 0.75f) * neonBand * (0.25f + NightFactor * 0.75f);
        envCol += SunColor.rgb * pow(max(dot(R, L), 0.0f), 90.0f) * 2.2f;

        float ndotv = max(dot(N, V), 0.0f);
        float fresnel = saturate(0.14f + 0.86f * pow(1.0f - ndotv, 3.4f));
        float reflAmt = (m == 8) ? saturate(fresnel * 0.72f + 0.10f) : saturate(fresnel * 0.68f);
        lit = lerp(lit, envCol, reflAmt);
    }

    // Luz cálida ambiental de farolas por la noche
    if (NightFactor > 0.15f && m <= 1) {
        float gx = fmod(abs(input.worldPos.x) + 21.0f, 42.0f) - 21.0f;
        float gz = fmod(abs(input.worldPos.z) + 21.0f, 42.0f) - 21.0f;
        float dLamp = length(float2(abs(gx) - 7.0f, abs(gz) - 7.0f));
        float lampGlow = saturate(1.0f - dLamp / 11.5f);
        lit += albedo * float3(1.0f, 0.72f, 0.36f) * (lampGlow * lampGlow * NightFactor * 1.15f);
    }

    // Niebla atmosférica costera
    float dist = length(input.worldPos - CamPos.xyz);
    float fog = saturate((dist - 110.0f) / 620.0f);
    float sunAlign = pow(max(dot(-V, L), 0.0f), 4.0f);
    float3 fogCol = lerp(SkyHorizon.rgb, SunColor.rgb * 1.05f, sunAlign * 0.45f * (1.0f - NightFactor));
    lit = lerp(lit, fogCol, fog * fog * 0.78f);

    return float4(lit, 1.0f);
}

float4 PS_Water(PS_IN input) : SV_TARGET {
    float3 wp = input.worldPos;
    float3 V = normalize(CamPos.xyz - wp);
    float3 L = normalize(SunDir.xyz);

    float2 p = wp.xz;
    float w1 = sin(p.x * 0.45f + p.y * 0.28f + TimeSec * 1.6f);
    float w2 = cos(p.x * 0.85f - p.y * 0.72f - TimeSec * 2.0f);
    float w3 = sin(p.x * 1.90f + p.y * 1.60f + TimeSec * 2.7f) * 0.45f;
    float w4 = cos(p.x * 3.80f - p.y * 3.10f + TimeSec * 3.3f) * 0.25f;

    float nx = (w1 * 0.35f + w2 * 0.30f + w3 * 0.22f + w4 * 0.18f) * 0.075f;
    float nz = (w2 * 0.35f - w1 * 0.28f + w4 * 0.24f - w3 * 0.18f) * 0.075f;
    float3 N = normalize(float3(nx, 1.0f, nz));

    float4 reflClip = mul(float4(wp, 1.0f), ReflViewProj);
    float2 reflUV = float2(reflClip.x / reflClip.w * 0.5f + 0.5f, 0.5f - reflClip.y / reflClip.w * 0.5f);
    float2 distortUV = saturate(reflUV + float2(N.x, N.z) * 0.065f);
    float3 reflCol = OceanReflectTex.Sample(LinearSamp, distortUV).rgb;

    float ndotv = max(dot(N, V), 0.0f);
    float fresnel = saturate(0.08f + 0.92f * pow(1.0f - ndotv, 3.4f));

    float3 H = normalize(L + V);
    float specSharp = pow(max(dot(N, H), 0.0f), 260.0f) * 2.8f * (1.0f - NightFactor * 0.7f);
    float specBroad = pow(max(dot(N, H), 0.0f), 26.0f) * 0.24f * (1.0f - NightFactor * 0.6f);
    float3 sunGlint = SunColor.rgb * (specSharp + specBroad);

    float3 shallowTint = lerp(float3(0.05f, 0.24f, 0.30f), float3(0.02f, 0.06f, 0.12f), NightFactor);
    float3 col = lerp(shallowTint, reflCol, saturate(fresnel * 0.92f + 0.16f)) + sunGlint;

    float dist = length(wp - CamPos.xyz);
    float fog = saturate((dist - 110.0f) / 620.0f);
    float sunAlign = pow(max(dot(-V, L), 0.0f), 4.0f);
    float3 fogCol = lerp(SkyHorizon.rgb, SunColor.rgb * 1.05f, sunAlign * 0.45f * (1.0f - NightFactor));
    col = lerp(col, fogCol, fog * fog * 0.78f);

    float alpha = saturate(lerp(0.68f, 0.97f, fresnel) + fog * 0.30f);
    return float4(col, alpha);
}
)";

const char* kPostShaders = R"(
cbuffer PostCB : register(b0) {
    float4 SunScreenUV;
    float4 CamForward;
    float4 CamRight;
    float4 CamUp;
    float4 SunDir;
    float4 SunColor;
    float4 SkyHorizon;
    float4 SkyZenith;
    float  Aspect;
    float  TanHalfFov;
    float  TimeSec;
    float  NitroFactor;
    float4 TexelSize; // x = 1/W, y = 1/H, z = bloomIntensity, w = rainFactor
};

Texture2D SceneTex : register(t0);
Texture2D BloomTex : register(t1);
SamplerState LinearSamp : register(s0);

struct VS_OUT {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float hash21(float2 p) {
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float noise2(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = hash21(i);
    float b = hash21(i + float2(1, 0));
    float c = hash21(i + float2(0, 1));
    float d = hash21(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float cloudFbm(float2 p) {
    float v = 0.0f;
    float a = 0.5f;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        v += noise2(p) * a;
        p = p * 2.05f + float2(17.3f, 9.2f);
        a *= 0.5f;
    }
    return v;
}

VS_OUT VS_Screen(uint id : SV_VertexID) {
    VS_OUT o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    o.uv = uv;
    return o;
}

float4 PS_Sky(VS_OUT input) : SV_TARGET {
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    float3 rayDir = normalize(CamForward.xyz + CamRight.xyz * (ndc.x * Aspect * TanHalfFov) + CamUp.xyz * (ndc.y * TanHalfFov));
    float3 L = normalize(SunDir.xyz);

    float h = saturate(rayDir.y);
    float3 sky = lerp(SkyHorizon.rgb, SkyZenith.rgb, pow(h, 0.58f));

    float nightAmt = saturate(1.0f - dot(SkyHorizon.rgb, float3(0.3f, 0.5f, 0.2f)) * 2.2f);
    if (nightAmt > 0.05f && rayDir.y > 0.05f) {
        float2 starCell = floor(rayDir.xz / (rayDir.y + 0.35f) * 140.0f);
        float star = step(0.994f, hash21(starCell));
        sky += float3(0.85f, 0.90f, 1.0f) * star * nightAmt * 1.4f;
    }

    float sunAlign = max(dot(rayDir, L), 0.0f);
    sky += SunColor.rgb * pow(sunAlign, 10.0f) * 0.52f * (1.0f - nightAmt * 0.8f);
    sky += SunColor.rgb * smoothstep(0.9962f, 0.9990f, sunAlign) * 2.2f * (1.0f - nightAmt * 0.8f);

    if (rayDir.y > 0.015f) {
        float2 cloudUV = (rayDir.xz / (rayDir.y + 0.16f)) * 0.40f + float2(TimeSec * 0.010f, TimeSec * 0.004f);
        float c = cloudFbm(cloudUV);
        float density = smoothstep(0.45f, 0.78f, c) * smoothstep(0.015f, 0.22f, rayDir.y);
        float cLight = cloudFbm(cloudUV + L.xz * 0.14f);
        float shade = saturate(0.55f + (c - cLight) * 1.8f);

        float3 cloudLit = lerp(SkyHorizon.rgb * 0.72f, float3(1.0f, 0.96f, 0.92f) * (0.65f + SunColor.rgb * 0.40f), shade);
        cloudLit += SunColor.rgb * pow(sunAlign, 6.0f) * 0.40f * (1.0f - nightAmt);
        sky = lerp(sky, cloudLit, density * 0.88f);
    }

    return float4(sky, 1.0f);
}

float3 SampleBright(float2 u) {
    float3 s = SceneTex.Sample(LinearSamp, saturate(u)).rgb;
    return max(float3(0.0f, 0.0f, 0.0f), s - 0.92f);
}

float4 PS_BloomH(VS_OUT input) : SV_TARGET {
    static const float weights[5] = { 0.227027f, 0.194595f, 0.121622f, 0.054054f, 0.016216f };
    float stepX = TexelSize.x * 4.0f;

    float3 sum = SampleBright(input.uv) * weights[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float off = stepX * i;
        sum += SampleBright(input.uv + float2(off, 0.0f)) * weights[i];
        sum += SampleBright(input.uv - float2(off, 0.0f)) * weights[i];
    }
    return float4(sum, 1.0f);
}

float4 PS_BloomV(VS_OUT input) : SV_TARGET {
    static const float weights[5] = { 0.227027f, 0.194595f, 0.121622f, 0.054054f, 0.016216f };
    float stepY = TexelSize.y * 4.0f;

    float3 sum = SceneTex.Sample(LinearSamp, saturate(input.uv)).rgb * weights[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float off = stepY * i;
        sum += SceneTex.Sample(LinearSamp, saturate(input.uv + float2(0.0f, off))).rgb * weights[i];
        sum += SceneTex.Sample(LinearSamp, saturate(input.uv - float2(0.0f, off))).rgb * weights[i];
    }
    return float4(sum, 1.0f);
}

float4 PS_Post(VS_OUT input) : SV_TARGET {
    float2 uv = input.uv;
    float3 col = SceneTex.Sample(LinearSamp, saturate(uv)).rgb;
    float3 bloom = BloomTex.Sample(LinearSamp, saturate(uv)).rgb;

    col += bloom * TexelSize.z;

    if (SunScreenUV.z > 0.5f && SunScreenUV.w > 0.01f) {
        float2 delta = (uv - SunScreenUV.xy) * (1.0f / 18.0f) * 0.85f;
        float2 suv = uv;
        float decay = 1.0f;
        float3 rays = float3(0, 0, 0);
        [unroll]
        for (int i = 0; i < 18; ++i) {
            suv -= delta;
            float3 s = SceneTex.Sample(LinearSamp, saturate(suv)).rgb;
            float lum = dot(s, float3(0.299f, 0.587f, 0.114f));
            rays += s * smoothstep(0.84f, 1.25f, lum) * decay * 0.030f;
            decay *= 0.94f;
        }
        col += rays * SunScreenUV.w * SunColor.rgb;
    }

    if (NitroFactor > 0.01f) {
        float d = length(uv - float2(0.5f, 0.5f));
        col += float3(0.15f, 0.70f, 1.0f) * smoothstep(0.35f, 0.85f, d) * NitroFactor * 0.35f;
    }

    float3 x = col * 1.08f;
    float3 mapped = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
    mapped = saturate(mapped);
    float luma = dot(mapped, float3(0.299f, 0.587f, 0.114f));
    mapped = lerp(float3(luma, luma, luma), mapped, 1.12f);
    return float4(saturate(mapped), 1.0f);
}
)";

// ============================================================
// Primitivas de Suelo / Agua / Luces HDR
// ============================================================
constexpr float kWaterY     = -1.6f;
constexpr float kBlockPitch = 42.0f;
constexpr float kCityMin    = -126.0f;

struct AABB2D {
    float minX, maxX, minZ, maxZ;
};

struct StaticProp {
    const GltfModel* model = nullptr;
    Mat4  world;
    Vec3  center;
    float cullRadius = 50.0f;
    bool  inReflPass = true;
};

std::vector<AABB2D>     g_Buildings;
std::vector<StaticProp> g_StaticProps;

// Biblioteca con 16 modelos .glb reales para las 4 ciudades conectadas por puentes
struct ModelLibrary {
    // Vehículos (4)
    GltfModel aventador;
    GltfModel carConcept;
    GltfModel sportCoupe;
    GltfModel milkTruck;

    // Personas (3)
    GltfModel soldier;
    GltfModel cesiumMan;
    GltfModel civilianRpm;

    // Arquitectura, naturaleza y mobiliario urbano (9)
    GltfModel bldgSkyscraper;
    GltfModel bldgApartments;
    GltfModel bldgHotel;
    GltfModel bldgBank;
    GltfModel bldgShopping;
    GltfModel bldgPolice;
    GltfModel palm;
    GltfModel trafficLight;
    GltfModel streetLamp;

    int soldierIdleClip = -1;
    int soldierWalkClip = -1;
    int soldierRunClip  = -1;
    int cesiumWalkClip  = -1;
    int loadedCount     = 0;
};

ModelLibrary g_Models;

std::string FindAssetsBaseDir() {
    char exePath[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t sl = dir.find_last_of("\\/");
    std::string folder = (sl != std::string::npos) ? dir.substr(0, sl) : ".";

    std::string cand1 = folder + "\\assets\\models";
    if (GetFileAttributesA(cand1.c_str()) != INVALID_FILE_ATTRIBUTES) return folder + "\\assets";
    std::string cand2 = folder + "\\..\\assets\\models";
    if (GetFileAttributesA(cand2.c_str()) != INVALID_FILE_ATTRIBUTES) return folder + "\\..\\assets";
    return "assets";
}

void LoadAllModels() {
    std::string base = FindAssetsBaseDir();
    std::string mdir = base + "\\models\\";
    std::string logPath = base + "\\models_loaded.log";

    FILE* lf = fopen(logPath.c_str(), "w");
    g_Models.loadedCount = 0;

    auto loadOne = [&](const char* label, const char* rel, const GltfLoadOptions& opts, GltfModel& dst) {
        std::string full = mdir + rel;
        bool ok = LoadGltfModel(g_pd3dDevice, g_pd3dDeviceContext, full, opts, dst);
        if (ok) ++g_Models.loadedCount;
        if (lf) {
            fprintf(lf, "%s %-22s tris=%7u subs=%2zu tex=%2zu bounds=(%.2f, %.2f, %.2f) skin=%d anims=%zu\n",
                ok ? "OK  " : "FAIL", label, dst.triCount, dst.submeshes.size(), dst.textures.size(),
                dst.boundsSize.x, dst.boundsSize.y, dst.boundsSize.z, dst.hasSkin ? 1 : 0, dst.clips.size());
        }
    };

    // 4 Vehículos reales (optimizados ocultando interiores/frenos internos)
    {
        GltfLoadOptions o;
        o.targetSize = 4.55f; o.sizeAxis = 2; o.baseYawOffset = 1.5707963f;
        o.isVehicle = true; o.paintableBody = true;
        o.skipNodeSubstrings = {
            "Shadow_Plane", "Obj_Rim_T0B", "Headlight_Glass", "Tail_Light_Glass", "Tail_Led_Glass",
            "Interior_", "Obj_Steering", "Obj_Seat", "Obj_Dash", "Obj_Cluster",
            "Obj_Engine_Pipes", "Obj_Engine_Roll_Cage", "Obj_Engine_Room", "Obj_Engine_Seating",
            "Obj_Oil_Cap", "Obj_DiscRotor", "Obj_UnderBody", "Obj_Wiper"
        };
        o.skipMatSubstrings  = {"Shadow_Plane"};
        loadOne("aventador.glb", "vehicles\\aventador.glb", o, g_Models.aventador);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 4.45f; o.sizeAxis = 2; o.baseYawOffset = 3.14159265f;
        o.isVehicle = true; o.paintableBody = true;
        o.skipNodeSubstrings = {"Wiper", "Interior", "Pedal", "Floormat", "BrakePad", "BrakeDisc", "HoodInterior", "HoodUnder"};
        loadOne("car_concept.glb", "vehicles\\car_concept.glb", o, g_Models.carConcept);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 4.45f; o.sizeAxis = 2; o.baseYawOffset = 3.14159265f;
        o.isVehicle = true; o.paintableBody = true;
        loadOne("sport_coupe.glb", "vehicles\\sport_coupe.glb", o, g_Models.sportCoupe);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 5.20f; o.sizeAxis = 2; o.baseYawOffset = 3.14159265f;
        o.isVehicle = true; o.paintableBody = false;
        loadOne("milk_truck.glb", "vehicles\\milk_truck.glb", o, g_Models.milkTruck);
    }

    // 3 Personas reales (animadas en GPU + avatar PBR)
    {
        GltfLoadOptions o;
        o.targetSize = 1.82f; o.sizeAxis = 1; o.baseYawOffset = 0.0f;
        loadOne("soldier.glb", "people\\soldier.glb", o, g_Models.soldier);
        g_Models.soldierIdleClip = FindGltfClip(g_Models.soldier, "idle");
        g_Models.soldierWalkClip = FindGltfClip(g_Models.soldier, "walk");
        g_Models.soldierRunClip  = FindGltfClip(g_Models.soldier, "run");
    }
    {
        GltfLoadOptions o;
        o.targetSize = 1.78f; o.sizeAxis = 1; o.baseYawOffset = 3.14159265f;
        loadOne("cesium_man.glb", "people\\cesium_man.glb", o, g_Models.cesiumMan);
        g_Models.cesiumWalkClip = 0;
    }
    {
        GltfLoadOptions o;
        o.targetSize = 1.80f; o.sizeAxis = 1; o.baseYawOffset = 3.14159265f;
        o.bakeStaticRestSkin = true;
        loadOne("civilian_rpm.glb", "people\\civilian_rpm.glb", o, g_Models.civilianRpm);
    }

    // 9 Rascacielos, Hoteles, Palmeras y Mobiliario Urbano
    {
        GltfLoadOptions o;
        o.targetSize = 44.0f; o.sizeAxis = 1; o.isBuilding = true;
        loadOne("bldg_skyscraper.glb", "city\\bldg_skyscraper.glb", o, g_Models.bldgSkyscraper);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 31.0f; o.sizeAxis = 1; o.isBuilding = true;
        loadOne("bldg_apartments.glb", "city\\bldg_apartments.glb", o, g_Models.bldgApartments);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 24.0f; o.sizeAxis = 1; o.isBuilding = true;
        loadOne("bldg_hotel.glb", "city\\bldg_hotel.glb", o, g_Models.bldgHotel);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 16.0f; o.sizeAxis = 1; o.isBuilding = true;
        loadOne("bldg_bank.glb", "city\\bldg_bank.glb", o, g_Models.bldgBank);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 23.0f; o.sizeAxis = 2; o.isBuilding = true;
        loadOne("bldg_shopping.glb", "city\\bldg_shopping.glb", o, g_Models.bldgShopping);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 19.0f; o.sizeAxis = 1; o.isBuilding = true;
        loadOne("bldg_police.glb", "city\\bldg_police.glb", o, g_Models.bldgPolice);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 7.4f; o.sizeAxis = 1;
        loadOne("palm.glb", "city\\palm.glb", o, g_Models.palm);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 1.45f; o.sizeAxis = 1; o.baseYawOffset = 1.5707963f;
        o.isTrafficLight = true;
        loadOne("traffic_light.glb", "city\\traffic_light.glb", o, g_Models.trafficLight);
    }
    {
        GltfLoadOptions o;
        o.targetSize = 5.8f; o.sizeAxis = 1; o.isStreetLamp = true;
        loadOne("street_lamp.glb", "city\\street_lamp.glb", o, g_Models.streetLamp);
    }

    if (lf) {
        fprintf(lf, "SUMMARY: %d / 16 models loaded.\n", g_Models.loadedCount);
        fclose(lf);
    }
}

void ReleaseAllModels() {
    ReleaseGltfModel(g_Models.aventador);
    ReleaseGltfModel(g_Models.carConcept);
    ReleaseGltfModel(g_Models.sportCoupe);
    ReleaseGltfModel(g_Models.milkTruck);
    ReleaseGltfModel(g_Models.soldier);
    ReleaseGltfModel(g_Models.cesiumMan);
    ReleaseGltfModel(g_Models.civilianRpm);
    ReleaseGltfModel(g_Models.bldgSkyscraper);
    ReleaseGltfModel(g_Models.bldgApartments);
    ReleaseGltfModel(g_Models.bldgHotel);
    ReleaseGltfModel(g_Models.bldgBank);
    ReleaseGltfModel(g_Models.bldgShopping);
    ReleaseGltfModel(g_Models.bldgPolice);
    ReleaseGltfModel(g_Models.palm);
    ReleaseGltfModel(g_Models.trafficLight);
    ReleaseGltfModel(g_Models.streetLamp);
}

void AppendBox(
    std::vector<ModelVertex>& verts,
    std::vector<UINT>& indices,
    const Vec3& center,
    const Vec3& halfSize,
    const Vec3& col,
    float matId,
    float yaw = 0.0f,
    float aoBottom = 0.78f,
    float aoTop = 1.00f
) {
    float cy = cosf(yaw), sy = sinf(yaw);
    auto xform = [&](const Vec3& p) -> Vec3 {
        if (yaw == 0.0f) return center + p;
        return { center.x + p.x * cy + p.z * sy, center.y + p.y, center.z - p.x * sy + p.z * cy };
    };
    auto xnorm = [&](const Vec3& n) -> Vec3 {
        if (yaw == 0.0f) return n;
        return Normalize({ n.x * cy + n.z * sy, n.y, -n.x * sy + n.z * cy });
    };

    static const Vec3 normals[6] = { {0,0,1}, {0,0,-1}, {0,1,0}, {0,-1,0}, {1,0,0}, {-1,0,0} };
    static const Vec3 fv[6][4] = {
        { {-1,-1, 1}, { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1} },
        { { 1,-1,-1}, {-1,-1,-1}, {-1, 1,-1}, { 1, 1,-1} },
        { {-1, 1, 1}, { 1, 1, 1}, { 1, 1,-1}, {-1, 1,-1} },
        { {-1,-1,-1}, { 1,-1,-1}, { 1,-1, 1}, {-1,-1, 1} },
        { { 1,-1, 1}, { 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1} },
        { {-1,-1,-1}, {-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1} }
    };
    static const Vec2 fuv[4] = { {0,1}, {1,1}, {1,0}, {0,0} };

    for (int f = 0; f < 6; ++f) {
        UINT bv = static_cast<UINT>(verts.size());
        Vec3 n = xnorm(normals[f]);
        for (int v = 0; v < 4; ++v) {
            Vec3 lp(fv[f][v].x * halfSize.x, fv[f][v].y * halfSize.y, fv[f][v].z * halfSize.z);
            float ao = (fv[f][v].y < 0.0f) ? aoBottom : aoTop;
            ModelVertex mv;
            mv.pos    = xform(lp);
            mv.normal = n;
            mv.color  = {col.x, col.y, col.z, ao};
            mv.uv     = fuv[v];
            mv.matId  = matId;
            verts.push_back(mv);
        }
        indices.push_back(bv+0); indices.push_back(bv+1); indices.push_back(bv+2);
        indices.push_back(bv+0); indices.push_back(bv+2); indices.push_back(bv+3);
    }
}

constexpr float kIslandStride = 378.0f; // 9 * kBlockPitch -> líneas viales alineadas en 4 ciudades y 4 puentes
struct IslandDef {
    const char* name;
    float ox, oz;
    uint32_t seed;
    bool connN, connS, connE, connW;
    bool beachE, beachW, beachS, pierN;
};

constexpr IslandDef kIslands[4] = {
    { "SUNSET BAY",          0.0f,           0.0f,          4242u, true,  false, false, true,  true,  false, true,  false },
    { "METROPOLIS DOWNTOWN", 0.0f,           kIslandStride, 7711u, false, true,  false, true,  false, false, false, false },
    { "PALM HARBOR",        -kIslandStride,  0.0f,          9182u, true,  false, true,  false, false, true,  true,  false },
    { "BAYSIDE PORT",       -kIslandStride,  kIslandStride, 3355u, false, true,  true,  false, false, false, false, true  },
};

void BuildCityMesh() {
    if (g_cityVB)  { g_cityVB->Release();  g_cityVB = nullptr; }
    if (g_cityIB)  { g_cityIB->Release();  g_cityIB = nullptr; }
    if (g_waterVB) { g_waterVB->Release(); g_waterVB = nullptr; }
    if (g_waterIB) { g_waterIB->Release(); g_waterIB = nullptr; }
    g_Buildings.clear();
    g_StaticProps.clear();

    std::vector<ModelVertex> verts;
    std::vector<UINT> indices;
    verts.reserve(52000);
    indices.reserve(78000);

    auto addProp = [&](const GltfModel* m, const Vec3& pos, float yaw, float sx, float sy, float sz, bool inRefl = true) {
        if (!m || !m->loaded) return;
        StaticProp sp;
        sp.model = m;
        sp.world = Mat4::Scaling(sx, sy, sz) * Mat4::RotationY(yaw) * Mat4::Translation(pos.x, pos.y, pos.z);
        sp.center = { pos.x, pos.y + m->boundsSize.y * sy * 0.5f, pos.z };
        sp.cullRadius = sqrtf(
            (m->boundsSize.x * sx) * (m->boundsSize.x * sx) +
            (m->boundsSize.y * sy) * (m->boundsSize.y * sy) +
            (m->boundsSize.z * sz) * (m->boundsSize.z * sz)
        ) * 0.55f + 4.0f;
        sp.inReflPass = inRefl;
        g_StaticProps.push_back(sp);
    };

    auto appendSeawallWithGap = [&](bool alongX, float fixedCoord, float spanCenter, bool hasGap) {
        const Vec3 wallCol{0.48f, 0.50f, 0.54f};
        auto emitSeg = [&](float s0, float s1) {
            float mid = (s0 + s1) * 0.5f;
            float hl  = (s1 - s0) * 0.5f;
            if (alongX) AppendBox(verts, indices, {mid, 0.30f, fixedCoord}, {hl, 0.55f, 0.40f}, wallCol, 1.0f);
            else        AppendBox(verts, indices, {fixedCoord, 0.30f, mid}, {0.40f, 0.55f, hl}, wallCol, 1.0f);
        };
        if (hasGap) {
            emitSeg(spanCenter - 133.4f, spanCenter - 6.7f);
            emitSeg(spanCenter + 6.7f,   spanCenter + 133.4f);
        } else {
            emitSeg(spanCenter - 133.4f, spanCenter + 133.4f);
        }
    };

    auto appendSuspensionBridge = [&](bool northSouth, float axisCoord, float startSpan, float endSpan) {
        float midSpan = (startSpan + endSpan) * 0.5f;
        float halfLen = (endSpan - startSpan) * 0.5f + 1.0f; // solapa 1m con las islas
        float towerA  = startSpan + (endSpan - startSpan) * 0.32f;
        float towerB  = startSpan + (endSpan - startSpan) * 0.68f;
        float tPos[2] = { towerA, towerB };

        const Vec3 deckCol{0.13f, 0.14f, 0.17f};
        const Vec3 railCol{0.46f, 0.48f, 0.52f};
        const Vec3 towerCol{0.24f, 0.27f, 0.34f};
        const Vec3 steelCol{0.34f, 0.38f, 0.46f};
        const Vec3 beaconCol{1.00f, 0.24f, 0.28f};

        if (northSouth) {
            AppendBox(verts, indices, {axisCoord, -0.35f, midSpan}, {6.20f, 0.35f, halfLen}, deckCol, 0.0f, 0.0f, 1.0f, 1.0f);
            AppendBox(verts, indices, {axisCoord - 6.35f, 0.32f, midSpan}, {0.25f, 0.48f, halfLen - 1.0f}, railCol, 1.0f);
            AppendBox(verts, indices, {axisCoord + 6.35f, 0.32f, midSpan}, {0.25f, 0.48f, halfLen - 1.0f}, railCol, 1.0f);
        } else {
            AppendBox(verts, indices, {midSpan, -0.35f, axisCoord}, {halfLen, 0.35f, 6.20f}, deckCol, 0.0f, 0.0f, 1.0f, 1.0f);
            AppendBox(verts, indices, {midSpan, 0.32f, axisCoord - 6.35f}, {halfLen - 1.0f, 0.48f, 0.25f}, railCol, 1.0f);
            AppendBox(verts, indices, {midSpan, 0.32f, axisCoord + 6.35f}, {halfLen - 1.0f, 0.48f, 0.25f}, railCol, 1.0f);
        }

        // Torres colgantes, pilares, travesaños, balizas HDR y cables laterales
        for (int t = 0; t < 2; ++t) {
            float tc = tPos[t];
            if (northSouth) {
                for (float s : {-6.75f, 6.75f}) {
                    AppendBox(verts, indices, {axisCoord + s, 11.5f, tc}, {0.85f, 14.0f, 0.85f}, towerCol, 5.0f);
                    AppendBox(verts, indices, {axisCoord + s, 25.8f, tc}, {0.42f, 0.42f, 0.42f}, beaconCol, 7.0f);
                }
                AppendBox(verts, indices, {axisCoord, 14.8f, tc}, {6.8f, 0.70f, 0.70f}, towerCol, 5.0f);
                AppendBox(verts, indices, {axisCoord, 24.4f, tc}, {6.8f, 0.85f, 0.75f}, towerCol, 5.0f);
            } else {
                for (float s : {-6.75f, 6.75f}) {
                    AppendBox(verts, indices, {tc, 11.5f, axisCoord + s}, {0.85f, 14.0f, 0.85f}, towerCol, 5.0f);
                    AppendBox(verts, indices, {tc, 25.8f, axisCoord + s}, {0.42f, 0.42f, 0.42f}, beaconCol, 7.0f);
                }
                AppendBox(verts, indices, {tc, 14.8f, axisCoord}, {0.70f, 0.70f, 6.8f}, towerCol, 5.0f);
                AppendBox(verts, indices, {tc, 24.4f, axisCoord}, {0.75f, 0.85f, 6.8f}, towerCol, 5.0f);
            }
        }

        // Cables principales en V + farolas reales a lo largo del puente
        float segStart[3] = { startSpan, towerA, towerB };
        float segEnd[3]   = { towerA,    towerB, endSpan };
        float segY0[3]    = { 1.2f,      24.2f,  24.2f };
        float segY1[3]    = { 24.2f,     24.2f,  1.2f };
        for (int k = 0; k < 3; ++k) {
            constexpr int steps = 8;
            for (int i = 0; i < steps; ++i) {
                float u = (i + 0.5f) / steps;
                float sPos = segStart[k] + (segEnd[k] - segStart[k]) * u;
                float cy = (k == 1)
                    ? (14.5f + 9.7f * powf((u - 0.5f) * 2.0f, 2.0f))
                    : (segY0[k] + (segY1[k] - segY0[k]) * u);
                float segL = fabsf(segEnd[k] - segStart[k]) / (steps * 2.0f) + 0.35f;
                for (float side : {-6.75f, 6.75f}) {
                    if (northSouth) AppendBox(verts, indices, {axisCoord + side, cy, sPos}, {0.16f, 0.20f, segL}, steelCol, 5.0f);
                    else            AppendBox(verts, indices, {sPos, cy, axisCoord + side}, {segL, 0.20f, 0.16f}, steelCol, 5.0f);
                }
            }
        }

        for (int li = 1; li <= 3; ++li) {
            float lc = startSpan + (endSpan - startSpan) * (li * 0.25f);
            if (northSouth) {
                addProp(&g_Models.streetLamp, {axisCoord - 6.3f, 0.0f, lc}, 0.0f,        1.0f, 1.0f, 1.0f, false);
                addProp(&g_Models.streetLamp, {axisCoord + 6.3f, 0.0f, lc}, 3.14159265f, 1.0f, 1.0f, 1.0f, false);
            } else {
                addProp(&g_Models.streetLamp, {lc, 0.0f, axisCoord - 6.3f}, -1.5707963f, 1.0f, 1.0f, 1.0f, false);
                addProp(&g_Models.streetLamp, {lc, 0.0f, axisCoord + 6.3f},  1.5707963f, 1.0f, 1.0f, 1.0f, false);
            }
        }
    };

    const Vec3 neonPalettes[4][4] = {
        { {1.00f, 0.30f, 0.75f}, {0.20f, 0.92f, 1.00f}, {1.00f, 0.76f, 0.24f}, {0.45f, 0.55f, 1.00f} }, // Sunset Bay
        { {0.18f, 0.85f, 1.00f}, {0.35f, 0.55f, 1.00f}, {1.00f, 0.82f, 0.30f}, {0.95f, 0.96f, 1.00f} }, // Metropolis
        { {1.00f, 0.25f, 0.72f}, {0.16f, 0.95f, 0.65f}, {0.62f, 0.32f, 1.00f}, {1.00f, 0.55f, 0.18f} }, // Palm Harbor
        { {1.00f, 0.68f, 0.20f}, {0.22f, 0.90f, 0.95f}, {0.95f, 0.32f, 0.42f}, {0.40f, 0.95f, 0.52f} }, // Bayside Port
    };
    const float roads[7] = {-126.f, -84.f, -42.f, 0.f, 42.f, 84.f, 126.f};

    auto buildIsland = [&](int id, const IslandDef& isl) {
        float ox = isl.ox, oz = isl.oz;

        // Plataforma de asfalto [ox-133..ox+133] x [oz-133..oz+133]
        AppendBox(verts, indices, {ox, -0.50f, oz}, {133.0f, 0.50f, 133.0f}, {0.13f, 0.14f, 0.17f}, 0.0f, 0.0f, 1.0f, 1.0f);

        // Muretes costeros con aperturas de 13.4m en cada puente conectado
        if (isl.connN || !isl.pierN) appendSeawallWithGap(true,  oz + 133.2f, ox, isl.connN);
        else                         appendSeawallWithGap(true,  oz + 133.2f, ox, false);
        if (isl.connS)               appendSeawallWithGap(true,  oz - 133.2f, ox, true);
        else if (!isl.beachS)        appendSeawallWithGap(true,  oz - 133.2f, ox, false);
        if (isl.connE)               appendSeawallWithGap(false, ox + 133.2f, oz, true);
        else if (!isl.beachE)        appendSeawallWithGap(false, ox + 133.2f, oz, false);
        if (isl.connW)               appendSeawallWithGap(false, ox - 133.2f, oz, true);
        else if (!isl.beachW)        appendSeawallWithGap(false, ox - 133.2f, oz, false);

        // Playas exteriores y muelles reales
        if (isl.beachE) {
            AppendBox(verts, indices, {ox + 145.0f, -1.25f, oz - 6.0f}, {13.0f, 1.15f, 145.0f}, {0.86f, 0.78f, 0.56f}, 3.0f, 0.0f, 0.9f, 1.0f);
            AppendBox(verts, indices, {ox + 168.0f, -0.45f, oz - 63.0f}, {20.0f, 0.22f, 3.2f}, {0.42f, 0.28f, 0.16f}, 5.0f);
            for (int px = 152; px <= 186; px += 8) {
                AppendBox(verts, indices, {ox + px, -1.5f, oz - 65.8f}, {0.25f, 1.2f, 0.25f}, {0.32f, 0.20f, 0.12f}, 5.0f);
                AppendBox(verts, indices, {ox + px, -1.5f, oz - 60.2f}, {0.25f, 1.2f, 0.25f}, {0.32f, 0.20f, 0.12f}, 5.0f);
            }
            addProp(&g_Models.streetLamp, {ox + 186.0f, -0.23f, oz - 63.0f}, 3.14159265f, 1.0f, 1.0f, 1.0f, true);
        }
        if (isl.beachW) {
            AppendBox(verts, indices, {ox - 145.0f, -1.25f, oz - 6.0f}, {13.0f, 1.15f, 145.0f}, {0.86f, 0.78f, 0.56f}, 3.0f, 0.0f, 0.9f, 1.0f);
        }
        if (isl.beachS) {
            AppendBox(verts, indices, {ox - 6.0f, -1.25f, oz - 145.0f}, {145.0f, 1.15f, 13.0f}, {0.86f, 0.78f, 0.56f}, 3.0f, 0.0f, 0.9f, 1.0f);
        }
        if (isl.pierN) {
            AppendBox(verts, indices, {ox - 42.0f, -0.45f, oz + 150.0f}, {4.2f, 0.22f, 18.0f}, {0.42f, 0.28f, 0.16f}, 5.0f);
            addProp(&g_Models.streetLamp, {ox - 42.0f, -0.23f, oz + 165.0f}, 0.0f, 1.0f, 1.0f, 1.0f, false);
        }

        // Semáforos reales en las intersecciones principales de la isla
        for (int ix = 1; ix <= 5; ix += 2) {
            for (int iz = 1; iz <= 5; iz += 2) {
                float rx = ox + roads[ix] + 6.4f;
                float rz = oz + roads[iz] - 6.4f;
                AppendBox(verts, indices, {rx, 2.25f, rz}, {0.10f, 2.25f, 0.10f}, {0.18f, 0.20f, 0.24f}, 5.0f);
                AppendBox(verts, indices, {rx - 1.55f, 4.35f, rz}, {1.55f, 0.09f, 0.09f}, {0.18f, 0.20f, 0.24f}, 5.0f);
                addProp(&g_Models.trafficLight, {rx - 2.35f, 3.35f, rz}, 0.0f, 1.0f, 1.0f, 1.0f, false);
            }
        }

        // Cuadrícula 6x6 de manzanas con edificios, parques y palmeras .glb reales
        std::mt19937 rng(isl.seed);
        auto rf = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };

        for (int bx = 0; bx < 6; ++bx) {
            for (int bz = 0; bz < 6; ++bz) {
                float cx = ox + kCityMin + (bx + 0.5f) * kBlockPitch;
                float cz = oz + kCityMin + (bz + 0.5f) * kBlockPitch;

                AppendBox(verts, indices, {cx, 0.11f, cz}, {15.0f, 0.11f, 15.0f}, {0.42f, 0.44f, 0.48f}, 1.0f);

                addProp(&g_Models.streetLamp, {cx + 13.8f, 0.22f, cz - 13.8f}, 0.0f, 1.0f, 1.0f, 1.0f, false);
                if ((bx + bz) % 2 == 0) {
                    addProp(&g_Models.streetLamp, {cx - 13.8f, 0.22f, cz + 13.8f}, 3.14159265f, 1.0f, 1.0f, 1.0f, false);
                }

                // Parque Central de cada isla
                if (bx == 2 && bz == 2) {
                    AppendBox(verts, indices, {cx, 0.24f, cz}, {12.5f, 0.04f, 12.5f}, {0.22f, 0.46f, 0.18f}, 4.0f);
                    AppendBox(verts, indices, {cx, 0.65f, cz}, {3.2f, 0.40f, 3.2f}, {0.72f, 0.74f, 0.78f}, 1.0f);
                    AppendBox(verts, indices, {cx, 1.80f, cz}, {0.7f, 1.20f, 0.7f}, {0.82f, 0.84f, 0.88f}, 1.0f);
                    AppendBox(verts, indices, {cx, 3.10f, cz}, {0.45f, 0.35f, 0.45f}, neonPalettes[id][1], 7.0f);
                    g_Buildings.push_back({cx - 3.3f, cx + 3.3f, cz - 3.3f, cz + 3.3f});

                    addProp(&g_Models.palm, {cx - 9.0f, 0.26f, cz - 9.0f}, 0.4f, 0.95f, 0.95f, 0.95f, true);
                    addProp(&g_Models.palm, {cx + 9.0f, 0.26f, cz - 9.0f}, 1.8f, 1.05f, 1.05f, 1.05f, true);
                    addProp(&g_Models.palm, {cx - 9.0f, 0.26f, cz + 9.0f}, 3.5f, 1.00f, 1.00f, 1.00f, true);
                    addProp(&g_Models.palm, {cx + 9.0f, 0.26f, cz + 9.0f}, 5.1f, 1.02f, 1.02f, 1.02f, true);
                    continue;
                }

                const GltfModel* bm = nullptr;
                float sy = 1.0f;
                float yaw = ((bx + bz + id) % 4) * 1.5707963f;

                if (bx == 2 && bz == 3 && (id == 0 || id == 3) && g_Models.bldgPolice.loaded) {
                    bm = &g_Models.bldgPolice;
                    sy = 1.0f;
                    yaw = 1.5707963f;
                } else if (id == 1) {
                    // METROPOLIS DOWNTOWN: Rascacielos muy altos y torres financieras
                    bool isCore = (bx >= 1 && bx <= 4 && bz >= 1 && bz <= 4);
                    int k = (bx * 3 + bz) % 4;
                    if (k <= 1)      { bm = &g_Models.bldgSkyscraper; sy = isCore ? rf(1.25f, 1.85f) : rf(0.95f, 1.35f); }
                    else if (k == 2) { bm = &g_Models.bldgApartments; sy = isCore ? rf(1.20f, 1.65f) : rf(0.90f, 1.25f); }
                    else             { bm = &g_Models.bldgBank;       sy = rf(1.05f, 1.45f); }
                } else if (id == 2) {
                    // PALM HARBOR: Resorts de playa, centros comerciales y palmeras
                    int k = (bx * 5 + bz) % 4;
                    if (k == 0)      { bm = &g_Models.bldgHotel;      sy = rf(0.95f, 1.35f); }
                    else if (k == 1) { bm = &g_Models.bldgShopping;   sy = rf(0.95f, 1.30f); }
                    else if (k == 2) { bm = &g_Models.bldgApartments; sy = rf(0.85f, 1.20f); }
                    else             { bm = &g_Models.bldgSkyscraper; sy = rf(0.80f, 1.10f); }
                } else if (id == 3) {
                    // BAYSIDE PORT: Torres portuarias, bancos y oficinas
                    int k = (bx * 7 + bz * 3) % 4;
                    if (k == 0)      { bm = &g_Models.bldgBank;       sy = rf(1.00f, 1.35f); }
                    else if (k == 1) { bm = &g_Models.bldgSkyscraper; sy = rf(0.95f, 1.45f); }
                    else if (k == 2) { bm = &g_Models.bldgShopping;   sy = rf(0.90f, 1.20f); }
                    else             { bm = &g_Models.bldgApartments; sy = rf(0.90f, 1.30f); }
                } else {
                    // SUNSET BAY: Mezcla costera Vice City
                    bool isBeachfront = (bx == 5 || bz == 0);
                    bool isDowntown   = (bx >= 1 && bx <= 4 && bz >= 1 && bz <= 4);
                    if (isBeachfront) {
                        int k = (bx + bz) % 3;
                        if (k == 0)      { bm = &g_Models.bldgHotel;    sy = rf(0.85f, 1.15f); }
                        else if (k == 1) { bm = &g_Models.bldgShopping; sy = rf(0.95f, 1.25f); }
                        else             { bm = &g_Models.bldgBank;     sy = rf(0.90f, 1.20f); }
                        yaw = (bx == 5) ? 1.5707963f : 3.14159265f;
                    } else if (isDowntown) {
                        int k = (bx * 3 + bz) % 3;
                        if (k == 0)      { bm = &g_Models.bldgSkyscraper; sy = rf(0.85f, 1.25f); }
                        else if (k == 1) { bm = &g_Models.bldgApartments; sy = rf(0.85f, 1.25f); }
                        else             { bm = &g_Models.bldgHotel;      sy = rf(1.10f, 1.45f); }
                    } else {
                        int k = (bx * 5 + bz) % 4;
                        if (k == 0)      { bm = &g_Models.bldgApartments; sy = rf(0.75f, 1.05f); }
                        else if (k == 1) { bm = &g_Models.bldgBank;       sy = rf(0.85f, 1.10f); }
                        else if (k == 2) { bm = &g_Models.bldgShopping;   sy = rf(0.90f, 1.15f); }
                        else             { bm = &g_Models.bldgHotel;      sy = rf(0.75f, 1.00f); }
                    }
                }

                if (bm && bm->loaded) {
                    float sx = 1.0f;
                    float halfW = bm->boundsSize.x * 0.5f;
                    float halfD = bm->boundsSize.z * 0.5f;
                    float maxFoot = std::max(halfW, halfD);
                    if (maxFoot > 11.8f) sx = 11.8f / maxFoot;
                    if (maxFoot < 8.0f)  sx = 9.5f / std::max(1.0f, maxFoot);

                    addProp(bm, {cx, 0.22f, cz}, yaw, sx, sy, sx, true);

                    float colHalfX = ((fabsf(sinf(yaw)) > 0.5f) ? halfD : halfW) * sx;
                    float colHalfZ = ((fabsf(sinf(yaw)) > 0.5f) ? halfW : halfD) * sx;
                    g_Buildings.push_back({cx - colHalfX - 0.15f, cx + colHalfX + 0.15f, cz - colHalfZ - 0.15f, cz + colHalfZ + 0.15f});

                    Vec3 nCol = neonPalettes[id][(bx * 5 + bz * 3) % 4];
                    float bTop = 0.22f + bm->boundsSize.y * sy;
                    AppendBox(verts, indices, {cx, bTop + 0.18f, cz}, {colHalfX * 0.72f, 0.16f, colHalfZ * 0.72f}, nCol, 7.0f);
                }

                if ((isl.beachE && bx == 5) || (isl.beachW && bx == 0)) {
                    float px = cx + (bx == 5 ? 13.5f : -13.5f);
                    addProp(&g_Models.palm, {px, 0.22f, cz - 6.0f}, rf(0.0f, 6.28f), 0.95f, rf(0.9f, 1.15f), 0.95f, true);
                    addProp(&g_Models.palm, {px, 0.22f, cz + 6.0f}, rf(0.0f, 6.28f), 0.95f, rf(0.9f, 1.15f), 0.95f, true);
                }
                if (isl.beachS && bz == 0) {
                    addProp(&g_Models.palm, {cx - 5.5f, 0.22f, cz - 13.5f}, rf(0.0f, 6.28f), 0.95f, rf(0.9f, 1.15f), 0.95f, true);
                }
            }
        }
    };

    // Construir las 4 ciudades reales
    for (int id = 0; id < 4; ++id) {
        buildIsland(id, kIslands[id]);
    }

    // Construir los 4 puentes colgantes que conectan todas las ciudades
    appendSuspensionBridge(true,   0.0f,          133.0f, 245.0f); // Puente Norte: Sunset Bay <-> Metropolis
    appendSuspensionBridge(true,  -kIslandStride, 133.0f, 245.0f); // Puente Noroeste: Palm Harbor <-> Bayside Port
    appendSuspensionBridge(false,  0.0f,         -245.0f, -133.0f); // Puente Oeste: Sunset Bay <-> Palm Harbor
    appendSuspensionBridge(false,  kIslandStride,-245.0f, -133.0f); // Puente Bahía Norte: Metropolis <-> Bayside Port

    g_cityIndexCount = static_cast<UINT>(indices.size());
    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(ModelVertex));
    vbd.Usage     = D3D11_USAGE_DEFAULT;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{};
    vsd.pSysMem = verts.data();
    g_pd3dDevice->CreateBuffer(&vbd, &vsd, &g_cityVB);

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(UINT));
    ibd.Usage     = D3D11_USAGE_DEFAULT;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{};
    isd.pSysMem = indices.data();
    g_pd3dDevice->CreateBuffer(&ibd, &isd, &g_cityIB);

    // Plano oceánico ampliado [-1200..1200] envolviendo las 4 islas
    std::vector<ModelVertex> wVerts;
    std::vector<UINT> wIdx;
    const int gridN = 32;
    const float wMin = -1200.0f, wMax = 1200.0f, step = (wMax - wMin) / gridN;
    for (int gz = 0; gz <= gridN; ++gz) {
        for (int gx = 0; gx <= gridN; ++gx) {
            float wx = wMin + gx * step;
            float wz = wMin + gz * step;
            ModelVertex mv;
            mv.pos    = {wx, kWaterY, wz};
            mv.normal = {0, 1, 0};
            mv.color  = {1, 1, 1, 1};
            mv.uv     = {(float)gx, (float)gz};
            mv.matId  = 0.0f;
            wVerts.push_back(mv);
        }
    }
    for (int gz = 0; gz < gridN; ++gz) {
        for (int gx = 0; gx < gridN; ++gx) {
            UINT i0 = gz * (gridN + 1) + gx;
            UINT i1 = i0 + 1;
            UINT i2 = i0 + (gridN + 1);
            UINT i3 = i2 + 1;
            wIdx.push_back(i0); wIdx.push_back(i2); wIdx.push_back(i1);
            wIdx.push_back(i1); wIdx.push_back(i2); wIdx.push_back(i3);
        }
    }
    g_waterIndexCount = static_cast<UINT>(wIdx.size());
    D3D11_BUFFER_DESC wvbd{};
    wvbd.ByteWidth = static_cast<UINT>(wVerts.size() * sizeof(ModelVertex));
    wvbd.Usage     = D3D11_USAGE_DEFAULT;
    wvbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA wvsd{};
    wvsd.pSysMem = wVerts.data();
    g_pd3dDevice->CreateBuffer(&wvbd, &wvsd, &g_waterVB);

    D3D11_BUFFER_DESC wibd{};
    wibd.ByteWidth = static_cast<UINT>(wIdx.size() * sizeof(UINT));
    wibd.Usage     = D3D11_USAGE_DEFAULT;
    wibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA wisd{};
    wisd.pSysMem = wIdx.data();
    g_pd3dDevice->CreateBuffer(&wibd, &wisd, &g_waterIB);
}

void ResolveBuildingCollision2D(float& x, float& z, float radius, bool& hitBuilding) {
    hitBuilding = false;
    for (const auto& b : g_Buildings) {
        float closestX = std::clamp(x, b.minX, b.maxX);
        float closestZ = std::clamp(z, b.minZ, b.maxZ);
        float dx = x - closestX;
        float dz = z - closestZ;
        float dSq = dx * dx + dz * dz;
        if (dSq < radius * radius) {
            hitBuilding = true;
            if (dSq > 1e-6f) {
                float d = sqrtf(dSq);
                x = closestX + (dx / d) * radius;
                z = closestZ + (dz / d) * radius;
            } else {
                float leftPen = fabsf(x - b.minX), rightPen = fabsf(b.maxX - x);
                float botPen  = fabsf(z - b.minZ), topPen   = fabsf(b.maxZ - z);
                float m = std::min({leftPen, rightPen, botPen, topPen});
                if (m == leftPen)       x = b.minX - radius;
                else if (m == rightPen) x = b.maxX + radius;
                else if (m == botPen)   z = b.minZ - radius;
                else                    z = b.maxZ + radius;
            }
        }
    }
}

bool IsOnBridgeSpan(float x, float z) {
    if (fabsf(x - 0.0f) <= 4.9f && z >= 130.5f && z <= 247.5f) return true;
    if (fabsf(x + kIslandStride) <= 4.9f && z >= 130.5f && z <= 247.5f) return true;
    if (fabsf(z - 0.0f) <= 4.9f && x >= -247.5f && x <= -130.5f) return true;
    if (fabsf(z - kIslandStride) <= 4.9f && x >= -247.5f && x <= -130.5f) return true;
    return false;
}

bool IsOnDryLandOrBridge(float x, float z) {
    if (IsOnBridgeSpan(x, z)) return true;
    for (const auto& isl : kIslands) {
        float lx = x - isl.ox;
        float lz = z - isl.oz;
        if (lx >= -131.5f && lx <= 131.5f && lz >= -131.5f && lz <= 131.5f) return true;
        if (isl.beachE && lx > 131.5f && lx <= 156.0f && lz >= -131.5f && lz <= 131.5f) return true;
        if (isl.beachW && lx < -131.5f && lx >= -156.0f && lz >= -131.5f && lz <= 131.5f) return true;
        if (isl.beachS && lz < -131.5f && lz >= -156.0f && lx >= -131.5f && lx <= 131.5f) return true;
    }
    return false;
}

bool MoveWithDrySlide(float& x, float& z, float prevX, float prevZ, float& speed) {
    if (IsOnDryLandOrBridge(x, z)) return false;
    if (IsOnDryLandOrBridge(x, prevZ)) {
        z = prevZ;
        return true;
    }
    if (IsOnDryLandOrBridge(prevX, z)) {
        x = prevX;
        return true;
    }
    x = prevX;
    z = prevZ;
    speed *= 0.4f;
    return true;
}

const char* GetDistrictName(float x, float z) {
    for (const auto& isl : kIslands) {
        float lx = x - isl.ox;
        float lz = z - isl.oz;
        if (lx >= -158.0f && lx <= 158.0f && lz >= -158.0f && lz <= 158.0f) {
            return isl.name;
        }
    }
    if (IsOnBridgeSpan(x, z)) return "PUENTE DE LA BAHIA";
    return "BAHIA DE SUNSET";
}

float GetGroundHeightAt(float x, float z) {
    if (fabsf(x - 0.0f) <= 6.2f && z >= 133.0f && z <= 245.0f) return 0.0f;
    if (fabsf(x + kIslandStride) <= 6.2f && z >= 133.0f && z <= 245.0f) return 0.0f;
    if (fabsf(z - 0.0f) <= 6.2f && x >= -245.0f && x <= -133.0f) return 0.0f;
    if (fabsf(z - kIslandStride) <= 6.2f && x >= -245.0f && x <= -133.0f) return 0.0f;

    for (const auto& isl : kIslands) {
        float lx = x - isl.ox;
        float lz = z - isl.oz;
        if (lx >= -133.0f && lx <= 133.0f && lz >= -133.0f && lz <= 133.0f) {
            float rx = fmodf(fabsf(x) + 21.0f, 42.0f) - 21.0f;
            float rz = fmodf(fabsf(z) + 21.0f, 42.0f) - 21.0f;
            if (fabsf(rx) < 6.0f || fabsf(rz) < 6.0f) return 0.0f;
            return 0.22f;
        }
        if (isl.beachE && lx > 133.0f && lx <= 158.0f && lz >= -133.0f && lz <= 133.0f) return -0.10f;
        if (isl.beachW && lx < -133.0f && lx >= -158.0f && lz >= -133.0f && lz <= 133.0f) return -0.10f;
        if (isl.beachS && lz < -133.0f && lz >= -158.0f && lx >= -133.0f && lx <= 133.0f) return -0.10f;
    }
    return kWaterY - 0.5f;
}

// ============================================================
// Actores Reales: Vehículos .glb, Peatones Animados .glb y Lluvia 3D
// ============================================================
struct Car {
    Vec3  pos;
    float yaw            = 0.0f;
    float speed          = 0.0f;
    float nitro          = 100.0f;
    Vec3  color;
    int   modelKind      = 0; // 0=Aventador, 1=CarConcept, 2=SportCoupe, 3=PoliceSportCoupe, 4=MilkTruck
    bool  isPolice       = false;
    bool  drifting       = false;
    bool  nitroOn        = false;
    int   axisDir        = 0;
    float aiTurnCooldown = 0.0f;
};

struct Pedestrian {
    Vec3  pos;
    float yaw       = 0.0f;
    float walkPhase = 0.0f;
    float timer     = 0.0f;
    int   modelKind = 0; // 0=CesiumMan, 1=Soldier, 2=CivilianRPM
    bool  panicking = false;
};

struct Tracer {
    Vec3  pos;
    Vec3  vel;
    float life = 0.0f;
};

std::vector<Car>        g_Cars;
std::vector<Pedestrian> g_Peds;
std::vector<Tracer>     g_Tracers;
std::mt19937            g_Rng(90210u);

float RandF(float a, float b) {
    return std::uniform_real_distribution<float>(a, b)(g_Rng);
}

const GltfModel* GetCarModel(int kind) {
    switch (kind) {
        case 0: return &g_Models.aventador;
        case 1: return &g_Models.carConcept;
        case 2: return &g_Models.sportCoupe;
        case 3: return &g_Models.sportCoupe;
        case 4: return &g_Models.milkTruck;
        default: return &g_Models.aventador;
    }
}

void SpawnCityActors() {
    g_Cars.clear();
    g_Peds.clear();
    g_Tracers.clear();

    // 0: Lamborghini Aventador rojo del jugador en Avenida Central (x=0, z=36) mirando al Puente Norte y Metropolis
    Car heroCar;
    heroCar.pos       = {0.0f, 0.0f, 36.0f};
    heroCar.yaw       = 0.0f;
    heroCar.color     = {0.92f, 0.10f, 0.16f};
    heroCar.modelKind = 0;
    g_Cars.push_back(heroCar);

    // Autos cruzando el Puente Norte y el Puente Oeste + avenida frente al jugador
    {
        Car cConcept;
        cConcept.pos = {2.8f, 0.0f, 68.0f}; cConcept.axisDir = 0; cConcept.yaw = 0.0f;
        cConcept.speed = 12.0f; cConcept.modelKind = 1; cConcept.color = {0.16f, 0.58f, 0.98f};
        g_Cars.push_back(cConcept);

        Car cTaxiBridge;
        cTaxiBridge.pos = {-2.8f, 0.0f, 175.0f}; cTaxiBridge.axisDir = 2; cTaxiBridge.yaw = 3.14159f;
        cTaxiBridge.speed = 13.0f; cTaxiBridge.modelKind = 2; cTaxiBridge.color = {0.96f, 0.76f, 0.12f};
        g_Cars.push_back(cTaxiBridge);

        Car cWestBridge;
        cWestBridge.pos = {-185.0f, 0.0f, 2.8f}; cWestBridge.axisDir = 1; cWestBridge.yaw = 1.5708f;
        cWestBridge.speed = 13.5f; cWestBridge.modelKind = 2; cWestBridge.color = {0.96f, 0.45f, 0.08f};
        g_Cars.push_back(cWestBridge);
    }

    const float roads[7] = {-126.f, -84.f, -42.f, 0.f, 42.f, 84.f, 126.f};
    const Vec3 extraCols[6] = {
        {0.52f, 0.22f, 0.92f}, {1.00f, 1.00f, 1.00f}, {0.86f, 0.88f, 0.92f},
        {0.96f, 0.76f, 0.12f}, {0.16f, 0.76f, 0.48f}, {0.14f, 0.28f, 0.62f}
    };
    // 14 vehículos civiles distribuidos en las 4 ciudades
    for (int i = 0; i < 14; ++i) {
        const IslandDef& isl = kIslands[i % 4];
        Car c;
        bool horiz = (i % 2 == 0);
        int rIdx = 1 + (i % 5);
        int dirSign = (i % 3 == 0) ? 1 : -1;
        if (horiz) {
            c.pos = { isl.ox + RandF(-80.f, 80.f), 0.0f, isl.oz + roads[rIdx] + dirSign * 2.8f };
            c.axisDir = (dirSign > 0) ? 1 : 3;
            c.yaw = (c.axisDir == 1) ? 1.5708f : -1.5708f;
        } else {
            c.pos = { isl.ox + roads[rIdx] - dirSign * 2.8f, 0.0f, isl.oz + RandF(-80.f, 80.f) };
            c.axisDir = (dirSign > 0) ? 0 : 2;
            c.yaw = (c.axisDir == 0) ? 0.0f : 3.14159f;
        }
        c.speed = RandF(10.0f, 14.5f);
        c.modelKind = (i % 7 == 0) ? 4 : 2;
        c.color = (c.modelKind == 4) ? Vec3{1.0f, 1.0f, 1.0f} : extraCols[i % 6];
        g_Cars.push_back(c);
    }

    // 4 Patrullas policiales (1 patrullando por cada ciudad)
    for (int i = 0; i < 4; ++i) {
        const IslandDef& isl = kIslands[i];
        Car p;
        p.pos       = { isl.ox + 2.8f, 0.0f, isl.oz - 42.0f };
        p.axisDir   = 0;
        p.yaw       = 0.0f;
        p.speed     = 11.5f;
        p.modelKind = 3;
        p.isPolice  = true;
        p.color     = {0.06f, 0.07f, 0.10f};
        g_Cars.push_back(p);
    }

    // 36 Peatones reales animados (4 visibles frente al jugador + 32 en las 4 islas)
    const float frontPedZ[4] = {48.0f, 62.0f, 76.0f, 92.0f};
    for (int i = 0; i < 4; ++i) {
        Pedestrian ped;
        ped.pos       = { (i % 2 == 0) ? -7.5f : 7.5f, 0.22f, frontPedZ[i] };
        ped.yaw       = (i % 2 == 0) ? 0.0f : 3.14159f;
        ped.timer     = RandF(2.0f, 5.0f);
        ped.modelKind = i % 3;
        g_Peds.push_back(ped);
    }
    for (int i = 4; i < 36; ++i) {
        const IslandDef& isl = kIslands[i % 4];
        Pedestrian ped;
        int bx = static_cast<int>(g_Rng() % 6);
        int bz = static_cast<int>(g_Rng() % 6);
        float cx = isl.ox + kCityMin + (bx + 0.5f) * kBlockPitch;
        float cz = isl.oz + kCityMin + (bz + 0.5f) * kBlockPitch;
        ped.pos       = { cx + ((i % 2 == 0) ? 13.2f : -13.2f), 0.22f, cz + RandF(-12.0f, 12.0f) };
        ped.yaw       = RandF(0.0f, 6.28318f);
        ped.timer     = RandF(1.0f, 4.0f);
        ped.modelKind = i % 3;
        g_Peds.push_back(ped);
    }
}

UINT UploadDynamicEffects(
    const Vec3& eyePos,
    float rainAmount,
    float timeSec,
    int wantedLevel
) {
    static std::vector<ModelVertex> verts;
    static std::vector<UINT> indices;
    verts.clear();
    indices.clear();

    // Sirenas policiales HDR + llamas de Nitro en el escape
    for (int i = 0; i < static_cast<int>(g_Cars.size()); ++i) {
        const Car& c = g_Cars[i];
        auto carPt = [&](float lx, float ly, float lz) -> Vec3 {
            return c.pos + RotateY({lx, ly, lz}, c.yaw);
        };
        if (c.isPolice) {
            bool flash = (wantedLevel > 0) ? (fmodf(timeSec * 8.0f + i, 2.0f) < 1.0f) : true;
            Vec3 rCol = flash ? Vec3{1.4f, 0.10f, 0.15f} : Vec3{0.20f, 0.04f, 0.05f};
            Vec3 bCol = flash ? Vec3{0.05f, 0.15f, 0.40f} : Vec3{0.12f, 0.65f, 1.40f};
            AppendBox(verts, indices, carPt(-0.30f, 1.50f, -0.20f), {0.26f, 0.07f, 0.15f}, rCol, 7.0f, c.yaw);
            AppendBox(verts, indices, carPt( 0.30f, 1.50f, -0.20f), {0.26f, 0.07f, 0.15f}, bCol, 7.0f, c.yaw);
        }
        if (c.nitroOn) {
            float flame = 0.30f + 0.16f * sinf(timeSec * 45.0f);
            AppendBox(verts, indices, carPt(-0.52f, 0.34f, -2.38f), {0.09f, 0.09f, flame}, {0.22f, 0.88f, 1.00f}, 7.0f, c.yaw);
            AppendBox(verts, indices, carPt( 0.52f, 0.34f, -2.38f), {0.09f, 0.09f, flame}, {0.22f, 0.88f, 1.00f}, 7.0f, c.yaw);
        }
    }

    for (const auto& t : g_Tracers) {
        AppendBox(verts, indices, t.pos, {0.08f, 0.08f, 0.25f}, {1.00f, 0.85f, 0.30f}, 7.0f);
    }

    if (rainAmount > 0.05f) {
        int dropCount = static_cast<int>(rainAmount * 140.0f);
        for (int r = 0; r < dropCount; ++r) {
            float ox = fmodf(r * 7.13f, 44.0f) - 22.0f;
            float oz = fmodf(r * 13.71f, 44.0f) - 22.0f;
            if (ox * ox + oz * oz < 36.0f) continue; // descartar gotas < 6m para evitar barras frente a cámara
            float oy = 14.0f - fmodf(r * 3.17f + timeSec * 24.0f, 22.0f);
            Vec3 dp(eyePos.x + ox, std::max(0.1f, eyePos.y + oy - 4.0f), eyePos.z + oz);
            AppendBox(verts, indices, dp, {0.008f, 0.24f, 0.008f}, {0.55f, 0.62f, 0.72f}, 10.0f);
        }
    }

    if (verts.empty() || verts.size() > g_dynMaxVerts || indices.size() > g_dynMaxIndices) return 0;

    D3D11_MAPPED_SUBRESOURCE mv{}, mi{};
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_dynVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) {
        memcpy(mv.pData, verts.data(), verts.size() * sizeof(ModelVertex));
        g_pd3dDeviceContext->Unmap(g_dynVB, 0);
    }
    if (SUCCEEDED(g_pd3dDeviceContext->Map(g_dynIB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mi))) {
        memcpy(mi.pData, indices.data(), indices.size() * sizeof(UINT));
        g_pd3dDeviceContext->Unmap(g_dynIB, 0);
    }
    return static_cast<UINT>(indices.size());
}

// ============================================================
// DirectX 11 Setup
// ============================================================
void CreateRenderTargets(UINT width, UINT height) {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }

    auto makeHDR = [&](UINT w, UINT h, ID3D11Texture2D** tex, ID3D11RenderTargetView** rtv, ID3D11ShaderResourceView** srv) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width            = std::max<UINT>(1, w);
        d.Height           = std::max<UINT>(1, h);
        d.MipLevels        = 1;
        d.ArraySize        = 1;
        d.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1;
        d.Usage            = D3D11_USAGE_DEFAULT;
        d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&d, nullptr, tex)) && *tex) {
            g_pd3dDevice->CreateRenderTargetView(*tex, nullptr, rtv);
            g_pd3dDevice->CreateShaderResourceView(*tex, nullptr, srv);
        }
    };

    auto makeDepth = [&](UINT w, UINT h, ID3D11Texture2D** buf, ID3D11DepthStencilView** dsv) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width            = std::max<UINT>(1, w);
        d.Height           = std::max<UINT>(1, h);
        d.MipLevels        = 1;
        d.ArraySize        = 1;
        d.Format           = DXGI_FORMAT_D24_UNORM_S8_UINT;
        d.SampleDesc.Count = 1;
        d.Usage            = D3D11_USAGE_DEFAULT;
        d.BindFlags        = D3D11_BIND_DEPTH_STENCIL;
        if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&d, nullptr, buf)) && *buf) {
            g_pd3dDevice->CreateDepthStencilView(*buf, nullptr, dsv);
        }
    };

    makeHDR(width, height, &g_sceneTex, &g_sceneRTV, &g_sceneSRV);
    makeDepth(width, height, &g_depthStencilBuffer, &g_depthStencilView);

    makeHDR(width / 4, height / 4, &g_reflectTex, &g_reflectRTV, &g_reflectSRV);
    makeDepth(width / 4, height / 4, &g_reflectDepthBuf, &g_reflectDepthDSV);

    makeHDR(width / 2, height / 2, &g_roadReflTex, &g_roadReflRTV, &g_roadReflSRV);
    makeDepth(width / 2, height / 2, &g_roadReflDepthBuf, &g_roadReflDepthDSV);

    makeHDR(width / 4, height / 4, &g_bloomTexA, &g_bloomRTVA, &g_bloomSRVA);
    makeHDR(width / 4, height / 4, &g_bloomTexB, &g_bloomRTVB, &g_bloomSRVB);
}

void CleanupRenderTargets() {
    auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    rel(g_bloomSRVB); rel(g_bloomRTVB); rel(g_bloomTexB);
    rel(g_bloomSRVA); rel(g_bloomRTVA); rel(g_bloomTexA);
    rel(g_roadReflDepthDSV); rel(g_roadReflDepthBuf); rel(g_roadReflSRV); rel(g_roadReflRTV); rel(g_roadReflTex);
    rel(g_reflectDepthDSV);  rel(g_reflectDepthBuf);  rel(g_reflectSRV);  rel(g_reflectRTV);  rel(g_reflectTex);
    rel(g_depthStencilView); rel(g_depthStencilBuffer);
    rel(g_sceneSRV); rel(g_sceneRTV); rel(g_sceneTex);
    rel(g_mainRenderTargetView);
}

bool CompileShader(const char* src, const char* entry, const char* target, ID3DBlob** outBlob) {
    ID3DBlob* err = nullptr;
    HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, outBlob, &err);
    if (FAILED(hr)) {
        const char* msg = err ? static_cast<const char*>(err->GetBufferPointer()) : "Error compilando shader HLSL.";
        MessageBoxA(nullptr, msg, entry, MB_ICONERROR | MB_OK);
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

bool InitPipeline() {
    ID3DBlob *vsC = nullptr, *psC = nullptr, *psW = nullptr;
    ID3DBlob *vsS = nullptr, *psSky = nullptr, *psBH = nullptr, *psBV = nullptr, *psPost = nullptr;

    if (!CompileShader(kCityShaders, "VS", "vs_4_0", &vsC)) return false;
    if (!CompileShader(kCityShaders, "PS_City", "ps_4_0", &psC)) { vsC->Release(); return false; }
    if (!CompileShader(kCityShaders, "PS_Water", "ps_4_0", &psW)) { vsC->Release(); psC->Release(); return false; }
    if (!CompileShader(kPostShaders, "VS_Screen", "vs_4_0", &vsS)) { vsC->Release(); psC->Release(); psW->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_Sky", "ps_4_0", &psSky)) { vsC->Release(); psC->Release(); psW->Release(); vsS->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_BloomH", "ps_4_0", &psBH)) { vsC->Release(); psC->Release(); psW->Release(); vsS->Release(); psSky->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_BloomV", "ps_4_0", &psBV)) { vsC->Release(); psC->Release(); psW->Release(); vsS->Release(); psSky->Release(); psBH->Release(); return false; }
    if (!CompileShader(kPostShaders, "PS_Post", "ps_4_0", &psPost)) { vsC->Release(); psC->Release(); psW->Release(); vsS->Release(); psSky->Release(); psBH->Release(); psBV->Release(); return false; }

    g_pd3dDevice->CreateVertexShader(vsC->GetBufferPointer(), vsC->GetBufferSize(), nullptr, &g_vsCity);
    g_pd3dDevice->CreatePixelShader(psC->GetBufferPointer(), psC->GetBufferSize(), nullptr, &g_psCity);
    g_pd3dDevice->CreatePixelShader(psW->GetBufferPointer(), psW->GetBufferSize(), nullptr, &g_psWater);
    g_pd3dDevice->CreateVertexShader(vsS->GetBufferPointer(), vsS->GetBufferSize(), nullptr, &g_vsScreen);
    g_pd3dDevice->CreatePixelShader(psSky->GetBufferPointer(), psSky->GetBufferSize(), nullptr, &g_psSky);
    g_pd3dDevice->CreatePixelShader(psBH->GetBufferPointer(), psBH->GetBufferSize(), nullptr, &g_psBloomH);
    g_pd3dDevice->CreatePixelShader(psBV->GetBufferPointer(), psBV->GetBufferSize(), nullptr, &g_psBloomV);
    g_pd3dDevice->CreatePixelShader(psPost->GetBufferPointer(), psPost->GetBufferSize(), nullptr, &g_psPost);

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",        0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD",     1, DXGI_FORMAT_R32_FLOAT,          0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,  0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 68, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    g_pd3dDevice->CreateInputLayout(layout, 7, vsC->GetBufferPointer(), vsC->GetBufferSize(), &g_inputLayout);

    vsC->Release(); psC->Release(); psW->Release(); vsS->Release(); psSky->Release(); psBH->Release(); psBV->Release(); psPost->Release();

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = sizeof(CityCB);
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&cbd, nullptr, &g_cityCB);

    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth      = sizeof(SkinCB);
    sbd.Usage          = D3D11_USAGE_DYNAMIC;
    sbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    sbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&sbd, nullptr, &g_skinCB);

    D3D11_BUFFER_DESC pbd{};
    pbd.ByteWidth      = sizeof(PostCB);
    pbd.Usage          = D3D11_USAGE_DYNAMIC;
    pbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    pbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&pbd, nullptr, &g_postCB);

    D3D11_BUFFER_DESC dvbd{};
    dvbd.ByteWidth      = g_dynMaxVerts * static_cast<UINT>(sizeof(ModelVertex));
    dvbd.Usage          = D3D11_USAGE_DYNAMIC;
    dvbd.BindFlags      = D3D11_BIND_VERTEX_BUFFER;
    dvbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&dvbd, nullptr, &g_dynVB);

    D3D11_BUFFER_DESC dibd{};
    dibd.ByteWidth      = g_dynMaxIndices * static_cast<UINT>(sizeof(UINT));
    dibd.Usage          = D3D11_USAGE_DYNAMIC;
    dibd.BindFlags      = D3D11_BIND_INDEX_BUFFER;
    dibd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_pd3dDevice->CreateBuffer(&dibd, nullptr, &g_dynIB);

    // Textura blanca 1x1 para mallas sin textura embebida
    {
        uint32_t whitePixel = 0xFFFFFFFFu;
        D3D11_TEXTURE2D_DESC wtd{};
        wtd.Width            = 1;
        wtd.Height           = 1;
        wtd.MipLevels        = 1;
        wtd.ArraySize        = 1;
        wtd.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        wtd.SampleDesc.Count = 1;
        wtd.Usage            = D3D11_USAGE_DEFAULT;
        wtd.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA wsd{};
        wsd.pSysMem     = &whitePixel;
        wsd.SysMemPitch = 4;
        ID3D11Texture2D* wtex = nullptr;
        if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&wtd, &wsd, &wtex)) && wtex) {
            g_pd3dDevice->CreateShaderResourceView(wtex, nullptr, &g_whiteTexSRV);
            wtex->Release();
        }
    }

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable    = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc      = D3D11_COMPARISON_LESS;
    g_pd3dDevice->CreateDepthStencilState(&dsd, &g_depthDefaultState);

    D3D11_DEPTH_STENCIL_DESC dsdRo{};
    dsdRo.DepthEnable    = TRUE;
    dsdRo.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsdRo.DepthFunc      = D3D11_COMPARISON_LESS;
    g_pd3dDevice->CreateDepthStencilState(&dsdRo, &g_depthReadOnlyState);

    D3D11_DEPTH_STENCIL_DESC dsdOff{};
    dsdOff.DepthEnable    = FALSE;
    dsdOff.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsdOff.DepthFunc      = D3D11_COMPARISON_ALWAYS;
    g_pd3dDevice->CreateDepthStencilState(&dsdOff, &g_depthDisabledState);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode        = D3D11_FILL_SOLID;
    rd.CullMode        = D3D11_CULL_BACK;
    rd.DepthClipEnable = TRUE;
    g_pd3dDevice->CreateRasterizerState(&rd, &g_rasterSolid);

    D3D11_RASTERIZER_DESC rnc{};
    rnc.FillMode        = D3D11_FILL_SOLID;
    rnc.CullMode        = D3D11_CULL_NONE;
    rnc.DepthClipEnable = TRUE;
    g_pd3dDevice->CreateRasterizerState(&rnc, &g_rasterNoCull);

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable           = TRUE;
    bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    g_pd3dDevice->CreateBlendState(&bd, &g_blendAlpha);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    g_pd3dDevice->CreateSamplerState(&sd, &g_samplerLinear);

    D3D11_SAMPLER_DESC wsd{};
    wsd.Filter         = D3D11_FILTER_ANISOTROPIC;
    wsd.MaxAnisotropy  = 8;
    wsd.AddressU       = D3D11_TEXTURE_ADDRESS_WRAP;
    wsd.AddressV       = D3D11_TEXTURE_ADDRESS_WRAP;
    wsd.AddressW       = D3D11_TEXTURE_ADDRESS_WRAP;
    wsd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    wsd.MaxLOD         = D3D11_FLOAT32_MAX;
    g_pd3dDevice->CreateSamplerState(&wsd, &g_samplerWrap);

    return true;
}

void CleanupPipeline() {
    auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    ReleaseAllModels();
    rel(g_dynIB); rel(g_dynVB);
    rel(g_waterIB); rel(g_waterVB);
    rel(g_cityIB); rel(g_cityVB);
    rel(g_whiteTexSRV);
    rel(g_samplerWrap); rel(g_samplerLinear); rel(g_blendAlpha);
    rel(g_rasterNoCull); rel(g_rasterSolid);
    rel(g_depthDisabledState); rel(g_depthReadOnlyState); rel(g_depthDefaultState);
    rel(g_postCB); rel(g_skinCB); rel(g_cityCB); rel(g_inputLayout);
    rel(g_psPost); rel(g_psBloomV); rel(g_psBloomH); rel(g_psSky); rel(g_vsScreen);
    rel(g_psWater); rel(g_psCity); rel(g_vsCity);
}

bool CreateDeviceD3D(HWND hWnd, UINT width, UINT height) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount                        = 2;
    sd.BufferDesc.Width                   = width;
    sd.BufferDesc.Height                  = height;
    sd.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 120;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags                              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                       = hWnd;
    sd.SampleDesc.Count                   = 1;
    sd.Windowed                           = TRUE;
    sd.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT res = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        featureLevelArray, 2, D3D11_SDK_VERSION,
        &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
    );

    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            featureLevelArray, 2, D3D11_SDK_VERSION,
            &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext
        );
    }

    if (res != S_OK) return false;
    CreateRenderTargets(width, height);
    return InitPipeline();
}

void CleanupDeviceD3D() {
    CleanupPipeline();
    CleanupRenderTargets();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)        { g_pd3dDevice->Release();        g_pd3dDevice = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return true;
    }

    switch (msg) {
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_ResizeWidth  = static_cast<UINT>(LOWORD(lParam));
            g_ResizeHeight = static_cast<UINT>(HIWORD(lParam));
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();
    float mainScale = ImGui_ImplWin32_GetDpiScaleForMonitor(
        MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY)
    );

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SunsetBayGTA3DClass";
    RegisterClassExW(&wc);

    g_ScreenWidth  = static_cast<UINT>(1280 * mainScale);
    g_ScreenHeight = static_cast<UINT>(720 * mainScale);

    HWND hwnd = CreateWindowW(
        wc.lpszClassName,
        L"SUNSET BAY GTA 3D - Modelos Reales PBR + NaturalVision (120 FPS)",
        WS_OVERLAPPEDWINDOW,
        80, 60,
        static_cast<int>(g_ScreenWidth),
        static_cast<int>(g_ScreenHeight),
        nullptr, nullptr, wc.hInstance, nullptr
    );

    RECT rc{};
    GetClientRect(hwnd, &rc);
    g_ScreenWidth  = std::max<UINT>(1, rc.right - rc.left);
    g_ScreenHeight = std::max<UINT>(1, rc.bottom - rc.top);

    if (!CreateDeviceD3D(hwnd, g_ScreenWidth, g_ScreenHeight)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    LoadAllModels();
    BuildCityMesh();
    SpawnCityActors();

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 14.0f;
    ImGui::GetStyle().FrameRounding  = 8.0f;
    ImGui::GetStyle().ScaleAllSizes(mainScale);
    ImGui::GetStyle().FontScaleDpi = mainScale;

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    HANDLE frameTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    constexpr auto kFrameDuration = std::chrono::microseconds(8333); // 120 FPS

    // Inicia dentro del Lamborghini Aventador real en Ocean Blvd mirando la ciudad mojada
    int   playerCarIdx    = 0;
    Vec3  playerPos       = g_Cars[0].pos;
    float playerYaw       = g_Cars[0].yaw;
    float playerVelY      = 0.0f;
    float playerWalkPhase = 0.0f;
    bool  playerMoving    = false;
    bool  playerSprinting = false;
    bool  playerGrounded  = true;

    float camYaw          = 0.0f;
    float camPitch        = 0.16f;
    float currentFovDeg   = 68.0f;

    int   cash            = 12500;
    int   wantedLevel     = 0;
    float wantedDecay     = 0.0f;
    float timeOfDay       = 0.82f;
    bool  autoDayCycle    = false;
    float wetness         = 0.78f;
    float rainAmount      = 0.0f;
    float bloomIntensity  = 0.65f;
    float godRayStrength  = 0.90f;
    float sensitivity     = 0.0024f;
    bool  playing         = false;

    bool prevEsc = false, prevE = false, prevLmb = false;
    POINT lastCenter{};

    auto setCursorLock = [&](bool lock) {
        playing = lock;
        if (lock) {
            RECT r{};
            GetClientRect(hwnd, &r);
            POINT c{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
            ClientToScreen(hwnd, &c);
            lastCenter = c;
            SetCursorPos(c.x, c.y);
            ShowCursor(FALSE);
        } else {
            ShowCursor(TRUE);
        }
    };

    // Paletas pre-evaluadas por frame para skinning rápido en GPU
    std::vector<Mat4> soldierIdleBones(96), soldierWalkBones(96), soldierRunBones(96), playerSoldierBones(96);
    std::vector<std::vector<Mat4>> cesiumWalkBones(4, std::vector<Mat4>(96));

    bool running = true;
    while (running) {
        const auto frameStart = std::chrono::steady_clock::now();

        MSG msg;
        while (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            Sleep(8);
            continue;
        }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTargets();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ScreenWidth  = g_ResizeWidth;
            g_ScreenHeight = g_ResizeHeight;
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTargets(g_ScreenWidth, g_ScreenHeight);
        }

        const float dt = std::min(io.DeltaTime, 0.05f);
        const float timeSec = static_cast<float>(ImGui::GetTime());
        if (autoDayCycle) {
            timeOfDay = fmodf(timeOfDay + dt * 0.012f, 1.0f);
        }

        bool curEsc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (curEsc && !prevEsc && playing) setCursorLock(false);
        prevEsc = curEsc;

        int nearestCarIdx = -1;
        float nearestCarDist = 4.8f;
        if (playerCarIdx < 0) {
            for (int i = 0; i < static_cast<int>(g_Cars.size()); ++i) {
                Vec3 d = g_Cars[i].pos - playerPos;
                float dist = sqrtf(d.x * d.x + d.z * d.z);
                if (dist < nearestCarDist) {
                    nearestCarDist = dist;
                    nearestCarIdx = i;
                }
            }
        }

        bool curE = ((GetAsyncKeyState('E') & 0x8000) != 0) || ((GetAsyncKeyState('F') & 0x8000) != 0);
        if (playing && curE && !prevE) {
            if (playerCarIdx >= 0) {
                const Car& c = g_Cars[playerCarIdx];
                Vec3 side(cosf(c.yaw), 0.0f, -sinf(c.yaw));
                playerPos = c.pos - side * 2.3f;
                playerPos.y = GetGroundHeightAt(playerPos.x, playerPos.z);
                playerYaw = c.yaw;
                g_Cars[playerCarIdx].drifting = false;
                g_Cars[playerCarIdx].nitroOn  = false;
                playerCarIdx = -1;
            } else if (nearestCarIdx >= 0) {
                playerCarIdx = nearestCarIdx;
                if (g_Cars[playerCarIdx].isPolice && wantedLevel < 2) {
                    wantedLevel = 2;
                }
            }
        }
        prevE = curE;

        float targetFovDeg = 68.0f;
        playerMoving = false;
        playerSprinting = false;

        if (playing && GetForegroundWindow() == hwnd) {
            POINT curPos{};
            GetCursorPos(&curPos);
            float mdx = static_cast<float>(curPos.x - lastCenter.x);
            float mdy = static_cast<float>(curPos.y - lastCenter.y);
            camYaw   += mdx * sensitivity;
            camPitch += mdy * sensitivity;
            camPitch  = std::clamp(camPitch, -0.18f, 1.15f);
            SetCursorPos(lastCenter.x, lastCenter.y);

            if (playerCarIdx >= 0) {
                Car& car = g_Cars[playerCarIdx];
                bool accel = (GetAsyncKeyState('W') & 0x8000) != 0;
                bool brake = (GetAsyncKeyState('S') & 0x8000) != 0;
                bool left  = (GetAsyncKeyState('A') & 0x8000) != 0;
                bool right = (GetAsyncKeyState('D') & 0x8000) != 0;
                car.drifting = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
                bool wantNitro = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

                car.nitroOn = wantNitro && accel && car.nitro > 2.0f;
                if (car.nitroOn) {
                    car.nitro = std::max(0.0f, car.nitro - 28.0f * dt);
                    targetFovDeg = 82.0f;
                } else {
                    car.nitro = std::min(100.0f, car.nitro + 12.0f * dt);
                }

                float maxSpd = car.nitroOn ? 50.0f : 36.0f;
                if (accel)      car.speed += (car.nitroOn ? 38.0f : 24.0f) * dt;
                else if (brake) car.speed -= 28.0f * dt;
                else            car.speed *= powf(0.28f, dt);
                if (car.drifting) car.speed *= powf(0.45f, dt);
                car.speed = std::clamp(car.speed, -14.0f, maxSpd);

                float steerInput = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
                float steerFactor = std::min(fabsf(car.speed) / 6.0f, 1.0f);
                float turnRate = car.drifting ? 3.1f : 2.15f;
                if (car.speed < -0.2f) steerInput = -steerInput;
                car.yaw += steerInput * turnRate * steerFactor * dt;

                if (fabsf(mdx) < 1.5f && fabsf(car.speed) > 2.0f) {
                    float diff = WrapAngle(car.yaw - camYaw);
                    camYaw += diff * std::clamp(dt * 3.5f, 0.0f, 1.0f);
                }

                float prevX = car.pos.x, prevZ = car.pos.z;
                car.pos.x += sinf(car.yaw) * car.speed * dt;
                car.pos.z += cosf(car.yaw) * car.speed * dt;
                if (MoveWithDrySlide(car.pos.x, car.pos.z, prevX, prevZ, car.speed)) {
                    car.speed *= 0.88f;
                }

                bool hitB = false;
                ResolveBuildingCollision2D(car.pos.x, car.pos.z, 1.65f, hitB);
                if (hitB) {
                    car.speed *= -0.35f;
                    MoveWithDrySlide(car.pos.x, car.pos.z, prevX, prevZ, car.speed);
                }
                car.pos.y = GetGroundHeightAt(car.pos.x, car.pos.z);
                playerPos = car.pos;
            } else {
                Vec3 fwd(sinf(camYaw), 0.0f, cosf(camYaw));
                Vec3 rgt(cosf(camYaw), 0.0f, -sinf(camYaw));
                Vec3 move;
                if (GetAsyncKeyState('W') & 0x8000) move = move + fwd;
                if (GetAsyncKeyState('S') & 0x8000) move = move - fwd;
                if (GetAsyncKeyState('D') & 0x8000) move = move + rgt;
                if (GetAsyncKeyState('A') & 0x8000) move = move - rgt;

                playerSprinting = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                float spd = playerSprinting ? 9.5f : 5.4f;
                if (Dot(move, move) > 0.001f) {
                    playerMoving = true;
                    move = Normalize(move);
                    playerYaw = atan2f(move.x, move.z);
                    float prevPX = playerPos.x, prevPZ = playerPos.z;
                    playerPos.x += move.x * spd * dt;
                    playerPos.z += move.z * spd * dt;
                    float dummySpd = spd;
                    MoveWithDrySlide(playerPos.x, playerPos.z, prevPX, prevPZ, dummySpd);
                    bool dummy = false;
                    ResolveBuildingCollision2D(playerPos.x, playerPos.z, 0.45f, dummy);
                    MoveWithDrySlide(playerPos.x, playerPos.z, prevPX, prevPZ, dummySpd);
                    playerWalkPhase += dt * (playerSprinting ? 12.5f : 8.5f);
                } else {
                    playerWalkPhase = 0.0f;
                }

                if ((GetAsyncKeyState(VK_SPACE) & 0x8000) && playerGrounded) {
                    playerVelY = 7.6f;
                    playerGrounded = false;
                }
                playerVelY -= 20.0f * dt;
                playerPos.y += playerVelY * dt;
                float groundY = GetGroundHeightAt(playerPos.x, playerPos.z);
                if (playerPos.y <= groundY) {
                    playerPos.y = groundY;
                    playerVelY = 0.0f;
                    playerGrounded = true;
                }

                bool curLmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                if (curLmb && !prevLmb) {
                    Vec3 shootDir = Normalize({sinf(camYaw) * cosf(camPitch * 0.4f), -sinf(camPitch * 0.35f), cosf(camYaw) * cosf(camPitch * 0.4f)});
                    playerYaw = camYaw;
                    Tracer tr;
                    tr.pos = {playerPos.x, playerPos.y + 1.25f, playerPos.z};
                    tr.vel = shootDir * 75.0f;
                    tr.life = 0.75f;
                    g_Tracers.push_back(tr);

                    for (auto& p : g_Peds) {
                        Vec3 dp = p.pos - playerPos;
                        if (Dot(dp, dp) < 28.0f * 28.0f) {
                            p.panicking = true;
                            p.yaw = atan2f(dp.x, dp.z);
                        }
                    }
                }
                prevLmb = curLmb;
            }
        }
        currentFovDeg += (targetFovDeg - currentFovDeg) * std::clamp(dt * 8.0f, 0.0f, 1.0f);

        for (int i = 0; i < static_cast<int>(g_Cars.size()); ++i) {
            if (i == playerCarIdx) continue;
            Car& c = g_Cars[i];
            c.aiTurnCooldown = std::max(0.0f, c.aiTurnCooldown - dt);

            if (c.isPolice && wantedLevel > 0) {
                Vec3 toP = playerPos - c.pos;
                float targetYaw = atan2f(toP.x, toP.z);
                float diff = WrapAngle(targetYaw - c.yaw);
                c.yaw += std::clamp(diff, -2.4f * dt, 2.4f * dt);
                c.speed = 16.0f + wantedLevel * 2.2f;
            } else {
                float targetYaw = (c.axisDir == 0) ? 0.0f : (c.axisDir == 1 ? 1.5708f : (c.axisDir == 2 ? 3.14159f : -1.5708f));
                float diff = WrapAngle(targetYaw - c.yaw);
                c.yaw += diff * std::clamp(dt * 6.0f, 0.0f, 1.0f);

                bool onBridge = IsOnBridgeSpan(c.pos.x, c.pos.z);
                if (!onBridge) {
                    float rx = fmodf(fabsf(c.pos.x) + 21.0f, 42.0f) - 21.0f;
                    float rz = fmodf(fabsf(c.pos.z) + 21.0f, 42.0f) - 21.0f;
                    if (fabsf(rx) < 1.4f && fabsf(rz) < 1.4f && c.aiTurnCooldown <= 0.0f) {
                        if ((g_Rng() % 3) == 0) {
                            c.axisDir = (c.axisDir + ((g_Rng() % 2) ? 1 : 3)) % 4;
                        }
                        c.aiTurnCooldown = 1.6f;
                    }
                    // Permitir cruzar puentes si va alineado a x=0, x=-378, z=0 o z=378
                    float ox = (c.pos.x < -189.0f) ? -kIslandStride : 0.0f;
                    float oz = (c.pos.z >  189.0f) ?  kIslandStride : 0.0f;
                    float lx = c.pos.x - ox, lz = c.pos.z - oz;
                    bool onNorthLine = (fabsf(c.pos.x) < 5.5f || fabsf(c.pos.x + kIslandStride) < 5.5f);
                    bool onWestLine  = (fabsf(c.pos.z) < 5.5f || fabsf(c.pos.z - kIslandStride) < 5.5f);
                    if (lx >  122.0f && c.axisDir == 1 && !(ox < -100.0f && onWestLine))  c.axisDir = 3;
                    if (lx < -122.0f && c.axisDir == 3 && !(ox > -100.0f && onWestLine))  c.axisDir = 1;
                    if (lz >  122.0f && c.axisDir == 0 && !(oz <  100.0f && onNorthLine)) c.axisDir = 2;
                    if (lz < -122.0f && c.axisDir == 2 && !(oz >  100.0f && onNorthLine)) c.axisDir = 0;
                }
            }

            float prevX = c.pos.x, prevZ = c.pos.z;
            c.pos.x += sinf(c.yaw) * c.speed * dt;
            c.pos.z += cosf(c.yaw) * c.speed * dt;
            bool hitB = false;
            ResolveBuildingCollision2D(c.pos.x, c.pos.z, 1.6f, hitB);
            float tmpSpd = c.speed;
            if (MoveWithDrySlide(c.pos.x, c.pos.z, prevX, prevZ, tmpSpd) || hitB) {
                c.axisDir = (c.axisDir + 2) % 4;
                c.yaw = WrapAngle(c.yaw + 1.57f);
            }
            c.pos.y = GetGroundHeightAt(c.pos.x, c.pos.z);

            if (playerCarIdx >= 0) {
                Car& pc = g_Cars[playerCarIdx];
                Vec3 d = pc.pos - c.pos;
                float dSq = d.x * d.x + d.z * d.z;
                if (dSq < 3.2f * 3.2f && dSq > 0.001f) {
                    float dist = sqrtf(dSq);
                    Vec3 n(d.x / dist, 0.0f, d.z / dist);
                    pc.pos = pc.pos + n * ((3.2f - dist) * 0.5f);
                    c.pos  = c.pos  - n * ((3.2f - dist) * 0.5f);
                    if (fabsf(pc.speed) > 12.0f) {
                        pc.speed *= 0.65f;
                        if (c.isPolice || wantedLevel == 0) {
                            wantedLevel = std::min(5, wantedLevel + 1);
                            wantedDecay = 18.0f;
                        }
                    }
                }
            }
        }

        for (auto& p : g_Peds) {
            p.timer -= dt;
            if (p.timer <= 0.0f) {
                p.yaw += RandF(-1.4f, 1.4f);
                p.timer = RandF(2.0f, 5.0f);
                if (p.panicking && RandF(0, 1) > 0.5f) p.panicking = false;
            }
            float spd = p.panicking ? 5.2f : 1.6f;
            float prevPX = p.pos.x, prevPZ = p.pos.z;
            p.pos.x += sinf(p.yaw) * spd * dt;
            p.pos.z += cosf(p.yaw) * spd * dt;
            bool hitB = false;
            ResolveBuildingCollision2D(p.pos.x, p.pos.z, 0.45f, hitB);
            float tmpS = spd;
            if (MoveWithDrySlide(p.pos.x, p.pos.z, prevPX, prevPZ, tmpS) || hitB) p.yaw += 2.1f;
            p.pos.y = GetGroundHeightAt(p.pos.x, p.pos.z);
            p.walkPhase += dt * (p.panicking ? 11.0f : 5.0f);
        }

        for (int i = static_cast<int>(g_Tracers.size()) - 1; i >= 0; --i) {
            Tracer& tr = g_Tracers[i];
            tr.pos = tr.pos + tr.vel * dt;
            tr.life -= dt;
            bool remove = (tr.life <= 0.0f);

            for (int c = 0; c < static_cast<int>(g_Cars.size()) && !remove; ++c) {
                if (c == playerCarIdx) continue;
                Vec3 d = tr.pos - g_Cars[c].pos;
                if (fabsf(d.x) < 1.3f && fabsf(d.z) < 2.2f && tr.pos.y < 1.6f) {
                    cash += 150;
                    wantedLevel = std::min(5, wantedLevel + 1);
                    wantedDecay = 20.0f;
                    remove = true;
                }
            }
            if (remove) g_Tracers.erase(g_Tracers.begin() + i);
        }

        if (wantedLevel > 0) {
            wantedDecay -= dt;
            if (wantedDecay <= 0.0f) {
                --wantedLevel;
                wantedDecay = 15.0f;
            }
        }

        // Evaluar animaciones esqueléticas reales 1 vez por cuadro
        if (g_Models.soldier.loaded) {
            EvaluateGltfSkin(g_Models.soldier, g_Models.soldierIdleClip, timeSec, soldierIdleBones.data());
            EvaluateGltfSkin(g_Models.soldier, g_Models.soldierWalkClip, timeSec * 1.15f, soldierWalkBones.data());
            EvaluateGltfSkin(g_Models.soldier, g_Models.soldierRunClip,  timeSec * 1.25f, soldierRunBones.data());
            if (playerCarIdx < 0) {
                int pClip = !playerMoving ? g_Models.soldierIdleClip : (playerSprinting ? g_Models.soldierRunClip : g_Models.soldierWalkClip);
                EvaluateGltfSkin(g_Models.soldier, pClip, timeSec * (playerSprinting ? 1.3f : 1.0f), playerSoldierBones.data());
            }
        }
        if (g_Models.cesiumMan.loaded) {
            for (int ph = 0; ph < 4; ++ph) {
                EvaluateGltfSkin(g_Models.cesiumMan, g_Models.cesiumWalkClip, timeSec + ph * 0.48f, cesiumWalkBones[ph].data());
            }
        }

        // ============================================================
        // CÁMARA E ILUMINACIÓN
        // ============================================================
        Vec3 targetFocus = (playerCarIdx >= 0) ? (g_Cars[playerCarIdx].pos + Vec3(0, 1.35f, 0)) : (playerPos + Vec3(0, 1.55f, 0));
        float camDist = (playerCarIdx >= 0) ? 6.8f : 5.2f;
        Vec3 camBack(sinf(camYaw) * cosf(camPitch), -sinf(camPitch), cosf(camYaw) * cosf(camPitch));
        Vec3 eyePos = targetFocus - camBack * camDist;
        eyePos.y = std::max(eyePos.y, kWaterY + 0.65f);
        Vec3 camFwd = Normalize(targetFocus - eyePos);
        Vec3 camRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, camFwd));
        Vec3 camUp = Cross(camFwd, camRight);

        float sunAngle = (timeOfDay * 0.92f + 0.04f) * 3.14159265f;
        Vec3 sunDir = Normalize({ -0.42f, std::max(0.08f, sinf(sunAngle) * 0.85f), 0.72f + cosf(sunAngle) * 0.4f });
        float dayH = std::clamp((sinf(sunAngle) - 0.12f) / 0.72f, 0.0f, 1.0f);
        float nightFactor = std::clamp((0.28f - sinf(sunAngle)) / 0.28f, 0.0f, 1.0f);
        float sunsetAmt = std::clamp(1.0f - fabsf(timeOfDay - 0.80f) / 0.18f, 0.0f, 1.0f);

        auto lerpV4 = [](Vec4 a, Vec4 b, float t) -> Vec4 {
            return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1.0f };
        };
        Vec4 sunColor   = lerpV4({1.00f, 0.66f, 0.42f, 1.0f}, {1.00f, 0.96f, 0.88f, 1.0f}, dayH);
        Vec4 skyHorizon = lerpV4({0.98f, 0.64f, 0.56f, 1.0f}, {0.66f, 0.84f, 0.98f, 1.0f}, dayH);
        Vec4 skyZenith  = lerpV4({0.34f, 0.30f, 0.58f, 1.0f}, {0.18f, 0.46f, 0.86f, 1.0f}, dayH);
        if (sunsetAmt > 0.01f) {
            skyHorizon = lerpV4(skyHorizon, {1.00f, 0.56f, 0.48f, 1.0f}, sunsetAmt * 0.65f);
            skyZenith  = lerpV4(skyZenith,  {0.28f, 0.24f, 0.52f, 1.0f}, sunsetAmt * 0.65f);
        }
        skyHorizon = lerpV4(skyHorizon, {0.06f, 0.08f, 0.16f, 1.0f}, nightFactor);
        skyZenith  = lerpV4(skyZenith,  {0.02f, 0.03f, 0.08f, 1.0f}, nightFactor);
        sunColor   = lerpV4(sunColor,   {0.25f, 0.32f, 0.50f, 1.0f}, nightFactor);

        float aspect = static_cast<float>(g_ScreenWidth) / static_cast<float>(std::max<UINT>(1, g_ScreenHeight));
        float fovRad = currentFovDeg * (3.14159265f / 180.0f);
        Mat4 view     = Mat4::LookToLH(eyePos, camFwd, {0.0f, 1.0f, 0.0f});
        Mat4 proj     = Mat4::PerspectiveFovLH(fovRad, aspect, 0.20f, 1100.0f);
        Mat4 viewProj = view * proj;

        // Reflejo planar del océano (y = kWaterY)
        Vec3 reflEye(eyePos.x, 2.0f * kWaterY - eyePos.y, eyePos.z);
        Vec3 reflFwd = Normalize(Vec3(camFwd.x, -camFwd.y, camFwd.z));
        Vec3 reflRight = Normalize(Cross({0.0f, 1.0f, 0.0f}, reflFwd));
        Vec3 reflUp = Cross(reflFwd, reflRight);
        Mat4 reflViewProj = Mat4::LookToLH(reflEye, reflFwd, {0.0f, 1.0f, 0.0f}) * proj;

        // Reflejo planar de los charcos del asfalto (y = 0.0f)
        Vec3 roadReflEye(eyePos.x, -eyePos.y, eyePos.z);
        Mat4 roadReflViewProj = Mat4::LookToLH(roadReflEye, reflFwd, {0.0f, 1.0f, 0.0f}) * proj;

        UINT dynIndexCount = UploadDynamicEffects(eyePos, rainAmount, timeSec, wantedLevel);
        float nitroFactor = (playerCarIdx >= 0 && g_Cars[playerCarIdx].nitroOn) ? 1.0f : 0.0f;

        auto updatePostCB = [&](const Vec3& fwd, const Vec3& rgt, const Vec3& up, float sunU, float sunV, float sunVis, float invW, float invH) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_postCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<PostCB*>(m.pData);
                cb->sunScreenUV = {sunU, sunV, sunVis, godRayStrength * (1.0f - nightFactor * 0.85f)};
                cb->camForward  = {fwd.x, fwd.y, fwd.z, 0};
                cb->camRight    = {rgt.x, rgt.y, rgt.z, 0};
                cb->camUp       = {up.x,  up.y,  up.z,  0};
                cb->sunDir      = {sunDir.x, sunDir.y, sunDir.z, 0};
                cb->sunColor    = sunColor;
                cb->skyHorizon  = skyHorizon;
                cb->skyZenith   = skyZenith;
                cb->aspect      = aspect;
                cb->tanHalfFov  = tanf(fovRad * 0.5f);
                cb->timeSec     = timeSec;
                cb->nitroFactor = nitroFactor;
                cb->texelSize   = {invW, invH, bloomIntensity, rainAmount};
                g_pd3dDeviceContext->Unmap(g_postCB, 0);
            }
        };

        auto drawSky = [&](const Vec3& fwd, const Vec3& rgt, const Vec3& up, float sunU, float sunV, float sunVis) {
            updatePostCB(fwd, rgt, up, sunU, sunV, sunVis, 1.0f / g_ScreenWidth, 1.0f / g_ScreenHeight);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(nullptr);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
            g_pd3dDeviceContext->PSSetShader(g_psSky, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
            g_pd3dDeviceContext->Draw(3, 0);
        };

        auto setCityCB = [&](const Mat4& world, const Mat4& vp, const Vec3& cPos, float clipPlaneY, float clipMode, const Vec4& tint, const Vec4& emis) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_cityCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* cb = static_cast<CityCB*>(m.pData);
                cb->world            = world.Transpose();
                cb->viewProj         = vp.Transpose();
                cb->reflViewProj     = reflViewProj.Transpose();
                cb->roadReflViewProj = roadReflViewProj.Transpose();
                cb->sunDir           = {sunDir.x, sunDir.y, sunDir.z, 0};
                cb->sunColor         = sunColor;
                cb->skyHorizon       = skyHorizon;
                cb->skyZenith        = skyZenith;
                cb->camPos           = {cPos.x, cPos.y, cPos.z, 0};
                cb->waterY           = kWaterY;
                cb->clipPlaneY       = clipPlaneY;
                cb->clipMode         = clipMode;
                cb->timeSec          = timeSec;
                cb->nightFactor      = nightFactor;
                cb->wetness          = wetness;
                cb->tintColor        = tint;
                cb->emissiveCol      = emis;
                g_pd3dDeviceContext->Unmap(g_cityCB, 0);
            }
        };

        auto setSkinBones = [&](const Mat4* bones) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(g_pd3dDeviceContext->Map(g_skinCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
                auto* sb = static_cast<SkinCB*>(m.pData);
                if (bones) {
                    for (int k = 0; k < 96; ++k) sb->bones[k] = bones[k].Transpose();
                    sb->skinParams = {1.0f, 0.0f, 0.0f, 0.0f};
                } else {
                    sb->skinParams = {0.0f, 0.0f, 0.0f, 0.0f};
                }
                g_pd3dDeviceContext->Unmap(g_skinCB, 0);
            }
        };

        auto drawGltf = [&](const GltfModel& mdl, const Mat4& world, const Mat4& vp, const Vec3& cPos, float clipPlaneY, float clipMode, const Vec3& paintCol, bool paintOverride) {
            if (!mdl.loaded) return;
            UINT stride = sizeof(ModelVertex), offset = 0;
            g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &mdl.vb, &stride, &offset);
            g_pd3dDeviceContext->IASetIndexBuffer(mdl.ib, DXGI_FORMAT_R32_UINT, 0);

            bool prevDS = false;
            int prevTex = -999;
            bool cbInitialized = false;
            Vec4 prevTint{}, prevEmis{};
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);

            for (const auto& sub : mdl.submeshes) {
                if (sub.doubleSided != prevDS) {
                    g_pd3dDeviceContext->RSSetState(sub.doubleSided ? g_rasterNoCull : g_rasterSolid);
                    prevDS = sub.doubleSided;
                }
                if (sub.texIndex != prevTex) {
                    ID3D11ShaderResourceView* srv = (sub.texIndex >= 0 && sub.texIndex < static_cast<int>(mdl.textures.size()) && mdl.textures[sub.texIndex])
                        ? mdl.textures[sub.texIndex]
                        : g_whiteTexSRV;
                    g_pd3dDeviceContext->PSSetShaderResources(2, 1, &srv);
                    prevTex = sub.texIndex;
                }
                Vec4 tint = (paintOverride && sub.paintable)
                    ? Vec4{paintCol.x, paintCol.y, paintCol.z, 1.0f}
                    : Vec4{1.0f, 1.0f, 1.0f, 0.0f};
                Vec4 emis{sub.emissiveColor.x, sub.emissiveColor.y, sub.emissiveColor.z, 0.0f};
                if (!cbInitialized ||
                    tint.x != prevTint.x || tint.y != prevTint.y || tint.z != prevTint.z || tint.w != prevTint.w ||
                    emis.x != prevEmis.x || emis.y != prevEmis.y || emis.z != prevEmis.z) {
                    setCityCB(world, vp, cPos, clipPlaneY, clipMode, tint, emis);
                    prevTint = tint;
                    prevEmis = emis;
                    cbInitialized = true;
                }
                g_pd3dDeviceContext->DrawIndexed(sub.indexCount, sub.indexStart, 0);
            }
            if (prevDS) g_pd3dDeviceContext->RSSetState(g_rasterSolid);
        };

        auto drawCityAndActors = [&](const Mat4& vp, const Vec3& cPos, const Vec3& viewFwd, float clipPlaneY, float clipMode, bool isReflPass, bool skipHighPoly) {
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDefaultState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterSolid);
            g_pd3dDeviceContext->IASetInputLayout(g_inputLayout);
            g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            g_pd3dDeviceContext->VSSetShader(g_vsCity, nullptr, 0);
            g_pd3dDeviceContext->VSSetConstantBuffers(0, 1, &g_cityCB);
            g_pd3dDeviceContext->VSSetConstantBuffers(1, 1, &g_skinCB);
            g_pd3dDeviceContext->PSSetShader(g_psCity, nullptr, 0);
            g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_cityCB);
            ID3D11SamplerState* samps[2] = { g_samplerLinear, g_samplerWrap };
            g_pd3dDeviceContext->PSSetSamplers(0, 2, samps);

            // Mallas estáticas sin skinning
            setSkinBones(nullptr);
            g_pd3dDeviceContext->PSSetShaderResources(2, 1, &g_whiteTexSRV);
            setCityCB(Mat4::Identity(), vp, cPos, clipPlaneY, clipMode, {1,1,1,0}, {0,0,0,0});

            UINT stride = sizeof(ModelVertex), offset = 0;
            if (g_cityVB && g_cityIB && g_cityIndexCount > 0) {
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_cityVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(g_cityIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(g_cityIndexCount, 0, 0);
            }
            if (dynIndexCount > 0) {
                g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_dynVB, &stride, &offset);
                g_pd3dDeviceContext->IASetIndexBuffer(g_dynIB, DXGI_FORMAT_R32_UINT, 0);
                g_pd3dDeviceContext->DrawIndexed(dynIndexCount, 0, 0);
            }

            // Edificios, palmeras, semáforos y farolas .glb con frustum-cull rápido
            float viewMaxBase = isReflPass ? 260.0f : 520.0f;
            for (const auto& sp : g_StaticProps) {
                if (isReflPass && !sp.inReflPass) continue;
                Vec3 d = sp.center - cPos;
                if (Dot(d, viewFwd) < -sp.cullRadius) continue;
                float maxDist = sp.cullRadius + viewMaxBase;
                if (Dot(d, d) > maxDist * maxDist) continue;
                drawGltf(*sp.model, sp.world, vp, cPos, clipPlaneY, clipMode, {1,1,1}, false);
            }

            // Vehículos reales .glb (Aventador, CarConcept, SportCoupe, MilkTruck)
            float carMaxDistSq = isReflPass ? (85.0f * 85.0f) : (180.0f * 180.0f);
            for (int i = 0; i < static_cast<int>(g_Cars.size()); ++i) {
                const Car& c = g_Cars[i];
                Vec3 d = c.pos - cPos;
                if (Dot(d, viewFwd) < -5.0f) continue;
                if (Dot(d, d) > carMaxDistSq) continue;
                const GltfModel* cm = GetCarModel(c.modelKind);
                if (!cm || !cm->loaded) continue;
                if (skipHighPoly && cm->triCount > 30000) continue;
                Mat4 world = Mat4::RotationY(c.yaw) * Mat4::Translation(c.pos.x, c.pos.y, c.pos.z);
                drawGltf(*cm, world, vp, cPos, clipPlaneY, clipMode, c.color, true);
            }

            // Personas reales (Jugador Soldier.glb + Peatones CesiumMan / Soldier / ReadyPlayerMe)
            if (!isReflPass) {
                if (playerCarIdx < 0 && g_Models.soldier.loaded) {
                    setSkinBones(playerSoldierBones.data());
                    Mat4 pw = Mat4::RotationY(playerYaw) * Mat4::Translation(playerPos.x, playerPos.y, playerPos.z);
                    drawGltf(g_Models.soldier, pw, vp, cPos, clipPlaneY, clipMode, {1,1,1}, false);
                }

                if (g_Models.soldier.loaded) {
                    for (const auto& p : g_Peds) {
                        if (p.modelKind != 1) continue;
                        Vec3 d = p.pos - cPos;
                        if (Dot(d, viewFwd) < -2.0f || Dot(d, d) > 95.0f * 95.0f) continue;
                        setSkinBones(p.panicking ? soldierRunBones.data() : soldierWalkBones.data());
                        Mat4 pw = Mat4::RotationY(p.yaw) * Mat4::Translation(p.pos.x, p.pos.y, p.pos.z);
                        drawGltf(g_Models.soldier, pw, vp, cPos, clipPlaneY, clipMode, {1,1,1}, false);
                    }
                }
                if (g_Models.cesiumMan.loaded) {
                    int pid = 0;
                    for (const auto& p : g_Peds) {
                        if (p.modelKind != 0) continue;
                        Vec3 d = p.pos - cPos;
                        if (Dot(d, viewFwd) < -2.0f || Dot(d, d) > 95.0f * 95.0f) { ++pid; continue; }
                        setSkinBones(cesiumWalkBones[pid % 4].data());
                        Mat4 pw = Mat4::RotationY(p.yaw) * Mat4::Translation(p.pos.x, p.pos.y, p.pos.z);
                        drawGltf(g_Models.cesiumMan, pw, vp, cPos, clipPlaneY, clipMode, {1,1,1}, false);
                        ++pid;
                    }
                }
                if (g_Models.civilianRpm.loaded) {
                    setSkinBones(nullptr);
                    for (const auto& p : g_Peds) {
                        if (p.modelKind != 2) continue;
                        Vec3 d = p.pos - cPos;
                        if (Dot(d, viewFwd) < -2.0f || Dot(d, d) > 95.0f * 95.0f) continue;
                        float sway = sinf(p.walkPhase) * 0.04f;
                        Mat4 pw = Mat4::RotationY(p.yaw + sway) * Mat4::Translation(p.pos.x, p.pos.y + fabsf(sway) * 0.6f, p.pos.z);
                        drawGltf(g_Models.civilianRpm, pw, vp, cPos, clipPlaneY, clipMode, {1,1,1}, false);
                    }
                }
            }
            setSkinBones(nullptr);
        };

        const float clearCol[4] = {0, 0, 0, 1};
        ID3D11ShaderResourceView* nullSRVs[3] = {nullptr, nullptr, nullptr};
        g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);

        UINT hw = std::max<UINT>(1, g_ScreenWidth / 2);
        UINT hh = std::max<UINT>(1, g_ScreenHeight / 2);
        D3D11_VIEWPORT halfVP{ 0.0f, 0.0f, static_cast<float>(hw), static_cast<float>(hh), 0.0f, 1.0f };
        UINT qw = std::max<UINT>(1, g_ScreenWidth / 4);
        UINT qh = std::max<UINT>(1, g_ScreenHeight / 4);
        D3D11_VIEWPORT quarterVP{ 0.0f, 0.0f, static_cast<float>(qw), static_cast<float>(qh), 0.0f, 1.0f };

        // PASS 1A: Reflejo planar de los charcos del asfalto (W/2 x H/2, incluye auto del jugador!)
        if (wetness > 0.05f) {
            g_pd3dDeviceContext->RSSetViewports(1, &halfVP);
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_roadReflRTV, g_roadReflDepthDSV);
            g_pd3dDeviceContext->ClearRenderTargetView(g_roadReflRTV, clearCol);
            g_pd3dDeviceContext->ClearDepthStencilView(g_roadReflDepthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
            drawSky(reflFwd, reflRight, reflUp, 0.5f, 0.5f, 0.0f);
            drawCityAndActors(roadReflViewProj, roadReflEye, reflFwd, 0.0f, 1.0f, true, false);
        }

        // PASS 1B: Reflejo planar del océano (W/4 x H/4, omite autos high-poly)
        {
            g_pd3dDeviceContext->RSSetViewports(1, &quarterVP);
            g_pd3dDeviceContext->OMSetRenderTargets(1, &g_reflectRTV, g_reflectDepthDSV);
            g_pd3dDeviceContext->ClearRenderTargetView(g_reflectRTV, clearCol);
            g_pd3dDeviceContext->ClearDepthStencilView(g_reflectDepthDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
            drawSky(reflFwd, reflRight, reflUp, 0.5f, 0.5f, 0.0f);
            drawCityAndActors(reflViewProj, reflEye, reflFwd, kWaterY, 1.0f, true, true);
        }

        // PASS 2: Escena principal HDR (con modelos reales + reflejos reales en charcos)
        D3D11_VIEWPORT fullVP{ 0.0f, 0.0f, static_cast<float>(g_ScreenWidth), static_cast<float>(g_ScreenHeight), 0.0f, 1.0f };
        g_pd3dDeviceContext->RSSetViewports(1, &fullVP);
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_sceneRTV, g_depthStencilView);
        g_pd3dDeviceContext->ClearRenderTargetView(g_sceneRTV, clearCol);
        g_pd3dDeviceContext->ClearDepthStencilView(g_depthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

        Vec4 sunClip = viewProj.TransformPoint(eyePos + sunDir * 120.0f);
        float sunVis = (sunClip.w > 0.01f) ? 1.0f : 0.0f;
        float sunU = sunVis ? ((sunClip.x / sunClip.w) * 0.5f + 0.5f) : 0.5f;
        float sunV = sunVis ? (0.5f - (sunClip.y / sunClip.w) * 0.5f) : 0.5f;

        drawSky(camFwd, camRight, camUp, sunU, sunV, sunVis);
        g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_roadReflSRV);
        g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);
        drawCityAndActors(viewProj, eyePos, camFwd, 0.0f, 0.0f, false, false);
        g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);

        // PASS 3: Océano 100% realista
        if (g_waterVB && g_waterIB && g_waterIndexCount > 0) {
            float blendFactor[4] = {0, 0, 0, 0};
            g_pd3dDeviceContext->OMSetBlendState(g_blendAlpha, blendFactor, 0xFFFFFFFF);
            g_pd3dDeviceContext->OMSetDepthStencilState(g_depthReadOnlyState, 0);
            g_pd3dDeviceContext->RSSetState(g_rasterNoCull);
            g_pd3dDeviceContext->PSSetShader(g_psWater, nullptr, 0);
            g_pd3dDeviceContext->PSSetShaderResources(1, 1, &g_reflectSRV);
            g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);
            setCityCB(Mat4::Identity(), viewProj, eyePos, 0.0f, 0.0f, {1,1,1,0}, {0,0,0,0});

            UINT stride = sizeof(ModelVertex), offset = 0;
            g_pd3dDeviceContext->IASetVertexBuffers(0, 1, &g_waterVB, &stride, &offset);
            g_pd3dDeviceContext->IASetIndexBuffer(g_waterIB, DXGI_FORMAT_R32_UINT, 0);
            g_pd3dDeviceContext->DrawIndexed(g_waterIndexCount, 0, 0);

            g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);
            g_pd3dDeviceContext->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }

        // PASS 4A & 4B: Bloom HDR separable (W/4 x H/4)
        updatePostCB(camFwd, camRight, camUp, sunU, sunV, sunVis, 1.0f / static_cast<float>(qw), 1.0f / static_cast<float>(qh));

        g_pd3dDeviceContext->RSSetViewports(1, &quarterVP);
        g_pd3dDeviceContext->OMSetDepthStencilState(g_depthDisabledState, 0);
        g_pd3dDeviceContext->RSSetState(g_rasterSolid);
        g_pd3dDeviceContext->IASetInputLayout(nullptr);
        g_pd3dDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_pd3dDeviceContext->VSSetShader(g_vsScreen, nullptr, 0);
        g_pd3dDeviceContext->PSSetConstantBuffers(0, 1, &g_postCB);
        g_pd3dDeviceContext->PSSetSamplers(0, 1, &g_samplerLinear);

        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_bloomRTVA, nullptr);
        g_pd3dDeviceContext->PSSetShader(g_psBloomH, nullptr, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_sceneSRV);
        g_pd3dDeviceContext->Draw(3, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);

        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_bloomRTVB, nullptr);
        g_pd3dDeviceContext->PSSetShader(g_psBloomV, nullptr, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 1, &g_bloomSRVA);
        g_pd3dDeviceContext->Draw(3, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);

        // PASS 5: Composición Final al Backbuffer
        g_pd3dDeviceContext->RSSetViewports(1, &fullVP);
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->PSSetShader(g_psPost, nullptr, 0);
        ID3D11ShaderResourceView* postSRVs[2] = { g_sceneSRV, g_bloomSRVB };
        g_pd3dDeviceContext->PSSetShaderResources(0, 2, postSRVs);
        g_pd3dDeviceContext->Draw(3, 0);
        g_pd3dDeviceContext->PSSetShaderResources(0, 3, nullSRVs);

        // ============================================================
        // PASS 6: HUD GTA + RADAR MINIMAPA + MENÚ
        // ============================================================
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        ImVec2 sc(static_cast<float>(g_ScreenWidth) * 0.5f, static_cast<float>(g_ScreenHeight) * 0.5f);

        if (playing && playerCarIdx < 0) {
            bg->AddCircle(sc, 4.0f, IM_COL32(255, 255, 255, 210), 16, 1.4f);
            bg->AddCircleFilled(sc, 1.5f, IM_COL32(255, 255, 255, 235));
        }

        ImGui::SetNextWindowPos(ImVec2(static_cast<float>(g_ScreenWidth) - 245.0f * mainScale, 16.0f * mainScale), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.55f);
        ImGui::Begin("##GtaTopHud", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs);
        ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.00f, 1.0f), "%s", GetDistrictName(playerPos.x, playerPos.z));
        ImGui::TextColored(ImVec4(0.45f, 0.96f, 0.58f, 1.0f), "$ %d", cash);
        char starsBuf[32] = "";
        for (int s = 0; s < 5; ++s) strcat(starsBuf, (s < wantedLevel) ? "* " : "- ");
        bool flashStar = (wantedLevel > 0 && fmodf(timeSec * 5.0f, 2.0f) < 1.0f);
        ImVec4 starCol = (wantedLevel == 0) ? ImVec4(0.45f, 0.48f, 0.55f, 0.8f) : (flashStar ? ImVec4(1.0f, 0.84f, 0.22f, 1.0f) : ImVec4(1.0f, 0.32f, 0.38f, 1.0f));
        ImGui::TextColored(starCol, "BUSQUEDA: %s", starsBuf);
        ImGui::TextDisabled("%s | %.0f FPS", (playerCarIdx >= 0) ? "CONDUCIENDO" : "A PIE", io.Framerate);
        ImGui::End();

        // Radar Minimapa GTA (4 ciudades + 4 puentes)
        {
            const float radSize = 158.0f * mainScale;
            ImVec2 rMin(18.0f * mainScale, static_cast<float>(g_ScreenHeight) - radSize - 18.0f * mainScale);
            ImVec2 rMax(rMin.x + radSize, rMin.y + radSize);
            ImVec2 rCen((rMin.x + rMax.x) * 0.5f, (rMin.y + rMax.y) * 0.5f);

            bg->AddRectFilled(rMin, rMax, IM_COL32(10, 14, 22, 220), 14.0f);
            bg->PushClipRect(rMin + ImVec2(2, 2), rMax - ImVec2(2, 2), true);

            const float mapScale = 0.65f * mainScale;
            float cy = cosf(camYaw), sy = sinf(camYaw);
            auto toMap = [&](float wx, float wz) -> ImVec2 {
                float dx = wx - playerPos.x;
                float dz = wz - playerPos.z;
                float rx = dx * cy - dz * sy;
                float rz = dx * sy + dz * cy;
                return { rCen.x + rx * mapScale, rCen.y - rz * mapScale };
            };
            auto drawMapRect = [&](float x0, float z0, float x1, float z1, ImU32 col) {
                bg->AddQuadFilled(toMap(x0, z0), toMap(x1, z0), toMap(x1, z1), toMap(x0, z1), col);
            };

            for (const auto& isl : kIslands) {
                drawMapRect(isl.ox - 133.0f, isl.oz - 133.0f, isl.ox + 133.0f, isl.oz + 133.0f, IM_COL32(28, 36, 52, 225));
            }
            // Puentes colgantes en el radar
            drawMapRect(-6.5f, 133.0f,  6.5f, 245.0f, IM_COL32(130, 155, 190, 230));
            drawMapRect(-kIslandStride - 6.5f, 133.0f, -kIslandStride + 6.5f, 245.0f, IM_COL32(130, 155, 190, 230));
            drawMapRect(-245.0f, -6.5f, -133.0f,  6.5f, IM_COL32(130, 155, 190, 230));
            drawMapRect(-245.0f, kIslandStride - 6.5f, -133.0f, kIslandStride + 6.5f, IM_COL32(130, 155, 190, 230));

            for (const auto& b : g_Buildings) {
                float bx = (b.minX + b.maxX) * 0.5f, bz = (b.minZ + b.maxZ) * 0.5f;
                if (fabsf(bx - playerPos.x) > 220.0f || fabsf(bz - playerPos.z) > 220.0f) continue;
                ImVec2 bCenter = toMap(bx, bz);
                bg->AddRectFilled(bCenter - ImVec2(5 * mainScale, 5 * mainScale), bCenter + ImVec2(5 * mainScale, 5 * mainScale), IM_COL32(62, 74, 96, 185), 2.0f);
            }
            for (int i = 0; i < static_cast<int>(g_Cars.size()); ++i) {
                if (i == playerCarIdx) continue;
                ImVec2 mp = toMap(g_Cars[i].pos.x, g_Cars[i].pos.z);
                ImU32 col = g_Cars[i].isPolice
                    ? ((fmodf(timeSec * 6.0f, 2.0f) < 1.0f) ? IM_COL32(255, 60, 80, 255) : IM_COL32(60, 150, 255, 255))
                    : IM_COL32(220, 225, 235, 190);
                bg->AddCircleFilled(mp, g_Cars[i].isPolice ? 3.5f : 2.5f, col);
            }
            bg->AddTriangleFilled(
                rCen + ImVec2(0, -6.5f * mainScale),
                rCen + ImVec2(-4.5f * mainScale, 5.0f * mainScale),
                rCen + ImVec2( 4.5f * mainScale, 5.0f * mainScale),
                IM_COL32(255, 255, 255, 255)
            );
            bg->PopClipRect();
            bg->AddRect(rMin, rMax, IM_COL32(255, 210, 175, 110), 14.0f, 0, 1.8f);
        }

        if (playerCarIdx >= 0) {
            const Car& car = g_Cars[playerCarIdx];
            float kmh = fabsf(car.speed) * 3.6f;
            ImGui::SetNextWindowPos(ImVec2(static_cast<float>(g_ScreenWidth) - 235.0f * mainScale, static_cast<float>(g_ScreenHeight) - 105.0f * mainScale), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.62f);
            ImGui::Begin("##Speedo", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs);
            ImGui::Text("%.0f KM/H", kmh);
            ImGui::ProgressBar(car.nitro / 100.0f, ImVec2(170.0f * mainScale, 10.0f * mainScale), "NITRO (Shift)");
            ImGui::TextDisabled("[E] Salir  |  [Espacio] Drift");
            ImGui::End();
        } else if (nearestCarIdx >= 0 && playing) {
            const char* pTxt = "Presiona [E] para subir al vehiculo";
            ImVec2 ts = ImGui::CalcTextSize(pTxt);
            ImVec2 boxMin(sc.x - ts.x * 0.5f - 16.0f, static_cast<float>(g_ScreenHeight) - 70.0f * mainScale);
            bg->AddRectFilled(boxMin, boxMin + ImVec2(ts.x + 32.0f, ts.y + 16.0f), IM_COL32(12, 16, 24, 200), 10.0f);
            bg->AddRect(boxMin, boxMin + ImVec2(ts.x + 32.0f, ts.y + 16.0f), IM_COL32(255, 220, 160, 160), 10.0f);
            bg->AddText(boxMin + ImVec2(16.0f, 8.0f), IM_COL32(255, 245, 225, 255), pTxt);
        }

        if (!playing) {
            ImGui::SetNextWindowPos(sc, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(510 * mainScale, 600 * mainScale), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.88f);
            if (ImGui::Begin("##GtaMenu", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar)) {
                ImGui::Text("SUNSET BAY GTA 3D - 4 Ciudades Conectadas");
                ImGui::TextColored(ImVec4(0.45f, 0.96f, 0.65f, 1.0f), "Modelos 3D Reales cargados: %d / 16", g_Models.loadedCount);
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::BulletText("Cruza las bahias por los 4 PUENTES COLGANTES (Norte/Oeste)");
                ImGui::BulletText("Conduciendo: W/S Acelerar  |  A/D Girar  |  Espacio Drift");
                ImGui::BulletText("Shift: NITRO  |  E / F: Subir o Bajar  |  Clic: Disparar");
                ImGui::Spacing();

                auto teleportCity = [&](float tx, float tz) {
                    if (playerCarIdx >= 0) {
                        g_Cars[playerCarIdx].pos   = {tx, 0.0f, tz};
                        g_Cars[playerCarIdx].speed = 0.0f;
                        g_Cars[playerCarIdx].yaw   = 0.0f;
                        playerPos = g_Cars[playerCarIdx].pos;
                    } else {
                        playerPos = {tx, 0.0f, tz};
                        playerYaw = 0.0f;
                        g_Cars[0].pos = {tx + 3.0f, 0.0f, tz};
                    }
                    camYaw = 0.0f;
                };
                ImGui::TextDisabled("Viaje Rapido (o cruza los puentes conduciendo):");
                if (ImGui::Button("Sunset Bay"))  teleportCity(0.0f, 36.0f);
                ImGui::SameLine();
                if (ImGui::Button("Metropolis"))  teleportCity(0.0f, kIslandStride - 42.0f);
                ImGui::SameLine();
                if (ImGui::Button("Palm Harbor")) teleportCity(-kIslandStride, -42.0f);
                ImGui::SameLine();
                if (ImGui::Button("Bayside Port")) teleportCity(-kIslandStride, kIslandStride - 42.0f);
                ImGui::Spacing();

                ImGui::TextDisabled("Vehiculo del Jugador:");
                int activeIdx = (playerCarIdx >= 0) ? playerCarIdx : 0;
                if (ImGui::Button("Aventador"))   { g_Cars[activeIdx].modelKind = 0; g_Cars[activeIdx].isPolice = false; }
                ImGui::SameLine();
                if (ImGui::Button("Concept GT"))  { g_Cars[activeIdx].modelKind = 1; g_Cars[activeIdx].isPolice = false; }
                ImGui::SameLine();
                if (ImGui::Button("Coupe PBR"))   { g_Cars[activeIdx].modelKind = 2; g_Cars[activeIdx].isPolice = false; }
                ImGui::SameLine();
                if (ImGui::Button("Taxi PBR"))    { g_Cars[activeIdx].modelKind = 2; g_Cars[activeIdx].isPolice = false; g_Cars[activeIdx].color = {0.96f, 0.76f, 0.12f}; }
                ImGui::SameLine();
                if (ImGui::Button("Camion"))      { g_Cars[activeIdx].modelKind = 4; g_Cars[activeIdx].isPolice = false; }
                ImGui::SameLine();
                if (ImGui::Button("Policia PBR")) { g_Cars[activeIdx].modelKind = 3; g_Cars[activeIdx].isPolice = true; g_Cars[activeIdx].color = {0.06f, 0.07f, 0.10f}; }
                ImGui::Spacing();

                if (ImGui::Button("Atardecer Vice"))  { timeOfDay = 0.82f; rainAmount = 0.10f; wetness = 0.85f; }
                ImGui::SameLine();
                if (ImGui::Button("Dia Mojado"))      { timeOfDay = 0.42f; rainAmount = 0.05f; wetness = 0.92f; }
                ImGui::SameLine();
                if (ImGui::Button("Noche Neon"))      { timeOfDay = 0.98f; rainAmount = 0.25f; wetness = 0.95f; }
                ImGui::SameLine();
                if (ImGui::Button("Tormenta"))        { timeOfDay = 0.62f; rainAmount = 0.90f; wetness = 1.00f; }

                ImGui::Spacing();
                ImGui::SliderFloat("Hora del Dia",     &timeOfDay,      0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Charcos / Mojado", &wetness,        0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Lluvia",           &rainAmount,     0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Bloom Neon",       &bloomIntensity, 0.0f, 1.5f, "%.2f");
                ImGui::SliderFloat("God Rays",         &godRayStrength, 0.0f, 1.8f, "%.2f");
                ImGui::SliderFloat("Sensibilidad",     &sensitivity,    0.0008f, 0.0060f, "%.4f");
                ImGui::ColorEdit3("Pintura Auto",      reinterpret_cast<float*>(&g_Cars[activeIdx].color));
                ImGui::Checkbox("Ciclo Dia/Noche automatico", &autoDayCycle);
                ImGui::Spacing();
                if (ImGui::Button("Limpiar Estrellas", ImVec2(230 * mainScale, 30 * mainScale))) {
                    wantedLevel = 0;
                }
                ImGui::SameLine();
                if (ImGui::Button("Traer Auto Aqui", ImVec2(-1.0f, 30 * mainScale))) {
                    g_Cars[0].pos = { playerPos.x + 3.0f, 0.0f, playerPos.z + 3.0f };
                    g_Cars[0].speed = 0.0f;
                }
                ImGui::Spacing();
                if (ImGui::Button("Jugar / Reanudar", ImVec2(-1.0f, 38.0f * mainScale))) {
                    setCursorLock(true);
                }
            }
            ImGui::End();
        }

        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT hr = g_pSwapChain->Present(0, 0);
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);

        const auto elapsed = std::chrono::steady_clock::now() - frameStart;
        if (elapsed < kFrameDuration) {
            const auto remaining = kFrameDuration - elapsed;
            if (frameTimer) {
                LARGE_INTEGER dueTime{};
                dueTime.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100;
                if (dueTime.QuadPart < 0) {
                    SetWaitableTimer(frameTimer, &dueTime, 0, nullptr, nullptr, FALSE);
                    WaitForSingleObject(frameTimer, INFINITE);
                }
            }
        }
    }

    if (frameTimer) CloseHandle(frameTimer);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
